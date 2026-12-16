/* SPDX-License-Identifier: GPL-2.0 */
/*
 * The iPod nano's screen and controls for a PC guest (TempleOS): see
 * nano-ui.h. Drawn into a back buffer that the caller copies to the panel
 * a few rows at a time (the panel reads its framebuffer on its own clock:
 * drawing straight into it would show half-drawn frames, as term.c found).
 *
 * The guest's 640 x 480 screen on the 432 x 240 view, four ways (Volume
 * +/-, or z+ and z- on the keyboard's fn layer):
 *   double         each pixel 2 x 2, TempleOS's text two millimetres tall
 *   one to one     its own pixels, TempleOS's 8 x 8 text a millimetre tall;
 *                  the view follows what is typed into and the pointer
 *   full width     at 0.675 (432 / 640), each pixel the area average of
 *                  the guest pixels it covers
 *   whole screen   at 0.5, all of it (with the keyboard hidden)
 * The keyboard (5 rows at the bottom, a PC's keys, an fn layer) hides and
 * comes back with Home or Power, or its own hide key and the small tab
 * left in its place.
 *
 * Touch on the guest's screen is its PS/2 mouse, three ways (the mode key
 * on the fn layer):
 *   pad   (the first) a trackpad: a finger moved moves the pointer as far
 *         on the screen, so it stays beside the finger, not under it
 *         (TempleOS's links, menus and boxes are 8 pixels tall); a tap
 *         clicks where the pointer is; a press held still, then let go,
 *         clicks the right button, held still then moved, drags. A ring
 *         shows the pointer at once (TempleOS draws its own arrow a frame
 *         or two later) and the view follows it
 *   tap   a tap clicks where it lands, a press held still clicks the right
 *         button, a drag drags
 *   pan   a drag moves the view; a tap clicks where it lands
 * A PS/2
 * mouse only moves by so much: TempleOS keeps its pointer between the
 * screen's edges and moves it half a pixel a count (Kernel/SerialDev/
 * Mouse.HC: ms_hard.scale 0.5), so where it is follows from what was sent:
 * pushed once into the bottom left corner (not the top: TempleOS opens its
 * pull-down menu when the pointer reaches the top edge), then moved by
 * twice the distance in counts, it lands exactly under the finger. It is
 * pushed again now and then (30 s), should a program have moved it.
 *
 * QEMU's PS/2 mouse holds 16 bytes (five packets of at most 127 counts);
 * what does not fit waits for the next event, and a button pressed then
 * goes out with the rest of the move, before the pointer is there. So
 * moves go out in pieces, four packets a frame, and a button only once
 * the move before it is all out. TempleOS's window manager takes in the
 * mouse once a frame (Adam/WinMgr.HC: KbdMsHndlr at the end of
 * WinMgrSleep), every packet waiting, and keeps only where the buttons
 * ended up: a press and its release in one of its frames are no click.
 * Its frames come 30 a second at most, far fewer when the CPU is slow, so
 * after a button goes down or up, nothing more goes out until two of its
 * frames have begun (nui_guest_frames: QEMU's VGA counts TempleOS's
 * frames), and a button goes up only two frames after the move before it
 * (a drag ends where it was dragged to). Without the guest's frame count,
 * three of ours (33 ms each).
 *
 * Following what is typed into: TempleOS draws where the text goes and,
 * as it does, its AutoComplete window (and its other window has a cursor
 * of its own). Of what changes soon after a key, the 8 x 8 cell nearest to
 * where typing was when the key was pressed (across counting four times
 * as much as down: the same window first) is where it goes on; the view
 * moves to it once the changes settle. A command's output comes later
 * than that on a slow PC, and its next prompt last: for a few seconds
 * after a key, a change of one cell alone (left of a few characters past
 * where typing was) is followed too. Once the output has stopped that is
 * TempleOS's cursor, which blinks three times a second and is then all
 * that changes below its top line. A touch on the guest's screen ends the
 * following.
 */
#include <stdlib.h>
#include <string.h>
#include "nano-ui.h"
#include "font8x8.h"

const char *const nui_key_names[NK_COUNT] = {
	"esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "minus", "equal", "backspace",
	"tab", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "bracket_left", "bracket_right",
	"ret", "ctrl", "a", "s", "d", "f", "g", "h", "j", "k", "l", "semicolon", "apostrophe",
	"grave_accent", "shift", "backslash", "z", "x", "c", "v", "b", "n", "m", "comma", "dot", "slash",
	"alt", "spc", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12",
	"home", "up", "pgup", "left", "right", "end", "down", "pgdn", "insert", "delete", "meta_l",
};

/* what a character key shows, plain and with Shift (a PC's US layout) */
static char key_char(int nk, int shifted)
{
	static const struct { unsigned char nk; char c, s; } t[] = {
		{ NK_1, '1', '!' }, { NK_2, '2', '@' }, { NK_3, '3', '#' }, { NK_4, '4', '$' }, { NK_5, '5', '%' },
		{ NK_6, '6', '^' }, { NK_7, '7', '&' }, { NK_8, '8', '*' }, { NK_9, '9', '(' }, { NK_0, '0', ')' },
		{ NK_MINUS, '-', '_' }, { NK_EQUAL, '=', '+' }, { NK_BRACKET_LEFT, '[', '{' },
		{ NK_BRACKET_RIGHT, ']', '}' }, { NK_SEMICOLON, ';', ':' }, { NK_APOSTROPHE, '\'', '"' },
		{ NK_GRAVE, '`', '~' }, { NK_BACKSLASH, '\\', '|' }, { NK_COMMA, ',', '<' }, { NK_DOT, '.', '>' },
		{ NK_SLASH, '/', '?' },
		{ NK_Q, 'q', 'Q' }, { NK_W, 'w', 'W' }, { NK_E, 'e', 'E' }, { NK_R, 'r', 'R' }, { NK_T, 't', 'T' },
		{ NK_Y, 'y', 'Y' }, { NK_U, 'u', 'U' }, { NK_I, 'i', 'I' }, { NK_O, 'o', 'O' }, { NK_P, 'p', 'P' },
		{ NK_A, 'a', 'A' }, { NK_S, 's', 'S' }, { NK_D, 'd', 'D' }, { NK_F, 'f', 'F' }, { NK_G, 'g', 'G' },
		{ NK_H, 'h', 'H' }, { NK_J, 'j', 'J' }, { NK_K, 'k', 'K' }, { NK_L, 'l', 'L' }, { NK_Z, 'z', 'Z' },
		{ NK_X, 'x', 'X' }, { NK_C, 'c', 'C' }, { NK_V, 'v', 'V' }, { NK_B, 'b', 'B' }, { NK_N, 'n', 'N' },
		{ NK_M, 'm', 'M' },
	};
	for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		if (t[i].nk == nk)
			return shifted ? t[i].s : t[i].c;
	return 0;
}

