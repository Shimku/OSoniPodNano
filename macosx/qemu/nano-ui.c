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
#include <stdarg.h>
#include <stdio.h>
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
#define COUNTS 2		/* the guest's mouse counts a guest pixel (PS/2, TempleOS) */
static int counts = COUNTS;	/* 1 for a Mac (nui_mac): Mac OS X with its acceleration off */
/* a Mac: the pointer is where the saved machine left it, (0, 0), and it
 * moves exactly as far as told, so it is never pushed into a corner (a
 * busy Mac OS X adds up the moves before it holds the pointer at the
 * screen's edge, and the push and the move then cancel) */
static int no_push;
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
#define MAC_MARK_MS 3000	/* a Mac's: its own pointer is small at 0.4, and drawn late */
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
	 * wait (a: our frames left, without the guest's frame count), 4 a key
	 * (a the key, b down: a Mac's Control around a click) */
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
	/* a Mac's pad: the touch screen's own time of the report (nui_touch_time),
	 * of the one before, and the finger's speed (view pixels a second): from
	 * the distance since the last report with a later time (the iPod reads
	 * up to four at once, all with the same time) */
	uint64_t ev_ms, sp_t;
	int speed, sp_dist;
	/* a Mac's pad: how far the finger went on past the screen's edges in
	 * this touch (guest pixels, each way), sent on to the Mac (edge_push) */
	int over_x, over_y;
	/* keyboard */
	int kb_shown, layer, mods[4], tmode, t_mode;	/* t_mode: tmode when the finger went down */
	/* pad: where the pointer goes, in 1/256 guest pixels; its ring (in
	 * guest pixels, on or not, lit while a button is armed or held) */
	long pad_x, pad_y;
	int mark_on, mark_lit, mark_gx, mark_gy;
	/* a Mac's drag lock: the button still down after the finger lifted
	 * from a drag (a busy Mac sees the press seconds later, and a drag
	 * whose button is up by then is no drag); a tap lets go */
	int drag_lock;
	/* while locked, the pointer a pixel aside and back now and then: the
	 * Finder starts a drag on a move it sees while it watches the button,
	 * and the busy Mac only starts watching after the finger's moves */
	int wiggle_dir;
	uint64_t wiggle_at;
	uint64_t mark_until;
	/* the key held, larger, above the finger */
	int pop_on, pop_x, pop_y, pop_dirty;
	unsigned char pop_ch;
	/* buttons: when each went down, and which are down */
	uint64_t btn_ms[5];
	int btn_down[5];
	/* a Mac: the iPod's load (Volume - held), lines and until when */
	char status[8][56];
	int status_n;
	uint64_t status_until;
	/* a Mac's warm-up (nui_warmup): on, the step, when it began, when the
	 * guest's picture last changed, whether it changed in this step */
	int warm_on, warm_step, warm_changed;
	uint64_t warm_at, warm_sent, warm_began, src_changed;
	/* the CPU's idle time (nui_idle_sample): the last samples, ms, the
	 * kernel's time for them and ours */
	uint64_t idle_ms[8], idle_k[8], idle_t[8];
	int idle_n;
	/* QEMU's count of translated blocks (nui_code_sample), when it last changed */
	unsigned code_n;
	int code_seen;
	uint64_t code_at;
	/* drawing */
	int dirty_view, dirty_kb, dirty_rows[2];
	int ux0, uy0, ux1, uy1;		/* a part of the view to draw again */
	const char *label;
	uint64_t label_until;
	int label_shown;
} u;

enum { TS_NONE, TS_PRESS, TS_DRAG, TS_PAN, TS_DONE, TS_KEY, TS_TAB, TS_PMOVE, TS_PHOLD, TS_PDRAG };
static const int mod_nk[4] = { NK_SHIFT, NK_CTRL, NK_ALT, NK_META };
/* a Mac guest (NANO_MAC: Mac OS X): the modifiers read cmd, opt and
 * ctrl (ctrl's key sends Command, which a Mac uses most), and win is a
 * modifier like the others */
static int mac_keys;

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
	} else if (u.zoom == 1 && mac_keys) {
		u.n = 2;		/* a Mac at the iPod's shape: its full width is the whole screen */
		u.d = 3;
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
	const char *z1 = mac_keys ? "larger" : zn[1];
	char b[96];

	if (!u.ops->log)
		return;
	strcpy(b, "zoom ");
	strcat(b, u.zoom == 1 ? z1 : zn[u.zoom]);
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
	static const char *const mac_names[4] = { "whole screen", "larger", "one to one", "double" };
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
	say_label(mac_keys ? mac_names[z] : names[z], now);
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
/*
 * The view, scaled from the guest's picture. The back buffer is the iPod's
 * screen turned (a view row is a column of it), so a view row at a time
 * wrote one word into each of up to 432 cache lines: on the iPod (32 KB L1,
 * no L2, 279 ns a miss) nearly every write missed. Now in bands of 16 view
 * rows, column by column: a band's column is 16 words together, and the
 * band's source rows stay in the cache from one column to the next. The
 * same pixels as before (tests/nano_ui_render_eq.c)
 */
static void draw_view(int x0, int y0, int x1, int y1)
{
	for (int yb = y0; yb < y1; yb += 16) {
		int ye = yb + 16 < y1 ? yb + 16 : y1;

		for (int x = x0; x < x1; x++) {
			int s = x + u.view_x;
			uint32_t *col = &u.back[x * u.stride + (NUI_PW - 1)];

			for (int y = yb; y < ye; y++) {
				int v = y + u.view_y;
				uint32_t c;

				if (!u.src || v < 0 || v >= u.sh2 || s < 0 || s >= u.sw2) {
					col[-y] = C_BG;
					continue;
				}
				if (u.d == 1) {		/* one to one, double */
					c = u.src[(long)(v / u.n) * u.sstride + s / u.n];
				} else {
					/* red and blue in one word, 16 bits apart, green in
					 * another: two multiplies a guest pixel, not three. The
					 * weights each way add up to 256, so no lane carries
					 * into the next (the same result as one channel at a
					 * time) */
					const struct taps *ty = &u.ty[v], *tx = &u.tx[s];
					uint32_t rb = 0, g = 0;

					for (int j = 0; j < ty->nt; j++) {
						const uint32_t *row = u.src + (long)(ty->i0 + j) * u.sstride + tx->i0;
						uint32_t hrb = 0, hg = 0;

						for (int i = 0; i < tx->nt; i++) {
							uint32_t p = row[i];

							hrb += (p & 0xff00ffu) * tx->w[i];
							hg += (p & 0x00ff00u) * tx->w[i];
						}
						rb += ((hrb >> 8) & 0xff00ffu) * ty->w[j];
						g += ((hg >> 8) & 0x00ff00u) * ty->w[j];
					}
					c = ((rb >> 8) & 0xff00ffu) | ((g >> 8) & 0x00ff00u);
				}
				col[-y] = 0xff000000u | c;
			}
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
/* a Mac: Volume - held this long shows the iPod's load this long (the
 * display gives the text every second meanwhile, nui_status_text) */
#define STATUS_HOLD_MS 1000
#define STATUS_MS 12000
#define STATUS_Y 26
#define STATUS_H (6 + 11 * 8)	/* the most: 8 lines (the load, then the profile) */

#define TAB_W 40
#define TAB_H 18
static void draw_overlays(int x0, int y0, int x1, int y1)
{
	draw_mark(x0, y0, x1, y1);
	if (!u.kb_shown && !mac_keys && x1 > NUI_W - TAB_W - 2 && y1 > NUI_H - TAB_H - 2) {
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
	if (u.status_n && y0 < STATUS_Y + STATUS_H) {
		rect(4, STATUS_Y, NUI_W - 8, 6 + 11 * u.status_n, C_KB);	/* opaque: the same however often drawn */
		for (int i = 0; i < u.status_n; i++)
			text(10, STATUS_Y + 5 + 11 * i, u.status[i], 1, C_TEXT);
	}
}

/* nothing of ours moving or waiting: no finger, no queued input, no ring,
 * label, load figures or locked drag (the display may refresh less often) */
int nui_still(void)
{
	return !u.qn && !u.t_down && !u.mark_on && !u.label && !u.status_n && !u.drag_lock && !u.pan_due;
}

int nui_status_wanted(uint64_t now)
{
	return mac_keys && now < u.status_until;
}

/* the text in lines of at most 53 characters, broken at spaces */
void nui_status_text(const char *s, uint64_t now)
{
	int n = 0;

	while (*s && n < 8) {
		int len = (int)strlen(s), cut = len;

		if (len > 53) {
			cut = 53;
			while (cut > 20 && s[cut] != ' ')
				cut--;
		}
		memcpy(u.status[n], s, cut);
		u.status[n][cut] = 0;
		n++;
		s += cut;
		while (*s == ' ')
			s++;
	}
	u.status_n = n;
	view_dirty(0, STATUS_Y, NUI_W, STATUS_Y + STATUS_H);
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
			if (k->kind == KK_MOD && mac_keys)
				l = k->nk == NK_CTRL ? "cmd" : k->nk == NK_ALT ? "opt" : k->nk == NK_META ? "ctrl" : l;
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
			mod_set(m, nk == NK_META && !mac_keys ? (u.mods[m] ? 0 : 2) : (u.mods[m] + 1) % 3);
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
	/* two waits in a row are one, the longer */
	if (move == 3 && u.qn && u.q[(u.qh + u.qn - 1) % (int)(sizeof(u.q) / sizeof(u.q[0]))].move == 3) {
		struct act *w = &u.q[(u.qh + u.qn - 1) % (int)(sizeof(u.q) / sizeof(u.q[0]))];

		if (a > w->a)
			w->a = a;
		return;
	}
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

/* NANO_TRACE set: what goes to the guest's mouse, in the log (tests) */
static void trace(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void trace(const char *fmt, ...)
{
	static int on = -1;
	char b[96];
	va_list ap;

	if (on < 0)
		on = getenv("NANO_TRACE") != NULL;
	if (!on || !u.ops || !u.ops->log)
		return;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	u.ops->log(u.o, b);
}

/* always in the log (the warm-up's steps) */
static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...)
{
	char b[96];
	va_list ap;

	if (!u.ops || !u.ops->log)
		return;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	u.ops->log(u.o, b);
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
		} else if (x->move == 4) {
			if (moved)
				break;
			trace("key %s %s", nui_key_names[x->a], x->b ? "down" : "up");
			send_key(x->a, x->b);
			sync_input();
			sent(now);
			u.qh = (u.qh + 1) % (int)(sizeof(u.q) / sizeof(u.q[0]));
			u.qn--;
			break;
		} else if (x->move) {
			int dx, dy;

			if (moved)
				break;
			dx = clampi(x->a, -CHUNK, CHUNK);
			dy = clampi(x->b, -CHUNK, CHUNK);
			trace("rel %d %d (%s)", dx, dy, x->move == 2 ? "push" : "move");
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
			trace("button %s %s", x->a ? "right" : "left", x->b ? "down" : "up");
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
		enqueue(2, -counts * (u.sw + 64), counts * (u.sh + 64));
		u.ptr_x = 0;
		u.ptr_y = u.sh - 1;
		u.ptr_known = 1;
	}
	if (gx != u.ptr_x || gy != u.ptr_y)
		enqueue(1, counts * (gx - u.ptr_x), counts * (gy - u.ptr_y));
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

#define MAC_KEY_FRAMES 8	/* a Mac's Control: in before the click, out after it */
#define WIGGLE_MS 700		/* a locked drag's pixel aside and back, this often */
static void click(int right)
{
	if (right && mac_keys) {
		/* Mac OS X 10.0 takes no second ADB button: its contextual menu is
		 * Control and a click (the Control key: NK_META, see nui_mac). The
		 * keyboard and the mouse are polled apart, so the key goes in
		 * well before the click and out well after it */
		enqueue(4, NK_META, 1);
		enqueue(3, MAC_KEY_FRAMES, 0);
		mouse_btn(0, 1);
		mouse_btn(0, 0);
		enqueue(3, MAC_KEY_FRAMES, 0);
		enqueue(4, NK_META, 0);
		enqueue(3, CLICK_FRAMES, 0);
		return;
	}
	mouse_btn(right, 1);
	mouse_btn(right, 0);
}

/* pad: the pointer moved by what the finger moved (view pixels): as far on
 * the screen at every zoom, so it keeps its place beside the finger; the
 * view follows it */
/* a Mac: the finger going on past the screen's edge goes on to the Mac too
 * (up to a screen each way a touch). Its pointer stops at the edge, so
 * wherever it lags behind ours (a move lost on the way) it is back with
 * ours there. Each its own step (move 2): never summed with a move back */
static void edge_push(long ox, long oy)
{
	int px = (int)(ox / 256), py = (int)(oy / 256);
	int rx = u.sw - u.over_x, ry = u.sh - u.over_y;

	if (px < -rx) px = -rx;
	if (px > rx) px = rx;
	if (py < -ry) py = -ry;
	if (py > ry) py = ry;
	if (!px && !py)
		return;
	u.over_x += px < 0 ? -px : px;
	u.over_y += py < 0 ? -py : py;
	enqueue(2, counts * px, counts * py);
}

static void pad_move(int dx, int dy, int gain)
{
	long mx = (long)(u.sw - 1) << 8, my = (long)(u.sh - 1) << 8;
	long ox = 0, oy = 0;

	u.pad_x += (long)dx * gain * u.d / u.n;
	u.pad_y += (long)dy * gain * u.d / u.n;
	if (u.pad_x < 0) ox = u.pad_x, u.pad_x = 0;
	if (u.pad_x > mx) ox = u.pad_x - mx, u.pad_x = mx;
	if (u.pad_y < 0) oy = u.pad_y, u.pad_y = 0;
	if (u.pad_y > my) oy = u.pad_y - my, u.pad_y = my;
	ptr_to((int)(u.pad_x >> 8), (int)(u.pad_y >> 8), 0);
	if (mac_keys && (ox || oy))
		edge_push(ox, oy);
	sync_input();
	u.focus_x = u.ptr_x;
	u.focus_y = u.ptr_y;
	show_point(u.ptr_x, u.ptr_y, 16);
	mark_set(1, u.t_state == TS_PDRAG);
}

/* how far the pointer goes for what the finger moved, in 1/256: as far
 * (256) for TempleOS; for a Mac by the finger's speed, as a laptop's
 * trackpad: slower than the finger when it moves slowly (Mac OS X's close
 * boxes and menus are small at the whole screen's 0.4), up to 2.4 times as
 * far when it sweeps (across the screen in half of it). The speed comes
 * from the touch screen's own times of its reports: QEMU may read a few
 * at once */
#define SLOW_PPS 100		/* view pixels a second: 0.6 at or below */
#define FAST_PPS 1000		/* 2.4 at or above */
static int pad_gain(int dx, int dy, uint64_t now)
{
	uint64_t t = u.ev_ms ? u.ev_ms : now;
	int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
	int dist = adx > ady ? adx + ady / 2 : ady + adx / 2;

	if (!mac_keys)
		return 256;
	/* reports with the same time (read together) add up; the speed is
	 * the distance since the last later one over the time between,
	 * smoothed over about 30 ms */
	u.sp_dist += dist;
	if (!u.sp_t || t < u.sp_t) {
		u.sp_t = t;
	} else if (t > u.sp_t) {
		int dt = t - u.sp_t > 100 ? 100 : (int)(t - u.sp_t);
		int v = u.sp_dist * 1000 / dt;

		u.speed += (v - u.speed) * dt / (dt + 30);
		u.sp_t = t;
		u.sp_dist = 0;
	}
	if (u.speed <= SLOW_PPS)
		return 154;
	if (u.speed >= FAST_PPS)
		return 614;
	return 154 + (u.speed - SLOW_PPS) * (614 - 154) / (FAST_PPS - SLOW_PPS);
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

/* a Mac guest: the keys as above (the display sends Command for the key
 * labelled cmd, Control for ctrl: NK_META), touch as a trackpad (the pointer
 * from where the saved machine left it, the top left corner), and it opens
 * on the whole screen (Mac OS X at 1080 x 600, the iPod's shape), the
 * keyboard hidden */
void nui_mac(void)
{
	mac_keys = 1;
	counts = 1;	/* QEMU's ADB mouse, one count a pixel (Mac OS X's acceleration off) */
	no_push = 1;
	u.ptr_known = 1;
	u.ptr_x = 0;
	u.ptr_y = 0;
	u.tmode = NUI_PAD;
	u.zoom = 0;
	u.kb_shown = 0;
	u.focus_x = 0;
	u.focus_y = 0;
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
		if (!no_push)
			u.ptr_known = 0;	/* a Mac keeps its pointer where it was */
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
	u.src_changed = now;
	u.warm_changed = 1;
	if (u.warm_on)
		return;		/* behind the warm-up's screen */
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
	 * line, its clock and frame count, is left out). Not for a Mac: its
	 * view follows the pointer, and hashing each changed pixel of 1080 x
	 * 600 costs the iPod's CPU */
	int lone = 0, lone_x = 0, lone_y = 0;

	if (mac_keys)
		return;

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

	if (u.warm_on)
		return;		/* the warm-up's own taps go to the Mac now */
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
		if (!u.kb_shown && !mac_keys && x >= NUI_W - TAB_W - 6 && y >= NUI_H - TAB_H - 6) {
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
		u.speed = 0;
		u.sp_t = 0;
		u.sp_dist = 0;
		u.over_x = u.over_y = 0;
		u.key_ms = 0;		/* the view is the user's now: no more following */
		u.pan_due = 0;
		if (u.t_mode != NUI_PAD)
			view_to_guest(x, y, &gx, &gy);		/* under the finger */
		else if (u.ptr_known)
			gx = u.ptr_x, gy = u.ptr_y;		/* pad: where it is */
		else
			view_to_guest(NUI_W / 2, view_h() / 2, &gx, &gy);	/* the first time: the middle */
		ptr_to(gx, gy, !u.ptr_known || (!no_push && now - u.push_ms >= PUSH_MS));
		if (now - u.push_ms >= PUSH_MS)
			u.push_ms = now;
		sync_input();
		u.pad_x = (long)u.ptr_x << 8;
		u.pad_y = (long)u.ptr_y << 8;
		u.focus_x = u.ptr_x;
		u.focus_y = u.ptr_y;
		if (u.t_mode == NUI_PAD)
			mark_set(1, u.drag_lock);
		return;
	}
	if (down && u.t_down) {
		int dx = x - u.t_x0, dy = y - u.t_y0;

		if ((u.t_state == TS_PRESS || u.t_state == TS_PHOLD) && dx * dx + dy * dy > TAP_MOVE * TAP_MOVE) {
			if (u.t_mode == NUI_PAD) {
				/* held still first: a drag; else the pointer moves (the
				 * whole way from where the finger went down). A Mac's
				 * locked drag goes on with any move */
				if (u.t_state == TS_PHOLD || u.drag_lock) {
					u.t_state = TS_PDRAG;
					if (!u.drag_lock)
						mouse_btn(0, 1);
				} else {
					u.t_state = TS_PMOVE;
				}
				u.t_dx = dx;
				u.t_dy = dy;
				pad_move(dx, dy, mac_keys ? 154 : 256);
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
			pad_move(x - u.t_lx, y - u.t_ly, pad_gain(x - u.t_lx, y - u.t_ly, now));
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
		case TS_PHOLD:
			if (u.drag_lock) {	/* a Mac's locked drag: a tap drops */
				mouse_btn(0, 0);
				u.drag_lock = 0;
			} else {
				/* pad: where the pointer is; tap, pan: where the finger
				 * was. Held still, let go: the right button */
				click(u.t_state == TS_PHOLD);
			}
			break;
		case TS_PDRAG:
			if (mac_keys) {
				u.drag_lock = 1;	/* the button stays down: a tap drops */
				u.wiggle_dir = 0;
				u.wiggle_at = now + WIGGLE_MS;
				break;
			}
			mouse_btn(0, 0);
			break;
		case TS_DRAG:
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
			mark_set(1, u.drag_lock);	/* lit while a drag is locked */
			u.mark_until = now + (mac_keys ? MAC_MARK_MS : MARK_MS);
		}
		u.t_state = TS_NONE;
	}
}

void nui_touch_time(uint64_t ms)
{
	u.ev_ms = ms;
}

void nui_button(int b, int down, uint64_t now)
{
	if (b < 0 || b > NB_PLAY)
		return;
	if (down)
		u.btn_ms[b] = now;
	u.btn_down[b] = down;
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

/*
 * A Mac's warm-up: QEMU translates each piece of the Mac's code into the
 * iPod's the first time it runs, and on the iPod that is most of what
 * makes a first menu take 20 to 30 s (the same menu again: 3 s). So right
 * after the start, behind a screen of its own, the common things are done
 * once: the Applications window, the right-click menu, the menus used most. Each step waits until the Mac is done with it: the
 * iPod's CPU at least WARM_IDLE_PCT idle over the last WARM_IDLE_MS since
 * the step's input went out (the kernel's idle time, nui_idle_sample) and
 * the Mac's picture still for WARM_CALM_MS; without the idle time, the
 * picture still for WARM_STILL_MS (WARM_QUIET_MS when it never changed).
 * An open menu keeps the Mac busy (it follows the mouse), so a step before
 * the last is also done when QEMU has translated no new code for
 * WARM_CODE_MS (nui_code_sample) and the picture is still; the last waits
 * for the CPU to rest. At most WARM_MAX_MS; input reaches the Mac in
 * order, so a step that runs late is still done before the next.
 */
#define WARM_IDLE_PCT 60
#define WARM_IDLE_MS 2500
#define WARM_CALM_MS 1000
#define WARM_STILL_MS 2500
#define WARM_QUIET_MS 8000
#define WARM_CODE_MS 3000
#define WARM_MAX_MS 120000
enum { W_CLICK, W_RCLICK, W_CMD, W_OPTCMD, W_MOVE };
/*
 * The biggest first (on this computer's QEMU a Finder window was 57,000
 * blocks to translate, the first menu 36,000, the right-click menu 5,000,
 * each menu after the first a few hundred), the menus last, Go at the
 * very end: the iPod's RAM keeps best what was used last. The window is
 * Applications (Option-Command-A, as Go shows): the one most likely
 * opened first, and its many icons are the slow part.
 */
static const struct warm_step { int kind, x, y, nk; } warm_steps[] = {
	{ W_OPTCMD, 0, 0, NK_A }, { W_CMD, 0, 0, NK_W },	/* Applications, closed */
	{ W_RCLICK, 700, 380, 0 }, { W_CLICK, 1000, 460, 0 },	/* the right-click menu, closed */
	{ W_CLICK, 27, 10, 0 }, { W_CLICK, 27, 10, 0 },		/* the Apple menu: open, close */
	{ W_CLICK, 128, 10, 0 }, { W_CLICK, 128, 10, 0 },	/* File */
	{ W_CLICK, 218, 10, 0 }, { W_CLICK, 218, 10, 0 },	/* View */
	{ W_CLICK, 261, 10, 0 }, { W_CLICK, 261, 10, 0 },	/* Go */
	{ W_CLICK, 1000, 460, 0 },				/* the desktop: any menu left open closes */
	{ W_MOVE, 540, 300, 0 },				/* the pointer in the middle */
};
#define WARM_FIXED ((int)(sizeof(warm_steps) / sizeof(warm_steps[0])))
#define WARM_MAXN 40
/*
 * The steps of this warm-up: the fixed ones, with a saved Mac's own before
 * the last two (NANO_WARMUP_EXTRA: "c:X,Y" a click, "k:L" Command and the
 * letter L, ";" between; the demo's applications from the Dock, shown and
 * hidden again: "c:652,563;k:h")
 */
static struct warm_step wsteps[WARM_MAXN];
static int wn;
#define WARM_N wn

static int letter_nk(char c)
{
	char n[2] = { c, 0 };

	for (int i = 0; i < NK_COUNT; i++) {
		if (nui_key_names[i] && !strcmp(nui_key_names[i], n)) {
			return i;
		}
	}
	return -1;
}

static void warm_build(void)
{
	const char *e = getenv("NANO_WARMUP_EXTRA");

	wn = 0;
	for (int i = 0; i < WARM_FIXED - 2; i++) {
		wsteps[wn++] = warm_steps[i];
	}
	while (e && *e && wn < WARM_MAXN - 2) {
		int x, y, nk;
		char c;

		if (sscanf(e, "c:%d,%d", &x, &y) == 2) {
			wsteps[wn++] = (struct warm_step){ W_CLICK, x, y, 0 };
		} else if (sscanf(e, "k:%c", &c) == 1 && (nk = letter_nk(c)) >= 0) {
			wsteps[wn++] = (struct warm_step){ W_CMD, 0, 0, nk };
		}
		e = strchr(e, ';');
		if (e) {
			e++;
		}
	}
	wsteps[wn++] = warm_steps[WARM_FIXED - 2];
	wsteps[wn++] = warm_steps[WARM_FIXED - 1];
}

static void warm_screen(void)
{
	char b[48];
	int vh = view_h(), w = NUI_W - 120;

	snprintf(b, sizeof(b), "getting ready, step %d of %d", u.warm_step + 1, WARM_N);
	nui_splash("Mac OS X", b);
	text((NUI_W - 8 * 39) / 2, vh / 2 + 22, "so the first menus and windows are fast", 1, 0xff8b949eu);
	rect(60, vh / 2 + 44, w, 6, C_KEY);
	rect(60, vh / 2 + 44, w * u.warm_step / WARM_N, 6, C_TEXT);
}

static void warm_do(const struct warm_step *w)
{
	switch (w->kind) {
	case W_CLICK:
	case W_RCLICK:
		ptr_to(w->x, w->y, 0);
		sync_input();
		enqueue(3, CLICK_FRAMES, 0);
		click(w->kind == W_RCLICK);
		break;
	case W_CMD:	/* the key labelled cmd (NK_CTRL) sends Command on a Mac */
	case W_OPTCMD: {	/* and opt (NK_ALT) Option; Shift for Mac OS X 10.4's
			 * Applications (NANO_WARMUP_APPS=shift) */
		int mod = getenv("NANO_WARMUP_APPS") && !strcmp(getenv("NANO_WARMUP_APPS"), "shift") ? NK_SHIFT : NK_ALT;

		enqueue(4, NK_CTRL, 1);
		enqueue(3, MAC_KEY_FRAMES, 0);
		if (w->kind == W_OPTCMD) {
			enqueue(4, mod, 1);
			enqueue(3, MAC_KEY_FRAMES, 0);
		}
		enqueue(4, w->nk, 1);
		enqueue(3, MAC_KEY_FRAMES, 0);
		enqueue(4, w->nk, 0);
		enqueue(3, MAC_KEY_FRAMES, 0);
		if (w->kind == W_OPTCMD) {
			enqueue(4, mod, 0);
			enqueue(3, MAC_KEY_FRAMES, 0);
		}
		enqueue(4, NK_CTRL, 0);
		break;
	}
	case W_MOVE:
		ptr_to(w->x, w->y, 0);
		sync_input();
		break;
	}
}

/*
 * idle over the last WARM_IDLE_MS (percent), counting only time from
 * since on; -1 without samples (no /proc/nanokern/idle), -2 not enough yet
 */
static int warm_idle_pct(uint64_t since)
{
	int b = (u.idle_n - 1) % 8;

	if (!u.idle_n)
		return -1;
	for (int k = u.idle_n - 2; k >= 0 && u.idle_n - k <= 8; k--) {
		int a = k % 8;

		if (u.idle_t[a] < since)
			return -2;
		if (u.idle_t[b] - u.idle_t[a] >= WARM_IDLE_MS && u.idle_k[b] > u.idle_k[a])
			return (int)((u.idle_ms[b] - u.idle_ms[a]) * 100 / (u.idle_k[b] - u.idle_k[a]));
	}
	return -2;
}

void nui_code_sample(unsigned blocks, uint64_t now)
{
	if (!u.code_seen || blocks != u.code_n) {
		u.code_n = blocks;
		u.code_at = now;
		u.code_seen = 1;
	}
}

void nui_idle_sample(uint64_t idle_ms, uint64_t kern_ms, uint64_t now)
{
	if (u.idle_n && (now <= u.idle_t[(u.idle_n - 1) % 8] || kern_ms <= u.idle_k[(u.idle_n - 1) % 8]))
		return;
	u.idle_ms[u.idle_n % 8] = idle_ms;
	u.idle_k[u.idle_n % 8] = kern_ms;
	u.idle_t[u.idle_n % 8] = now;
	u.idle_n++;
}

static void warm_tick(uint64_t now)
{
	int pct, done, last = u.warm_step == WARM_N - 1;
	uint64_t calm, code_calm;

	if (u.qn) {	/* the step's input still going out */
		u.warm_sent = 0;
		return;
	}
	if (!u.warm_sent)
		u.warm_sent = now;
	if (now - u.warm_at < 2000)
		return;
	pct = warm_idle_pct(u.warm_sent);
	calm = u.warm_changed ? now - u.src_changed : now - u.warm_at;
	code_calm = now - (u.code_at > u.warm_sent ? u.code_at : u.warm_sent);
	if (pct != -1)	/* the kernel's idle time: the Mac is done when the CPU rests */
		done = pct >= WARM_IDLE_PCT && calm >= WARM_CALM_MS;
	else		/* without it: the Mac's picture still */
		done = u.warm_changed ? calm >= WARM_STILL_MS : calm >= WARM_QUIET_MS;
	if (!last && u.code_seen && code_calm >= WARM_CODE_MS && calm >= WARM_CALM_MS)
		done = 1;	/* no new code: done, even with a menu open */
	if (!done && now - u.warm_at < WARM_MAX_MS)
		return;
	note("warm-up step %d of %d: %.1f s%s", u.warm_step + 1, WARM_N, (now - u.warm_at) / 1000.0, done ? "" : " (gave up waiting)");
	if (++u.warm_step >= WARM_N) {
		u.warm_on = 0;
		u.focus_x = u.ptr_x;
		u.focus_y = u.ptr_y;
		view_dirty_all();	/* the Mac, ready */
		u.dirty_kb = 1;
		note("warm-up done after %.0f s", (now - u.warm_began) / 1000.0);
		return;
	}
	warm_screen();
	warm_do(&wsteps[u.warm_step]);
	u.warm_at = now;
	u.warm_sent = 0;
	u.warm_changed = 0;
}

void nui_warmup(uint64_t now)
{
	if (!mac_keys || !u.src || u.warm_on)
		return;
	warm_build();
	u.warm_on = 1;
	u.warm_step = 0;
	u.warm_began = now;
	warm_screen();
	warm_do(&wsteps[0]);
	u.warm_at = now;
	u.warm_sent = 0;
	u.warm_changed = 0;
}

int nui_warming(void)
{
	return u.warm_on;
}

void nui_tick(uint64_t now)
{
	pump(now);
	if (u.warm_on)
		warm_tick(now);
	if (mac_keys && u.btn_down[NB_VOLDOWN] && now - u.btn_ms[NB_VOLDOWN] >= STATUS_HOLD_MS) {
		if (!u.status_n)
			nui_status_text("the iPod's load: a moment", now);
		u.status_until = now + STATUS_MS;
	}
	if (u.status_n && now >= u.status_until) {
		u.status_n = 0;
		view_dirty(0, STATUS_Y, NUI_W, STATUS_Y + STATUS_H);	/* the Mac back under it */
	}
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
			pad_move(ex, ey, 256);
	}
	if (u.drag_lock && !u.t_down && !u.qn && now >= u.wiggle_at) {
		/* a pixel aside, then back (away from the screen's edge) */
		int d = u.wiggle_dir ? -u.wiggle_dir : (u.ptr_x < u.sw - 1 ? 1 : -1);

		ptr_to(u.ptr_x + d, u.ptr_y, 0);
		sync_input();
		u.wiggle_dir = u.wiggle_dir ? 0 : d;
		u.wiggle_at = now + WIGGLE_MS;
	}
	if (u.mark_on && !u.t_down && !u.drag_lock && now >= u.mark_until)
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

	if (u.warm_on)
		u.dirty_view = 0;	/* the warm-up's screen stays */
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