/* ---- the keyboard ---- */
enum { KK_KEY, KK_MOD, KK_FN, KK_HIDE, KK_ZOOMIN, KK_ZOOMOUT, KK_MODE };
struct key {
	const char *label;	/* NULL: the key's character */
	unsigned char kind, nk;
	unsigned char shifted;	/* sent with Shift: the symbol above it */
	unsigned char w;	/* in columns (12 to a row) */
};
#define K(n) { 0, KK_KEY, n, 0, 1 }
#define KS(n) { 0, KK_KEY, n, 1, 1 }
#define KL(l, n) { l, KK_KEY, n, 0, 1 }
#define KM(l, n) { l, KK_MOD, n, 0, 1 }
#define KX(l, kind) { l, kind, 0, 0, 1 }
#define ROWS 5
#define COLS 12
#define ROW_H 26
#define KB_H (ROWS * ROW_H)
#define KB_Y (NUI_H - KB_H)
#define COL_W (NUI_W / COLS)
/* the last row is the same on both layers but for the fn key's label */
#define LAST_ROW(fn) { KX(fn, KK_FN), KM("win", NK_META), KM("alt", NK_ALT), { "space", KK_KEY, NK_SPC, 0, 4 }, \
	KL("\x1b", NK_LEFT), KL("\x18", NK_UP), KL("\x19", NK_DOWN), KL("\x1a", NK_RIGHT), KX("hide", KK_HIDE) }
static const struct key layers[2][ROWS][COLS] = {
	{
		{ KL("esc", NK_ESC), K(NK_1), K(NK_2), K(NK_3), K(NK_4), K(NK_5), K(NK_6), K(NK_7), K(NK_8), K(NK_9),
		  K(NK_0), KL("bksp", NK_BACKSPACE) },
		{ KL("tab", NK_TAB), K(NK_Q), K(NK_W), K(NK_E), K(NK_R), K(NK_T), K(NK_Y), K(NK_U), K(NK_I), K(NK_O),
		  K(NK_P), K(NK_MINUS) },
		{ KM("ctrl", NK_CTRL), K(NK_A), K(NK_S), K(NK_D), K(NK_F), K(NK_G), K(NK_H), K(NK_J), K(NK_K), K(NK_L),
		  K(NK_SEMICOLON), K(NK_APOSTROPHE) },
		{ KM("shft", NK_SHIFT), K(NK_Z), K(NK_X), K(NK_C), K(NK_V), K(NK_B), K(NK_N), K(NK_M), K(NK_COMMA),
		  K(NK_DOT), K(NK_SLASH), KL("ent", NK_RET) },
		LAST_ROW("fn"),
	},
	{
		{ KL("esc", NK_ESC), KL("F1", NK_F1), KL("F2", NK_F2), KL("F3", NK_F3), KL("F4", NK_F4), KL("F5", NK_F5),
		  KL("F6", NK_F6), KL("F7", NK_F7), KL("F8", NK_F8), KL("F9", NK_F9), KL("F10", NK_F10),
		  KL("bksp", NK_BACKSPACE) },
		{ KL("F11", NK_F11), KL("F12", NK_F12), K(NK_BRACKET_LEFT), K(NK_BRACKET_RIGHT), KS(NK_BRACKET_LEFT),
		  KS(NK_BRACKET_RIGHT), K(NK_BACKSLASH), KS(NK_BACKSLASH), K(NK_EQUAL), KS(NK_EQUAL), K(NK_GRAVE),
		  KS(NK_GRAVE) },
		{ KM("ctrl", NK_CTRL), KL("ins", NK_INSERT), KL("del", NK_DELETE), KL("home", NK_HOME), KL("end", NK_END),
		  KL("pgup", NK_PGUP), KL("pgdn", NK_PGDN), KS(NK_9), KS(NK_0), KS(NK_APOSTROPHE), KS(NK_SEMICOLON),
		  KS(NK_MINUS) },
		{ KM("shft", NK_SHIFT), KX("z-", KK_ZOOMOUT), KX("z+", KK_ZOOMIN), KX("mode", KK_MODE), KS(NK_1), KS(NK_2),
		  KS(NK_3), KS(NK_4), KS(NK_5), KS(NK_6), KS(NK_7), KL("ent", NK_RET) },
		LAST_ROW("abc"),
	},
};

/* colours: term.c's (GitHub's dark theme) */
#define C_KB	0xff1c2128u
#define C_KEY	0xff30363du
#define C_KEY2	0xff21262du
#define C_LIT	0xff58a6ffu
#define C_ENTER	0xff238636u
#define C_TEXT	0xffffffffu
#define C_BG	0xff0d1117u

/* the PS/2 counts a guest pixel takes (TempleOS: 2) */
#define COUNTS 2
#define TAP_MOVE 6		/* view pixels a finger may move and still tap */
#define LONG_MS 550		/* held this long without moving: the right button */
#define REPEAT_MS 450
#define REPEAT_EVERY 70
#define FOCUS_MS 400		/* what changes this soon after a key was typed into */
#define CURSOR_MS 6000		/* after a key: a lone change (TempleOS's cursor) is followed */
#define SETTLE_MS 120		/* the view moves once nothing nearer came for this long */
#define CHUNK (4 * 127)		/* PS/2 counts a frame, each way */
#define CLICK_FRAMES 3		/* a button held this many frames (no guest frame count) */
#define GUEST_FRAMES 2		/* of the guest's frames after a button: see the top */
#define WAIT_MAX_MS 1000	/* a guest whose frames stopped: go on after this */
#define PUSH_MS 30000		/* the pointer pushed into its corner again */
#define MARK_MS 1000		/* the pointer's ring stays this long after the finger */
#define EDGE 12			/* a finger this near the view's edge keeps the pointer going */

static struct {
	uint32_t *back;
	int stride;
	const struct nui_ops *ops;
	void *o;
	/* the guest's screen */
	const uint32_t *src;
	int sw, sh, sstride;
	/* the scale: n / d, the scaled screen sw2 x sh2 */
	int zoom, n, d, sw2, sh2;
	struct taps { int i0, nt; unsigned short w[5]; } *tx, *ty;
	int view_x, view_y;
	/* 8 x 8 cells of the guest's screen: what last changed after a key */
	uint32_t *cell;
	int cw, ch;
	uint64_t key_ms, cand_ms, push_ms;
	int focus_x, focus_y, anchor_x, anchor_y, pan_due;
	long best_d;
	/* the mouse's moves and buttons, in order: see the top. move: 0 a
	 * button (a right, b down), 1 a move, 2 a push into the corner, 3 a
	 * wait (a: our frames left, without the guest's frame count) */
	struct act { int move, a, b; } q[64];
	int qh, qn;
	/* the guest's frame count (frames_known once it moved), and it and the
	 * time when the mouse last sent something */
	unsigned frames, sent_frames;
	int frames_known;
	uint64_t sent_ms;
	/* the pointer */
	int ptr_known, ptr_x, ptr_y;
	/* touch */
	int t_down, t_state, t_x0, t_y0, t_lx, t_ly, t_row, t_col, t_rep, t_dx, t_dy;
	uint64_t t_ms, rep_at;
	/* keyboard */
	int kb_shown, layer, mods[4], tmode, t_mode;	/* t_mode: tmode when the finger went down */
	/* pad: where the pointer goes, in 1/256 guest pixels; its ring (in
	 * guest pixels, on or not, lit while a button is armed or held) */
	long pad_x, pad_y;
	int mark_on, mark_lit, mark_gx, mark_gy;
	uint64_t mark_until;
	/* the key held, larger, above the finger */
	int pop_on, pop_x, pop_y, pop_dirty;
	unsigned char pop_ch;
	/* buttons */
	uint64_t btn_ms[5];
	/* drawing */
	int dirty_view, dirty_kb, dirty_rows[2];
	int ux0, uy0, ux1, uy1;		/* a part of the view to draw again */
	const char *label;
	uint64_t label_until;
	int label_shown;
} u;

enum { TS_NONE, TS_PRESS, TS_DRAG, TS_PAN, TS_DONE, TS_KEY, TS_TAB, TS_PMOVE, TS_PHOLD, TS_PDRAG };
static const int mod_nk[4] = { NK_SHIFT, NK_CTRL, NK_ALT, NK_META };

static int view_h(void) { return u.kb_shown ? KB_Y : NUI_H; }

/* ---- drawing in the sideways view ---- */
static void rows_dirty(int x0, int x1)
{
	if (x0 < 0)
		x0 = 0;
	if (x1 > NUI_W)
		x1 = NUI_W;
	if (x1 <= x0)
		return;
	if (u.dirty_rows[1] <= u.dirty_rows[0]) {
		u.dirty_rows[0] = x0;
		u.dirty_rows[1] = x1;
	} else {
		if (x0 < u.dirty_rows[0])
			u.dirty_rows[0] = x0;
		if (x1 > u.dirty_rows[1])
			u.dirty_rows[1] = x1;
	}
}

static inline void px(int x, int y, uint32_t c)
{
	if ((unsigned)x < NUI_W && (unsigned)y < NUI_H)
		u.back[x * u.stride + (NUI_PW - 1 - y)] = c;
}

static void rect(int x, int y, int w, int h, uint32_t c)
{
	for (int i = x; i < x + w; i++)
		for (int j = y; j < y + h; j++)
			px(i, j, c);
	rows_dirty(x, x + w);
}

static uint32_t blend(uint32_t a, uint32_t b, int k)	/* k/256 of a over b */
{
	uint32_t r = (((a >> 16) & 255) * k + ((b >> 16) & 255) * (256 - k)) >> 8;
	uint32_t g = (((a >> 8) & 255) * k + ((b >> 8) & 255) * (256 - k)) >> 8;
	uint32_t bl = ((a & 255) * k + (b & 255) * (256 - k)) >> 8;
	return 0xff000000u | r << 16 | g << 8 | bl;
}

static void shade(int x, int y, int w, int h, uint32_t c, int k)
{
	for (int i = x; i < x + w; i++)
		for (int j = y; j < y + h; j++)
			if ((unsigned)i < NUI_W && (unsigned)j < NUI_H) {
				uint32_t *p = &u.back[i * u.stride + (NUI_PW - 1 - j)];
				*p = blend(c, *p, k);
			}
	rows_dirty(x, x + w);
}

static void glyph(int x, int y, unsigned char ch, int scale, uint32_t fg)
{
	const unsigned char *g = font8x8 + ch * 8;
	for (int r = 0; r < 8; r++)
		for (int c = 0; c < 8; c++)
			if (g[r] & (0x80 >> c))
				for (int a = 0; a < scale; a++)
					for (int b = 0; b < scale; b++)
						px(x + c * scale + b, y + r * scale + a, fg);
}

static void text(int x, int y, const char *s, int scale, uint32_t fg)
{
	for (; *s; s++, x += 8 * scale)
		glyph(x, y, (unsigned char)*s, scale, fg);
}

/* ---- the scale ---- */
static void scale_tables(void)
{
	free(u.tx);
	free(u.ty);
	u.tx = u.ty = NULL;
	if (!u.src)
		return;
	if (u.zoom == 3) {
		u.n = 2;
		u.d = 1;
	} else if (u.zoom == 2) {
		u.n = u.d = 1;
	} else if (u.zoom == 1) {
		u.n = NUI_W;
		u.d = u.sw;
	} else {
		/* the whole screen: fits the view with the keyboard hidden */
		if ((long)NUI_W * u.sh < (long)NUI_H * u.sw) {
			u.n = NUI_W;
			u.d = u.sw;
		} else {
			u.n = NUI_H;
			u.d = u.sh;
		}
	}
	if (u.zoom < 3 && u.n > u.d)	/* larger than its own pixels only when asked */
		u.n = u.d = 1;
	if (u.n * 4 < u.d)	/* at most five guest pixels to one */
		u.n = 1, u.d = 4;
	u.sw2 = u.sw * u.n / u.d;
	u.sh2 = u.sh * u.n / u.d;
	u.tx = calloc((size_t)u.sw2 + 1, sizeof(*u.tx));
	u.ty = calloc((size_t)u.sh2 + 1, sizeof(*u.ty));
	for (int axis = 0; axis < 2; axis++) {
		struct taps *t = axis ? u.ty : u.tx;
		int m = axis ? u.sh2 : u.sw2, lim = axis ? u.sh : u.sw;

		for (int i = 0; i < m; i++) {
			/* guest pixels [a, b) in 1/256ths */
			long a = (long)i * u.d * 256 / u.n, b = (long)(i + 1) * u.d * 256 / u.n, sum = 0;

			t[i].i0 = (int)(a >> 8);
			t[i].nt = 0;
			for (long p = a >> 8; p << 8 < b && t[i].nt < 5; p++) {
				long lo = a > p << 8 ? a : p << 8, hi = b < (p + 1) << 8 ? b : (p + 1) << 8;

				if (p >= lim)
					break;
				t[i].w[t[i].nt] = (unsigned short)((hi - lo) * 256 / (b - a));
				sum += t[i].w[t[i].nt++];
			}
			if (t[i].nt)
				t[i].w[t[i].nt - 1] += (unsigned short)(256 - sum);
		}
	}
}

static void clamp_view(void)
{
	int vh = view_h();

	if (u.sw2 <= NUI_W)
		u.view_x = -(NUI_W - u.sw2) / 2;
	else if (u.view_x < 0)
		u.view_x = 0;
	else if (u.view_x > u.sw2 - NUI_W)
		u.view_x = u.sw2 - NUI_W;
	if (u.sh2 <= vh)
		u.view_y = -(vh - u.sh2) / 2;
	else if (u.view_y < 0)
		u.view_y = 0;
	else if (u.view_y > u.sh2 - vh)
		u.view_y = u.sh2 - vh;
}

static void view_dirty_all(void)
{
	u.dirty_view = 1;
	u.ux0 = 0;
	u.uy0 = 0;
	u.ux1 = NUI_W;
	u.uy1 = view_h();
}

static void view_dirty(int x0, int y0, int x1, int y1)
{
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > NUI_W) x1 = NUI_W;
	if (y1 > view_h()) y1 = view_h();
	if (x1 <= x0 || y1 <= y0)
		return;
	if (!u.dirty_view) {
		u.ux0 = x0, u.uy0 = y0, u.ux1 = x1, u.uy1 = y1;
	} else {
		if (x0 < u.ux0) u.ux0 = x0;
		if (y0 < u.uy0) u.uy0 = y0;
		if (x1 > u.ux1) u.ux1 = x1;
		if (y1 > u.uy1) u.uy1 = y1;
	}
	u.dirty_view = 1;
}

/* keep guest pixel (gx, gy) at least margin view pixels inside the view */
static void show_point(int gx, int gy, int margin)
{
	int sx = (int)((long)gx * u.n / u.d), sy = (int)((long)gy * u.n / u.d), vh = view_h();
	int ox = u.view_x, oy = u.view_y;

	if (margin > vh / 3)
		margin = vh / 3;
	if (sx - margin < u.view_x)
		u.view_x = sx - margin;
	if (sx + margin > u.view_x + NUI_W)
		u.view_x = sx + margin - NUI_W;
	if (sy - margin < u.view_y)
		u.view_y = sy - margin;
	if (sy + margin > u.view_y + vh)
		u.view_y = sy + margin - vh;
	clamp_view();
	if (u.view_x != ox || u.view_y != oy)
		view_dirty_all();
}

static void log_state(void)
{
	static const char *const zn[4] = { "whole screen", "full width", "one to one", "double" };
	char b[96];

	if (!u.ops->log)
		return;
	strcpy(b, "zoom ");
	strcat(b, zn[u.zoom]);
	strcat(b, u.kb_shown ? ", keyboard shown" : ", keyboard hidden");
	if (u.tmode == NUI_TAP)
		strcat(b, ", tap");
	if (u.tmode == NUI_PAN)
		strcat(b, ", pan");
	{
		char v[32];
		int vx = u.view_x, vy = u.view_y, i = 0;
		char *q = v;

		/* ", view X Y" (no printf here: nano-ui.c needs only string.h) */
		strcpy(v, ", view ");
		q += strlen(v);
		for (int k = 0; k < 2; k++) {
			int n = k ? vy : vx;
			char d[12];

			if (n < 0) {
				*q++ = '-';
				n = -n;
			}
			i = 0;
			do d[i++] = (char)('0' + n % 10); while ((n /= 10) && i < 11);
			while (i)
				*q++ = d[--i];
			*q++ = k ? 0 : ' ';
		}
		strcat(b, v);
	}
	u.ops->log(u.o, b);
}

static void say_label(const char *s, uint64_t now)
{
	u.label = s;
	u.label_until = now + 1200;
	view_dirty(NUI_W / 2 - 90, 0, NUI_W / 2 + 90, 24);
}

static void set_zoom(int z, uint64_t now)
{
	static const char *const names[4] = { "whole screen", "full width", "one to one", "double" };
	/* keep what was last used (typed into, or touched) where it is */
	int ax = u.focus_x, ay = u.focus_y, vx, vy;

	if (z < 0 || z > 3 || z == u.zoom)
		return;
	vx = (int)((long)ax * u.n / u.d) - u.view_x;
	vy = (int)((long)ay * u.n / u.d) - u.view_y;
	u.zoom = z;
	scale_tables();
	u.view_x = (int)((long)ax * u.n / u.d) - vx;
	u.view_y = (int)((long)ay * u.n / u.d) - vy;
	/* the screen's left edge, where text starts, rather than a strip of
	 * it cut off, when what was used stays in view */
	if (u.view_x > 0 && (long)ax * u.n / u.d < NUI_W - 24)
		u.view_x = 0;
	clamp_view();
	show_point(ax, ay, 24);
	view_dirty_all();
	say_label(names[z], now);
	log_state();
}

static void show_kb(int on)
{
	if (u.kb_shown == on)
		return;
	u.kb_shown = on;
	clamp_view();
	show_point(u.focus_x, u.focus_y, 24);
	view_dirty_all();
	u.dirty_kb = 1;
	log_state();
}

/* ---- the guest's screen into the view ---- */
static void draw_view(int x0, int y0, int x1, int y1)
{
	for (int y = y0; y < y1; y++) {
		int v = y + u.view_y;
		uint32_t *col;

		if (!u.src || v < 0 || v >= u.sh2) {
			for (int x = x0; x < x1; x++)
				u.back[x * u.stride + (NUI_PW - 1 - y)] = C_BG;
			continue;
		}
		const struct taps *ty = &u.ty[v];
		for (int x = x0; x < x1; x++) {
			int s = x + u.view_x;
			uint32_t c;

			col = &u.back[x * u.stride + (NUI_PW - 1 - y)];
			if (s < 0 || s >= u.sw2) {
				*col = C_BG;
				continue;
			}
			if (u.d == 1) {		/* one to one, double */
				c = u.src[(long)(v / u.n) * u.sstride + s / u.n];
			} else {
				const struct taps *tx = &u.tx[s];
				unsigned r = 0, g = 0, b = 0;

				for (int j = 0; j < ty->nt; j++) {
					const uint32_t *row = u.src + (long)(ty->i0 + j) * u.sstride + tx->i0;
					unsigned rr = 0, gg = 0, bb = 0;

					for (int i = 0; i < tx->nt; i++) {
						uint32_t p = row[i];

						rr += ((p >> 16) & 255) * tx->w[i];
						gg += ((p >> 8) & 255) * tx->w[i];
						bb += (p & 255) * tx->w[i];
					}
					r += (rr >> 8) * ty->w[j];
					g += (gg >> 8) * ty->w[j];
					b += (bb >> 8) * ty->w[j];
				}
				c = (r >> 8) << 16 | (g >> 8) << 8 | (b >> 8);
			}
			*col = 0xff000000u | c;
		}
	}
	rows_dirty(x0, x1);
}

/* the pointer's ring: where it is in the view */
static void mark_at(int *cx, int *cy)
{
	*cx = (int)((long)u.mark_gx * u.n / u.d) + u.n / (2 * u.d) - u.view_x;
	*cy = (int)((long)u.mark_gy * u.n / u.d) + u.n / (2 * u.d) - u.view_y;
}

static void draw_mark(int x0, int y0, int x1, int y1)
{
	int cx, cy;

	if (!u.mark_on)
		return;
	mark_at(&cx, &cy);
	if (y1 > view_h())
		y1 = view_h();
	for (int j = -6; j <= 6; j++)
		for (int i = -6; i <= 6; i++) {
			int r2 = i * i + j * j, x = cx + i, y = cy + j;

			if (x < x0 || x >= x1 || y < y0 || y >= y1)
				continue;
			if (r2 >= 13 && r2 <= 25)
				px(x, y, u.mark_lit ? C_LIT : C_TEXT);
			else if (r2 > 25 && r2 <= 40)
				px(x, y, C_BG);
		}
	rows_dirty(cx - 7, cx + 8);
}

/* the ring to where the pointer is now (on), or away */
static void mark_set(int on, int lit)
{
	int cx, cy;

	if (u.mark_on) {
		mark_at(&cx, &cy);
		view_dirty(cx - 7, cy - 7, cx + 8, cy + 8);
	}
	u.mark_on = on;
	u.mark_lit = lit;
	u.mark_gx = u.ptr_x;
	u.mark_gy = u.ptr_y;
	if (on) {
		mark_at(&cx, &cy);
		view_dirty(cx - 7, cy - 7, cx + 8, cy + 8);
	}
}

/* the overlays on the view: the keyboard's tab when it is hidden, the
 * zoom's name for a moment, "tap" or "pan" while touch does that, the
 * pointer's ring */
#define TAB_W 40
#define TAB_H 18
static void draw_overlays(int x0, int y0, int x1, int y1)
{
	draw_mark(x0, y0, x1, y1);
	if (!u.kb_shown && x1 > NUI_W - TAB_W - 2 && y1 > NUI_H - TAB_H - 2) {
		shade(NUI_W - TAB_W - 2, NUI_H - TAB_H - 2, TAB_W, TAB_H, C_KEY, 210);
		text(NUI_W - TAB_W - 2 + (TAB_W - 16) / 2, NUI_H - TAB_H - 2 + 5, "kb", 1, C_TEXT);
	}
	if (u.label && y0 < 24 && x1 > NUI_W / 2 - 90 && x0 < NUI_W / 2 + 90) {
		int w = 8 * (int)strlen(u.label) + 16;

		shade(NUI_W / 2 - w / 2, 4, w, 16, C_KB, 220);
		text(NUI_W / 2 - w / 2 + 8, 8, u.label, 1, C_TEXT);
	}
	if (u.tmode != NUI_PAD && x0 < 44 && y0 < 24) {
		shade(4, 4, 40, 16, C_LIT, 200);
		text(12, 8, u.tmode == NUI_TAP ? "tap" : "pan", 1, C_TEXT);
	}
}

static void key_box(int r, int i, int *x, int *w)
{
	const struct key *row = layers[u.layer][r];
	int c = 0;

	for (int k = 0; k < i; k++)
		c += row[k].w;
	*x = c * COL_W;
	*w = row[i].w * COL_W;
}

static int nkeys(int r)
{
	int n = 0, c = 0;

	while (n < COLS && c < COLS && layers[u.layer][r][n].w)
		c += layers[u.layer][r][n++].w;
	return n;
}

static int shift_on(void) { return u.mods[0] != 0; }

static void draw_kb(void)
{
	rect(0, KB_Y, NUI_W, KB_H, C_KB);
	for (int r = 0; r < ROWS; r++)
		for (int i = 0; i < nkeys(r); i++) {
			const struct key *k = &layers[u.layer][r][i];
			int x, w, y = KB_Y + r * ROW_H, lit = u.t_state == TS_KEY && u.t_row == r && u.t_col == i;
			uint32_t c;
			char ch[2] = { 0, 0 };
			const char *l = k->label;

			key_box(r, i, &x, &w);
			if (k->kind == KK_MOD)
				for (int m = 0; m < 4; m++)
					if (mod_nk[m] == k->nk && u.mods[m])
						lit = 1;

			c = lit ? C_LIT : k->kind == KK_KEY && !k->label ? C_KEY : C_KEY2;
			if (!lit && k->kind == KK_KEY && k->nk == NK_RET)
				c = C_ENTER;
			rect(x + 1, y + 2, w - 2, ROW_H - 3, c);
			if (k->kind == KK_MOD && k->nk == NK_SHIFT && u.mods[0] == 2)
				l = "CAPS";
			if (k->kind == KK_MODE)
				l = u.tmode == NUI_PAD ? "pad" : u.tmode == NUI_TAP ? "tap" : "pan";
			if (!l) {
				ch[0] = key_char(k->nk, k->shifted || shift_on());
				l = ch;
			}
			if (strlen(l) == 1)
				glyph(x + (w - 16) / 2, y + 2 + (ROW_H - 3 - 16) / 2, (unsigned char)l[0], 2, C_TEXT);
			else
				text(x + (w - 8 * (int)strlen(l)) / 2, y + 2 + (ROW_H - 3 - 8) / 2, l, 1, C_TEXT);
		}
}

/* the key held, larger, above it */
#define POP_W 40
#define POP_H 40
static void draw_pop(void)
{
	rect(u.pop_x, u.pop_y, POP_W, POP_H, C_LIT);
	rect(u.pop_x + 2, u.pop_y + 2, POP_W - 4, POP_H - 4, C_KEY);
	glyph(u.pop_x + (POP_W - 24) / 2, u.pop_y + (POP_H - 24) / 2, u.pop_ch, 3, C_TEXT);
}

static void pop_set(int on, unsigned char ch, int r, int kx, int kw)
{
	if (u.pop_on) {
		view_dirty(u.pop_x, u.pop_y, u.pop_x + POP_W, u.pop_y + POP_H);
		u.dirty_kb = 1;
	}
	u.pop_on = on;
	if (!on)
		return;
	u.pop_ch = ch;
	u.pop_x = kx + kw / 2 - POP_W / 2;
	if (u.pop_x < 0)
		u.pop_x = 0;
	if (u.pop_x > NUI_W - POP_W)
		u.pop_x = NUI_W - POP_W;
	u.pop_y = KB_Y + r * ROW_H - POP_H - 2;
	u.pop_dirty = 1;
}

/* ---- the guest's keyboard and mouse ---- */
static void send_key(int nk, int down) { u.ops->key(u.o, nk, down); }
static void sync_input(void) { u.ops->sync(u.o); }

static void mod_set(int m, int state)
{
	if (!u.mods[m] && state)
		send_key(mod_nk[m], 1);
	else if (u.mods[m] && !state)
		send_key(mod_nk[m], 0);
	u.mods[m] = state;
	sync_input();
	u.dirty_kb = 1;
}

/* a modifier tapped: off, then on for the next key, then held (Shift:
 * caps), then off. win only held and let go: TempleOS shows its pull-down
 * menu while the Windows key is down, the arrows move in it, and letting
 * go chooses (Adam/WinMgr.HC: WinKeyNavMenu); it is no modifier there */
static void mod_tap(int nk)
{
	for (int m = 0; m < 4; m++)
		if (mod_nk[m] == nk)
			mod_set(m, nk == NK_META ? (u.mods[m] ? 0 : 2) : (u.mods[m] + 1) % 3);
}

static int forced_shift;	/* Shift pressed for this key only (an fn symbol) */

/* a key went to the guest: what changes next is measured from here */
static void typed(uint64_t now)
{
	u.key_ms = now;
	u.anchor_x = u.focus_x;
	u.anchor_y = u.focus_y;
	u.best_d = -1;
}

static void key_down(const struct key *k, uint64_t now)
{
	if (k->shifted && !u.mods[0]) {
		send_key(NK_SHIFT, 1);
		forced_shift = 1;
	}
	send_key(k->nk, 1);
	sync_input();
	typed(now);
}

static void key_up(const struct key *k)
{
	send_key(k->nk, 0);
	if (forced_shift) {
		send_key(NK_SHIFT, 0);
		forced_shift = 0;
	}
	sync_input();
	/* "for the next key" ends with it */
	for (int m = 0; m < 4; m++)
		if (u.mods[m] == 1)
			mod_set(m, 0);
}

static void enqueue(int move, int a, int b)
{
	struct act *x;

	if (u.qn == (int)(sizeof(u.q) / sizeof(u.q[0])))
		return;
	/* two waits in a row are one */
	if (move == 3 && u.qn && u.q[(u.qh + u.qn - 1) % (int)(sizeof(u.q) / sizeof(u.q[0]))].move == 3)
		return;
	x = &u.q[(u.qh + u.qn++) % (int)(sizeof(u.q) / sizeof(u.q[0]))];
	x->move = move;
	x->a = a;
	x->b = b;
	/* two moves in a row are one (both stay inside the screen, so no edge
	 * holds the pointer back on the way); a push is always its own: it
	 * works by the edge holding the pointer back */
	if (move == 1 && u.qn > 1) {
		struct act *p = &u.q[(u.qh + u.qn - 2) % (int)(sizeof(u.q) / sizeof(u.q[0]))];

		if (p->move == 1) {
			p->a += a;
			p->b += b;
			u.qn--;
		}
	}
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* a wait is over: two of the guest's frames began since the mouse last
 * sent something (or, without its frame count, our frames ran out) */
static int wait_over(struct act *x, uint64_t now)
{
	if (u.frames_known)
		return u.frames - u.sent_frames >= GUEST_FRAMES || now - u.sent_ms >= WAIT_MAX_MS;
	return x->a-- <= 0;
}

static void sent(uint64_t now)
{
	u.sent_frames = u.frames;
	u.sent_ms = now;
}

/* what can go to the guest's mouse this frame */
static void pump(uint64_t now)
{
	int moved = 0;

	while (u.qn) {
		struct act *x = &u.q[u.qh];

		if (x->move == 3) {
			if (!wait_over(x, now))
				break;
		} else if (x->move) {
			int dx, dy;

			if (moved)
				break;
			dx = clampi(x->a, -CHUNK, CHUNK);
			dy = clampi(x->b, -CHUNK, CHUNK);
			u.ops->rel(u.o, dx, dy);
			u.ops->sync(u.o);
			sent(now);
			x->a -= dx;
			x->b -= dy;
			moved = 1;
			if (x->a || x->b)
				break;
		} else {
			if (moved)
				break;	/* the move's last packets first */
			u.ops->btn(u.o, x->a, x->b);
			u.ops->sync(u.o);
			sent(now);
			u.qh = (u.qh + 1) % (int)(sizeof(u.q) / sizeof(u.q[0]));
			u.qn--;
			break;	/* one button a frame */
		}
		u.qh = (u.qh + 1) % (int)(sizeof(u.q) / sizeof(u.q[0]));
		u.qn--;
	}
}

static void ptr_to(int gx, int gy, int push)
{
	if (gx < 0) gx = 0;
	if (gy < 0) gy = 0;
	if (gx >= u.sw) gx = u.sw - 1;
	if (gy >= u.sh) gy = u.sh - 1;
	if (push || !u.ptr_known) {
		enqueue(2, -COUNTS * (u.sw + 64), COUNTS * (u.sh + 64));
		u.ptr_x = 0;
		u.ptr_y = u.sh - 1;
		u.ptr_known = 1;
	}
	if (gx != u.ptr_x || gy != u.ptr_y)
		enqueue(1, COUNTS * (gx - u.ptr_x), COUNTS * (gy - u.ptr_y));
	u.ptr_x = gx;
	u.ptr_y = gy;
}

static void view_to_guest(int x, int y, int *gx, int *gy)
{
	*gx = (int)((long)(x + u.view_x) * u.d / u.n);
	*gy = (int)((long)(y + u.view_y) * u.d / u.n);
}

/* (the queue goes out a frame at a time, in nui_tick: never more than the
 * PS/2 queue holds between two of the guest's reads) */
static void mouse_btn(int right, int down)
{
	if (!down)
		enqueue(3, CLICK_FRAMES, 0);	/* the move before it seen with the button down */
	enqueue(0, right, down);
	enqueue(3, CLICK_FRAMES, 0);		/* the button seen before anything else */
}

static void click(int right)
{
	mouse_btn(right, 1);
	mouse_btn(right, 0);
}

/* pad: the pointer moved by what the finger moved (view pixels): as far on
 * the screen at every zoom, so it keeps its place beside the finger; the
 * view follows it */
static void pad_move(int dx, int dy)
{
	long mx = (long)(u.sw - 1) << 8, my = (long)(u.sh - 1) << 8;

	u.pad_x += (long)dx * u.d * 256 / u.n;
	u.pad_y += (long)dy * u.d * 256 / u.n;
	if (u.pad_x < 0) u.pad_x = 0;
	if (u.pad_x > mx) u.pad_x = mx;
	if (u.pad_y < 0) u.pad_y = 0;
	if (u.pad_y > my) u.pad_y = my;
	ptr_to((int)(u.pad_x >> 8), (int)(u.pad_y >> 8), 0);
	sync_input();
	u.focus_x = u.ptr_x;
	u.focus_y = u.ptr_y;
	show_point(u.ptr_x, u.ptr_y, 16);
	mark_set(1, u.t_state == TS_PDRAG);
}

/* ---- public ---- */
void nui_init(uint32_t *back, int stride, const struct nui_ops *ops, void *o)
{
	memset(&u, 0, sizeof(u));
	u.back = back;
	u.stride = stride;
	u.ops = ops;
	u.o = o;
	u.zoom = 2;
	u.n = u.d = 1;
	u.kb_shown = 1;
	/* TempleOS's command line after its start (templeos/mkstate.sh) */
	u.focus_x = 80;
	u.focus_y = 172;
	u.dirty_kb = 1;
	view_dirty_all();
}

void nui_source(const uint32_t *px_, int w, int h, int stride)
{
	int sizes = !px_ || w != u.sw || h != u.sh;

	u.src = px_;
	u.sw = px_ ? w : 0;
	u.sh = px_ ? h : 0;
	u.sstride = stride;
	if (sizes) {
		free(u.cell);
		u.cell = NULL;
		u.cw = (u.sw + 7) / 8;
		u.ch = (u.sh + 7) / 8;
		if (px_)
			u.cell = calloc((size_t)u.cw * u.ch, sizeof(*u.cell));
		u.ptr_known = 0;
		scale_tables();
		clamp_view();
		show_point(u.focus_x, u.focus_y, 24);
	}
	view_dirty_all();
}

void nui_source_update(int x, int y, int w, int h, uint64_t now)
{
	if (!u.src || w <= 0 || h <= 0)
		return;
	if (x < 0) w += x, x = 0;
	if (y < 0) h += y, y = 0;
	if (x + w > u.sw) w = u.sw - x;
	if (y + h > u.sh) h = u.sh - y;
	if (w <= 0 || h <= 0)
		return;
	/* the view's part of it, to draw again */
	view_dirty((int)((long)x * u.n / u.d) - u.view_x - 1, (int)((long)y * u.n / u.d) - u.view_y - 1,
		   (int)(((long)(x + w) * u.n + u.d - 1) / u.d) - u.view_x + 1,
		   (int)(((long)(y + h) * u.n + u.d - 1) / u.d) - u.view_y + 1);
	/* which 8 x 8 cells changed: soon after a key, the one nearest to
	 * what was typed into before is where typing goes on (TempleOS's top
	 * line, its clock and frame count, is left out) */
	int lone = 0, lone_x = 0, lone_y = 0;

	for (int cy = y / 8; cy <= (y + h - 1) / 8 && cy < u.ch; cy++)
		for (int cx = x / 8; cx <= (x + w - 1) / 8 && cx < u.cw; cx++) {
			uint32_t hsh = 2166136261u;

			for (int j = cy * 8; j < cy * 8 + 8 && j < u.sh; j++) {
				const uint32_t *row = u.src + (long)j * u.sstride;

				for (int i = cx * 8; i < cx * 8 + 8 && i < u.sw; i++)
					hsh = (hsh ^ (row[i] & 0xffffffu)) * 16777619u;
			}
			if (hsh == u.cell[cy * u.cw + cx])
				continue;
			u.cell[cy * u.cw + cx] = hsh;
			if (cy < 2)
				continue;
			/* (not further right than a few characters: what is typed goes
			 * there, what a command prints and its next prompt start on
			 * the left; the AutoComplete window, at the right, reacts at
			 * once when a command's output may take a while) */
			if (u.key_ms && now - u.key_ms <= CURSOR_MS && cx * 8 + 4 <= u.anchor_x + 64) {
				lone++;
				lone_x = cx * 8 + 4;
				lone_y = cy * 8 + 4;
			}
			if (u.key_ms && now - u.key_ms <= FOCUS_MS && cx * 8 + 4 <= u.anchor_x + 64) {
				long dx = cx * 8 + 4 - u.anchor_x, dy = cy * 8 + 4 - u.anchor_y, dd = 4 * dx * dx + dy * dy;

				if (u.best_d < 0 || dd < u.best_d) {
					u.best_d = dd;
					u.focus_x = cx * 8 + 4;
					u.focus_y = cy * 8 + 4;
					u.pan_due = 1;
					u.cand_ms = now;
				}
			}
		}
	/* one cell alone, after the first moment: the cursor, or the next
	 * prompt */
	if (lone == 1 && now - u.key_ms > FOCUS_MS && (lone_x != u.focus_x || lone_y != u.focus_y)) {
		u.focus_x = lone_x;
		u.focus_y = lone_y;
		u.pan_due = 1;
		u.cand_ms = now;
	}
}

void nui_touch(int tpx, int tpy, int down, uint64_t now)
{
	int x = tpy, y = NUI_PW - 1 - tpx, gx, gy;	/* panel to the sideways view */

	if (down && !u.t_down) {
		u.t_down = 1;
		u.t_x0 = u.t_lx = x;
		u.t_y0 = u.t_ly = y;
		u.t_ms = now;
		if (u.kb_shown && y >= KB_Y) {
			int r = (y - KB_Y) / ROW_H;

			if (r >= ROWS)
				r = ROWS - 1;
			for (int i = 0; i < nkeys(r); i++) {
				int kx, kw;

				key_box(r, i, &kx, &kw);
				if (x >= kx && x < kx + kw) {
					const struct key *k = &layers[u.layer][r][i];

					u.t_state = TS_KEY;
					u.t_row = r;
					u.t_col = i;
					u.t_rep = 0;
					if (k->kind == KK_KEY) {
						unsigned char ch = k->label ? (strlen(k->label) == 1 ? (unsigned char)k->label[0] : 0)
									    : (unsigned char)key_char(k->nk, k->shifted || shift_on());

						if (ch)
							pop_set(1, ch, r, kx, kw);
						key_down(k, now);
						u.rep_at = now + REPEAT_MS;
					}
					u.dirty_kb = 1;
					return;
				}
			}
			u.t_state = TS_DONE;
			return;
		}
		if (!u.kb_shown && x >= NUI_W - TAB_W - 6 && y >= NUI_H - TAB_H - 6) {
			u.t_state = TS_TAB;
			return;
		}
		if (!u.src) {
			u.t_state = TS_DONE;
			return;
		}
		u.t_state = TS_PRESS;
		u.t_mode = u.tmode;
		u.t_dx = u.t_dy = 0;
		u.key_ms = 0;		/* the view is the user's now: no more following */
		u.pan_due = 0;
		if (u.t_mode != NUI_PAD)
			view_to_guest(x, y, &gx, &gy);		/* under the finger */
		else if (u.ptr_known)
			gx = u.ptr_x, gy = u.ptr_y;		/* pad: where it is */
		else
			view_to_guest(NUI_W / 2, view_h() / 2, &gx, &gy);	/* the first time: the middle */
		ptr_to(gx, gy, !u.ptr_known || now - u.push_ms >= PUSH_MS);
		if (now - u.push_ms >= PUSH_MS)
			u.push_ms = now;
		sync_input();
		u.pad_x = (long)u.ptr_x << 8;
		u.pad_y = (long)u.ptr_y << 8;
		u.focus_x = u.ptr_x;
		u.focus_y = u.ptr_y;
		if (u.t_mode == NUI_PAD)
			mark_set(1, 0);
		return;
	}
	if (down && u.t_down) {
		int dx = x - u.t_x0, dy = y - u.t_y0;

		if ((u.t_state == TS_PRESS || u.t_state == TS_PHOLD) && dx * dx + dy * dy > TAP_MOVE * TAP_MOVE) {
			if (u.t_mode == NUI_PAD) {
				/* held still first: a drag; else the pointer moves (the
				 * whole way from where the finger went down) */
				if (u.t_state == TS_PHOLD) {
					u.t_state = TS_PDRAG;
					mouse_btn(0, 1);
				} else {
					u.t_state = TS_PMOVE;
				}
				u.t_dx = dx;
				u.t_dy = dy;
				pad_move(dx, dy);
				u.t_lx = x;
				u.t_ly = y;
				return;
			} else if (u.t_mode == NUI_PAN) {
				u.t_state = TS_PAN;
			} else {
				u.t_state = TS_DRAG;
				mouse_btn(0, 1);
			}
		}
		if (u.t_state == TS_PMOVE || u.t_state == TS_PDRAG) {
			if (x != u.t_lx)
				u.t_dx = x - u.t_lx;
			if (y != u.t_ly)
				u.t_dy = y - u.t_ly;
			pad_move(x - u.t_lx, y - u.t_ly);
		} else if (u.t_state == TS_DRAG) {
			if (y >= view_h())
				y = view_h() - 1;
			view_to_guest(x, y, &gx, &gy);
			ptr_to(gx, gy, 0);
			sync_input();
			u.focus_x = u.ptr_x;
			u.focus_y = u.ptr_y;
		} else if (u.t_state == TS_PAN) {
			u.view_x -= x - u.t_lx;
			u.view_y -= y - u.t_ly;
			clamp_view();
			view_dirty_all();
		}
		u.t_lx = x;
		u.t_ly = y;
		return;
	}
	if (!down && u.t_down) {
		u.t_down = 0;
		switch (u.t_state) {
		case TS_PRESS:
			click(0);	/* pad: where the pointer is; tap, pan: where the finger was */
			break;
		case TS_PHOLD:
			click(1);	/* pad: held still, let go */
			break;
		case TS_DRAG:
		case TS_PDRAG:
			mouse_btn(0, 0);
			break;
		case TS_TAB:
			show_kb(1);
			break;
		case TS_KEY: {
			const struct key *k = &layers[u.layer][u.t_row][u.t_col];

			pop_set(0, 0, 0, 0, 0);
			switch (k->kind) {
			case KK_KEY: key_up(k); break;
			case KK_MOD: mod_tap(k->nk); break;
			case KK_FN: u.layer = !u.layer; break;
			case KK_HIDE: show_kb(0); break;
			case KK_ZOOMIN: set_zoom(u.zoom + 1, now); break;
			case KK_ZOOMOUT: set_zoom(u.zoom - 1, now); break;
			case KK_MODE:
				u.tmode = (u.tmode + 1) % 3;
				say_label(u.tmode == NUI_PAD ? "pad" : u.tmode == NUI_TAP ? "tap" : "pan", now);
				view_dirty(0, 0, 48, 24);
				log_state();
				break;
			}
			u.dirty_kb = 1;
			break;
		}
		}
		if (u.t_mode == NUI_PAD && u.mark_on) {
			mark_set(1, 0);
			u.mark_until = now + MARK_MS;
		}
		u.t_state = TS_NONE;
	}
}

void nui_button(int b, int down, uint64_t now)
{
	if (b < 0 || b > NB_PLAY)
		return;
	if (down)
		u.btn_ms[b] = now;
	switch (b) {
	case NB_HOME:
	case NB_POWER:
		/* a press: the keyboard; held 2 s, Home restarts the iPod (the kernel) */
		if (!down && now - u.btn_ms[b] < 1500)
			show_kb(!u.kb_shown);
		break;
	case NB_VOLUP:
		if (down)
			set_zoom(u.zoom + 1, now);
		break;
	case NB_VOLDOWN:
		if (down)
			set_zoom(u.zoom - 1, now);
		break;
	case NB_PLAY:
		send_key(NK_RET, down);
		sync_input();
		if (down)
			typed(now);
		break;
	}
}

void nui_guest_frames(unsigned count)
{
	if (count != u.frames)
		u.frames_known = 1;
	u.frames = count;
}

void nui_tick(uint64_t now)
{
	pump(now);
	if (u.pan_due && now - u.cand_ms >= SETTLE_MS && u.t_state != TS_DRAG && u.t_state != TS_PAN) {
		u.pan_due = 0;
		show_point(u.focus_x, u.focus_y, 24);
	}
	if (u.t_state == TS_PRESS && now - u.t_ms >= LONG_MS) {
		if (u.t_mode == NUI_PAD) {
			u.t_state = TS_PHOLD;	/* let go: the right button; moved: a drag */
			mark_set(1, 1);
		} else {
			click(1);
			u.t_state = TS_DONE;
		}
	}
	if ((u.t_state == TS_PMOVE || u.t_state == TS_PDRAG) && u.t_down) {
		/* the finger at the view's edge, going that way: the pointer goes on */
		int ex = u.t_lx < EDGE && u.t_dx < 0 ? -4 : u.t_lx >= NUI_W - EDGE && u.t_dx > 0 ? 4 : 0;
		int ey = u.t_ly < EDGE && u.t_dy < 0 ? -4 : u.t_ly >= view_h() - EDGE && u.t_dy > 0 ? 4 : 0;

		if (ex || ey)
			pad_move(ex, ey);
	}
	if (u.mark_on && !u.t_down && now >= u.mark_until)
		mark_set(0, 0);
	if (u.t_state == TS_KEY && layers[u.layer][u.t_row][u.t_col].kind == KK_KEY && now >= u.rep_at) {
		/* held: the key again, as a PC keyboard's typematic repeat */
		send_key(layers[u.layer][u.t_row][u.t_col].nk, 1);
		sync_input();
		typed(now);
		u.rep_at = now + REPEAT_EVERY;
	}
	if (u.t_state == TS_DRAG) {
		/* dragging at the view's edge moves the view */
		int ox = u.view_x, oy = u.view_y, gx, gy;

		if (u.t_lx < 12) u.view_x -= 8;
		if (u.t_lx > NUI_W - 12) u.view_x += 8;
		if (u.t_ly < 12) u.view_y -= 8;
		if (u.t_ly > view_h() - 12) u.view_y += 8;
		clamp_view();
		if (ox != u.view_x || oy != u.view_y) {
			view_dirty_all();
			view_to_guest(u.t_lx, u.t_ly < view_h() ? u.t_ly : view_h() - 1, &gx, &gy);
			ptr_to(gx, gy, 0);
			sync_input();
		}
	}
	if (u.label && now >= u.label_until) {
		u.label = NULL;
		view_dirty(NUI_W / 2 - 100, 0, NUI_W / 2 + 100, 24);
	}
}

int nui_render(int *row0, int *row1)
{
	int drew = 0;

	if (u.dirty_view) {
		u.dirty_view = 0;
		draw_view(u.ux0, u.uy0, u.ux1, u.uy1);
		draw_overlays(u.ux0, u.uy0, u.ux1, u.uy1);
		drew = 1;
	}
	if (u.dirty_kb) {
		u.dirty_kb = 0;
		if (u.kb_shown)
			draw_kb();
		drew = 1;
	}
	if (u.pop_on && u.kb_shown && (drew || u.pop_dirty)) {
		u.pop_dirty = 0;
		draw_pop();
	}
	if (u.dirty_rows[1] <= u.dirty_rows[0])
		return 0;
	*row0 = u.dirty_rows[0];
	*row1 = u.dirty_rows[1] - 1;
	u.dirty_rows[0] = u.dirty_rows[1] = 0;	/* (what nui_splash drew counts too) */
	return 1;
}

void nui_splash(const char *line1, const char *line2)
{
	int vh = view_h();

	rect(0, 0, NUI_W, vh, C_BG);
	if (line1)
		text((NUI_W - 16 * (int)strlen(line1)) / 2, vh / 2 - 20, line1, 2, C_TEXT);
	if (line2)
		text((NUI_W - 8 * (int)strlen(line2)) / 2, vh / 2 + 6, line2, 1, 0xff8b949eu);
	u.dirty_view = 0;	/* drawn: the view stays this until there is a screen */
	u.dirty_kb = 1;
}

void nui_get_state(struct nui_state *s)
{
	s->zoom = u.zoom;
	s->kb_shown = u.kb_shown;
	s->layer = u.layer;
	s->touch = u.tmode;
	s->view_x = u.view_x;
	s->view_y = u.view_y;
	s->ptr_x = u.ptr_x;
	s->ptr_y = u.ptr_y;
	s->focus_x = u.focus_x;
	s->focus_y = u.focus_y;
	s->shift = u.mods[0];
	s->ctrl = u.mods[1];
	s->alt = u.mods[2];
	s->win = u.mods[3];
}
