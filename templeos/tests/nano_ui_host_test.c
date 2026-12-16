// SPDX-License-Identifier: GPL-2.0
/*
 * templeos/qemu/nano-ui.c on the build computer: a 640 x 480 guest screen
 * of known pixels, touches and buttons as the iPod gives them, and what it
 * asks of the guest (keys, PS/2 mouse counts, buttons) checked, as is what
 * it draws.
 *   sh templeos/tests/nano_ui_host_test.sh       -> NANO_UI_HOST_OK
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nano-ui.h"

static uint32_t back[NUI_PW * NUI_PH], src[640 * 480];
static char log_[4096];
static int bad, rel_x, rel_y;

static void op_key(void *o, int nk, int down)
{
	char b[48];

	snprintf(b, sizeof(b), "%s%s ", down ? "+" : "-", nui_key_names[nk]);
	strcat(log_, b);
}
/* the guest's pointer as TempleOS keeps it (Kernel/SerialDev/Mouse.HC):
 * QEMU sends a move as PS/2 packets of at most 127 counts each way; for
 * each, TempleOS adds the counts up (prescale), takes half of them, cut
 * towards zero (Trunc), plus an offset, and when that is past an edge moves
 * the offset so it is at the edge */
static long pre_x = 77, pre_y = 33;	/* (TempleOS's own, from its start) */
static long off_x = 320 - 38, off_y = 240 - 16;
static int gpx = 320, gpy = 240;
static long trunc_half(long v) { return v / 2; }	/* C's division cuts towards zero, as Trunc */
static void tos_axis(long *pre, long *off, int *pos, int d, int lim)
{
	long i;

	*pre += d;
	i = trunc_half(*pre) + *off;
	if (i < 0)
		*off -= i;
	else if (i >= lim)
		*off += lim - 1 - i;
	*pos = (int)(trunc_half(*pre) + *off);
}
static void op_rel(void *o, int dx, int dy)
{
	rel_x += dx;
	rel_y += dy;
	strcat(log_, "m ");
	while (dx || dy) {
		int px_ = dx > 127 ? 127 : dx < -127 ? -127 : dx, py_ = dy > 127 ? 127 : dy < -127 ? -127 : dy;

		dx -= px_;
		dy -= py_;
		tos_axis(&pre_x, &off_x, &gpx, px_, 640);
		tos_axis(&pre_y, &off_y, &gpy, py_, 480);
	}
}
static int btn_l;	/* the left button as the guest's mouse has it now */
static void op_btn(void *o, int right, int down)
{
	strcat(log_, right ? (down ? "+R " : "-R ") : (down ? "+L " : "-L "));
	if (!right)
		btn_l = down;
}
static void op_sync(void *o) { }
static const struct nui_ops ops = { op_key, op_rel, op_btn, op_sync, NULL };

static void check(int ok, const char *what)
{
	printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		bad++;
}

/* the iPod's touch: view (x, y) is panel (239 - y, x) */
static void touch(int x, int y, int down, uint64_t t) { nui_touch(239 - y, x, down, t); }
/* QEMU's display asks for a frame every 33 ms: the mouse's queue goes out then */
static void frames(int n, uint64_t *t)
{
	while (n--) {
		*t += 33;
		nui_tick(*t);
	}
}
static void tap(int x, int y, uint64_t *t)
{
	touch(x, y, 1, *t); frames(2, t);
	touch(x, y, 0, *t); frames(8, t);
}
static void key(int row, int col, uint64_t *t) { tap(col * 36 + 18, 110 + row * 26 + 13, t); }

/* TempleOS's window manager as far as the mouse goes (Adam/WinMgr.HC,
 * Adam/Gr/GrScrn.HC): each of its frames begins by choosing VGA plane 1
 * (the count QEMU's VGA keeps) and ends taking in the mouse, the buttons
 * as they are by then; a click is the button down at one of these and up
 * at a later one. Here one of its frames comes every EVERY of ours, and
 * what we send in that tick arrives after it began but before it takes the
 * mouse in (the worst moment) */
static unsigned tos_frames;
static int tos_l, tos_presses, tos_releases, tos_down_x, tos_down_y, tos_held_x, tos_held_y, tick_n;
static void tos_take_in(void)
{
	if (btn_l && !tos_l) {
		tos_presses++;
		tos_down_x = gpx;
		tos_down_y = gpy;
	} else if (!btn_l && tos_l)
		tos_releases++;
	if (btn_l) {
		tos_held_x = gpx;
		tos_held_y = gpy;
	}
	tos_l = btn_l;
}
static void gframes(int n, int every, uint64_t *t)
{
	while (n--) {
		int g = ++tick_n % every == 0;

		if (g)
			tos_frames++;
		nui_guest_frames(tos_frames);
		*t += 33;
		nui_tick(*t);
		if (g)
			tos_take_in();
	}
}
static uint32_t view_px(int x, int y) { return back[x * NUI_PW + (239 - y)]; }

int main(void)
{
	uint64_t t = 1000;
	struct nui_state s;
	int r0, r1;

	/* the guest's screen: white, a 40 x 40 checker of black and white at
	 * (200, 200), a red row at y 300 */
	for (int y = 0; y < 480; y++)
		for (int x = 0; x < 640; x++)
			src[y * 640 + x] = 0xffffff;
	for (int y = 200; y < 240; y++)
		for (int x = 200; x < 240; x++)
			src[y * 640 + x] = ((x + y) & 1) ? 0 : 0xffffff;
	for (int x = 0; x < 640; x++)
		src[300 * 640 + x] = 0xff0000;
	nui_init(back, NUI_PW, &ops, NULL);
	nui_source(src, 640, 480, 640);
	nui_source_update(0, 0, 640, 480, 1);	/* QEMU: the whole screen after a switch */

	printf("drawing\n");
	check(nui_render(&r0, &r1) && r0 == 0 && r1 == 431, "the first frame: every panel row");
	check(view_px(5, 115) != 0xffffffffu && view_px(18, 123) != view_px(5, 111), "the keyboard at the bottom (keys on its background)");
	nui_get_state(&s);
	check(s.zoom == 2 && s.kb_shown && s.view_y > 0, "one to one, the keyboard shown, the view on TempleOS's command line");

	printf("keys\n");
	log_[0] = 0;
	key(2, 3, &t);			/* d */
	check(!strcmp(log_, "+d -d "), log_);
	log_[0] = 0;
	key(3, 0, &t); key(2, 3, &t); key(2, 3, &t);	/* Shift, D, d */
	check(!strcmp(log_, "+shift +d -d -shift +d -d "), log_);
	log_[0] = 0;
	key(3, 0, &t); key(3, 0, &t); key(1, 1, &t); key(3, 0, &t);	/* Shift twice: held, Q, off */
	check(!strcmp(log_, "+shift +q -q -shift "), log_);
	log_[0] = 0;
	key(4, 0, &t); key(1, 4, &t); key(1, 2, &t); key(4, 0, &t);	/* fn: {, [, back to abc */
	check(!strcmp(log_, "+shift +bracket_left -bracket_left -shift +bracket_left -bracket_left "), log_);
	log_[0] = 0;
	key(2, 0, &t); key(1, 3, &t);	/* Ctrl, then e */
	check(!strcmp(log_, "+ctrl +e -e -ctrl "), log_);
	log_[0] = 0;
	key(4, 1, &t); key(4, 9, &t); key(4, 9, &t); key(4, 1, &t);	/* win, down twice, win (columns: space is 4 wide) */
	check(!strcmp(log_, "+meta_l +down -down +down -down -meta_l "), log_);
	log_[0] = 0;
	touch(11 * 36 + 18, 110 + 13, 1, t);	/* backspace held: it repeats */
	for (int i = 0; i < 10; i++) { t += 50; nui_tick(t); }
	touch(11 * 36 + 18, 110 + 13, 0, t); t += 60;
	check(!strncmp(log_, "+backspace +backspace", 21) && strstr(log_, "-backspace"), "Backspace held 500 ms: repeated, then let go");
	/* the key held, larger, above it: d (row 2) over the keyboard, 1 (row
	 * 0) over TempleOS's screen, which comes back when it is let go */
	nui_render(&r0, &r1);
	touch(3 * 36 + 18, 110 + 2 * 26 + 13, 1, t); t += 30;
	nui_render(&r0, &r1);
	check(view_px(3 * 36 + 18 - 20, 110 + 2 * 26 - 42) == 0xff58a6ffu, "a key held: shown larger above it");
	touch(3 * 36 + 18, 110 + 2 * 26 + 13, 0, t); t += 30;
	nui_render(&r0, &r1);
	check(view_px(3 * 36 + 18 - 20, 110 + 2 * 26 - 42) != 0xff58a6ffu, "and gone when let go");
	{
		uint32_t before = view_px(1 * 36 + 18 - 20, 110 - 42);

		touch(1 * 36 + 18, 110 + 13, 1, t); t += 30;
		nui_render(&r0, &r1);
		check(view_px(1 * 36 + 18 - 20, 110 - 42) == 0xff58a6ffu, "the top row's: over TempleOS's screen");
		touch(1 * 36 + 18, 110 + 13, 0, t); t += 30;
		nui_render(&r0, &r1);
		check(view_px(1 * 36 + 18 - 20, 110 - 42) == before, "which is drawn again when it is let go");
	}

	printf("the mouse (tap: a click where the finger is)\n");
	key(4, 0, &t); key(3, 3, &t); key(4, 0, &t);	/* fn, mode (pad to tap), abc */
	nui_get_state(&s);
	check(s.touch == NUI_TAP, "the mode key: pad, then tap");
	log_[0] = 0;
	rel_x = rel_y = 0;
	tap(100, 50, &t);
	{
		int gx = 100 + s.view_x, gy = 50 + s.view_y;
		/* pushed into the bottom left corner (-2 x (640 + 64), 2 x (480 + 64)),
		 * then 2 counts a pixel from (0, 479) */
		check(rel_x == -2 * 704 + 2 * gx && rel_y == 2 * 544 + 2 * (gy - 479),
		      "a tap: the pointer pushed into the bottom left corner (not the top: TempleOS's menu), then 2 counts a pixel");
		nui_get_state(&s);
		check(s.ptr_x == gx && s.ptr_y == gy, "where the pointer is now known");
		check(abs(gpx - gx) <= 1 && abs(gpy - gy) <= 1,
		      "TempleOS's pointer (the edges holding it back on the push) under the finger, to a pixel");
	}
	check(strstr(log_, "+L -L") != NULL, "a tap clicks");
	log_[0] = 0;
	touch(150, 60, 1, t);
	for (int i = 0; i < 12; i++) { t += 50; nui_tick(t); }
	touch(150, 60, 0, t); frames(6, &t);
	check(!strcmp(log_, "m +R -R "), log_);	/* the pointer known: moved, not pushed */
	log_[0] = 0;
	touch(150, 60, 1, t); frames(1, &t);
	touch(170, 70, 1, t); frames(1, &t);
	touch(190, 80, 1, t); frames(1, &t);
	touch(190, 80, 0, t); frames(12, &t);
	check(!strncmp(log_, "+L m", 4) && strstr(log_, "m -L") && !strstr(log_, "R"), "a drag: the left button held while it moves");

	printf("a long move: pieces of at most 4 packets a frame, the click after\n");
	log_[0] = 0;
	rel_x = rel_y = 0;
	{
		struct nui_state a, b;
		int frames_n = 0;

		nui_get_state(&a);
		touch(5, 5, 1, t);
		touch(5, 5, 0, t);
		nui_get_state(&b);
		while (!strstr(log_, "-L") && frames_n < 20) {
			frames(1, &t);
			frames_n++;
		}
		check(rel_x == 2 * (b.ptr_x - a.ptr_x) && rel_y == 2 * (b.ptr_y - a.ptr_y), "all of the move went out");
		check(strstr(log_, "m +L") != NULL && !strstr(log_, "+L m"), "the click only after the whole move");
		check(abs(gpx - b.ptr_x) <= 1 && abs(gpy - b.ptr_y) <= 1, "TempleOS's pointer where the finger was, to a pixel");
		printf("    (%s, %d frames)\n", log_, frames_n);
	}

	printf("buttons\n");
	nui_button(NB_HOME, 1, t); t += 100; nui_button(NB_HOME, 0, t); t += 50;
	nui_get_state(&s);
	check(!s.kb_shown, "Home: the keyboard hidden");
	nui_button(NB_POWER, 1, t); t += 100; nui_button(NB_POWER, 0, t); t += 50;
	nui_get_state(&s);
	check(s.kb_shown, "Power: back");
	nui_button(NB_VOLDOWN, 1, t); nui_button(NB_VOLDOWN, 0, t); t += 50;
	nui_get_state(&s);
	check(s.zoom == 1, "Volume -: full width");
	nui_button(NB_VOLDOWN, 1, t); nui_button(NB_VOLDOWN, 0, t); t += 50;
	nui_button(NB_HOME, 1, t); nui_button(NB_HOME, 0, t); t += 50;
	nui_get_state(&s);
	check(s.zoom == 0 && s.view_x == -56 && s.view_y == 0, "Volume - again, keyboard hidden: the whole screen, 56 px each side");
	nui_render(&r0, &r1);
	/* the checker at (200, 200): at half size each view pixel is the
	 * average of 2 x 2 black and white: grey */
	{
		uint32_t c = view_px(56 + 105, 105), w = view_px(56 + 50, 50), red = view_px(56 + 50, 150);

		check((c & 0xff) > 100 && (c & 0xff) < 150, "the checker at half size: grey (each pixel the average of the four it covers)");
		check(w == 0xffffffffu, "white stays white");
		check(((red >> 16) & 255) > 120 && ((red >> 8) & 255) > 120 && ((red >> 8) & 255) < 140,
		      "the one red row: half red (rows 300 and 301 make 150)");
	}
	nui_button(NB_VOLUP, 1, t); nui_button(NB_VOLUP, 0, t); t += 50;
	nui_button(NB_VOLUP, 1, t); nui_button(NB_VOLUP, 0, t); t += 50;
	nui_button(NB_HOME, 1, t); nui_button(NB_HOME, 0, t); t += 50;
	/* typing at TempleOS's prompt, (76, 172), the view at the left edge
	 * (two keys: each change only a few characters right of the last) */
	for (int k = 0; k < 2; k++) {
		key(2, 3, &t);
		for (int y = 168; y < 176; y++)
			for (int x = 56 + 16 * k; x < 64 + 16 * k; x++)
				src[y * 640 + x] ^= 0x00ff00;
		nui_source_update(0, 168, 640, 8, t);
		nui_tick(t + 200);
		t += 200;
	}
	nui_get_state(&s);
	check(s.focus_x == 76 && s.view_x == 0, "typing at (76, 172), the view at the left edge");
	nui_button(NB_VOLUP, 1, t); nui_button(NB_VOLUP, 0, t); t += 50;
	nui_get_state(&s);
	nui_render(&r0, &r1);
	{
		int same = 1;

		for (int vy = 24; vy < 100; vy += 7)	/* (below the mode's and the zoom's labels) */
			for (int vx = 0; vx < NUI_W; vx += 5) {
				int gx = (vx + s.view_x) / 2, gy = (vy + s.view_y) / 2;

				if (gx >= 0 && gx < 640 && gy >= 0 && gy < 480 && view_px(vx, vy) != (0xff000000u | src[gy * 640 + gx]))
					same = 0;
			}
		check(s.zoom == 3 && same, "Volume + from one to one: double, each guest pixel 2 x 2");
		check(s.view_x == 0, "and the screen's left edge still in view (what was typed into, at 152, is too)");
	}
	nui_button(NB_VOLDOWN, 1, t); nui_button(NB_VOLDOWN, 0, t); t += 50;
	nui_get_state(&s);
	check(s.zoom == 2, "Volume -: one to one again");

	printf("following what is typed\n");
	nui_get_state(&s);
	key(2, 3, &t);			/* a key, then the guest draws at (8, 440): far below, at the left
					 * (a command's output, its next prompt) */
	for (int y = 440; y < 448; y++)
		for (int x = 8; x < 16; x++)
			src[y * 640 + x] = 0x0000ff;
	nui_source_update(0, 440, 640, 8, t);
	nui_tick(t + 50);
	{
		struct nui_state s2;

		nui_get_state(&s2);
		check(s2.view_x == s.view_x && s2.view_y == s.view_y, "not at once: other changes may come nearer");
	}
	nui_tick(t + 200);
	{
		struct nui_state s2;

		nui_get_state(&s2);
		check(s2.focus_x == 12 && s2.focus_y == 444, "what changed after the key is where typing goes on");
		check(12 - s2.view_x >= 0 && 12 - s2.view_x < NUI_W && 444 - s2.view_y > 0 && 444 - s2.view_y < 110,
		      "the view moved to show it (one to one, above the keyboard)");
	}
	t += 7000;
	for (int y = 100; y < 108; y++)
		src[y * 640 + 10] = 0x00ff00;
	nui_get_state(&s);
	nui_source_update(0, 100, 640, 8, t);
	nui_tick(t + 300);
	t += 300;
	{
		struct nui_state s2;

		nui_get_state(&s2);
		check(s2.view_x == s.view_x && s2.view_y == s.view_y && s2.focus_y == s.focus_y,
		      "a change long after a key does not move the view");
	}
	printf("the AutoComplete window first, then the cursor\n");
	/* typing at (80, 172): TempleOS redraws its AutoComplete window (x 400)
	 * in one frame and the text line in the next: the text line wins */
	nui_get_state(&s);
	{
		int fx = s.focus_x, fy = s.focus_y;

		t += 3000;
		key(2, 3, &t);
		for (int y = fy - 4; y < fy + 4; y++)
			for (int x = 400; x < 480; x++)
				src[y * 640 + x] ^= 0x00ffff;
		nui_source_update(0, fy - 4, 640, 8, t);
		for (int y = fy - 4; y < fy + 4; y++)
			for (int x = fx + 4; x < fx + 12; x++)
				src[y * 640 + x] ^= 0xff00ff;
		nui_source_update(0, fy - 4, 640, 8, t + 30);
		nui_tick(t + 300);
		nui_get_state(&s);
		check(s.focus_x == fx + 8 && s.focus_y == fy, "the cell next to where typing was, not the AutoComplete window");
	}
	printf("a command's output, then its next prompt (the cursor blinking)\n");
	{
		int fx, fy;

		/* typing at (12, 204): a key, the guest draws there */
		t += 7000;
		key(2, 3, &t);
		for (int y = 200; y < 208; y++)
			for (int x = 8; x < 16; x++)
				src[y * 640 + x] ^= 0x00ff00;
		nui_source_update(0, 200, 640, 8, t);
		nui_tick(t + 200);
		t += 200;
		nui_get_state(&s);
		fx = s.focus_x;
		fy = s.focus_y;
		check(fx == 12 && fy == 204, "typing at (12, 204)");
		key(3, 11, &t);		/* Enter */
		/* 1 s later, five lines of output under it (many cells at once) */
		for (int y = fy + 4; y < fy + 44; y++)
			for (int x = 0; x < 200; x++)
				src[y * 640 + x] ^= 0x0000ff;
		nui_source_update(0, fy + 4, 640, 40, t + 1000);
		/* then the next prompt's cursor blinking below it: one cell at a time */
		for (int k = 0; k < 3; k++) {
			for (int y = fy + 52; y < fy + 60; y++)
				for (int x = 72; x < 80; x++)
					src[y * 640 + x] ^= 0xffffff;
			nui_source_update(0, fy + 52, 640, 8, t + 1300 + 300 * k);
			nui_tick(t + 1300 + 300 * k + 150);
		}
		t += 2500;
		nui_get_state(&s);
		check(s.focus_x == 76 && s.focus_y == fy + 56, "the view follows to the next prompt's cursor");
		check(76 - s.view_x >= 0 && 76 - s.view_x < NUI_W && fy + 56 - s.view_y > 0 && fy + 56 - s.view_y < 110,
		      "and shows it above the keyboard");
		/* a touch on TempleOS's screen: no more following */
		key(2, 3, &t);
		tap(200, 40, &t);
		nui_get_state(&s);
		fx = s.focus_x;
		fy = s.focus_y;
		for (int y = 296; y < 304; y++)	/* one cell (37 of the 8-pixel rows) */
			for (int x = 8; x < 16; x++)
				src[y * 640 + x] ^= 0xffffff;
		nui_source_update(0, 296, 640, 8, t + 100);
		nui_tick(t + 400);
		t += 400;
		nui_get_state(&s);
		check(s.focus_x == fx && s.focus_y == fy, "after a touch on TempleOS's screen the view is left where it is");
	}
	printf("clicks at TempleOS's pace (one of its frames every 6 of ours: 5 a second)\n");
	{
		uint64_t t0;

		gframes(8, 6, &t);	/* its frame count known */
		tos_presses = tos_releases = 0;
		touch(60, 40, 1, t); gframes(2, 6, &t);
		touch(60, 40, 0, t); gframes(40, 6, &t);
		check(tos_presses == 1 && tos_releases == 1, "a tap: TempleOS sees the button down, then up");
		tos_presses = tos_releases = 0;
		touch(60, 40, 1, t); gframes(1, 6, &t);
		touch(60, 40, 0, t); gframes(1, 6, &t);
		touch(60, 40, 1, t); gframes(1, 6, &t);
		touch(60, 40, 0, t); gframes(60, 6, &t);
		check(tos_presses == 2 && tos_releases == 2, "two quick taps: two clicks, not one long one");
		tos_presses = tos_releases = 0;
		nui_get_state(&s);
		touch(40, 30, 1, t); gframes(1, 6, &t);
		touch(70, 50, 1, t); gframes(1, 6, &t);
		touch(100, 70, 1, t); gframes(1, 6, &t);
		touch(100, 70, 0, t); gframes(60, 6, &t);
		check(tos_presses == 1 && tos_releases == 1 && tos_down_x == 40 + s.view_x && tos_down_y == 30 + s.view_y,
		      "a drag: TempleOS sees the button go down where the finger went down");
		check(tos_held_x == 100 + s.view_x && tos_held_y == 70 + s.view_y,
		      "and still down where the finger came up (it dragged all the way)");
		/* the guest's frames stop (its debugger, say): a click still ends */
		log_[0] = 0;
		touch(60, 40, 1, t); frames(1, &t);
		touch(60, 40, 0, t);
		t0 = t;
		while (!strstr(log_, "-L") && t - t0 < 3000)
			frames(1, &t);
		check(strstr(log_, "-L") && t - t0 >= 1000 && t - t0 < 1200, "no frames from the guest: the button goes up after 1 s");
	}
	printf("pad (the first mode): the pointer moved like a trackpad's\n");
	{
		struct nui_state a, b;
		int cx, cy;

		key(4, 0, &t); key(3, 3, &t); key(3, 3, &t); key(4, 0, &t);	/* fn, mode twice (tap, pan, pad), abc */
		gframes(20, 6, &t);
		nui_get_state(&a);
		check(a.touch == NUI_PAD, "the mode key: tap, pan, then pad again");
		log_[0] = 0;
		touch(200, 60, 1, t); gframes(1, 6, &t);
		for (int i = 1; i <= 10; i++) {
			touch(200 + 3 * i, 60 + i, 1, t); gframes(1, 6, &t);
		}
		nui_get_state(&b);
		nui_render(&r0, &r1);
		cx = b.ptr_x - b.view_x;
		cy = b.ptr_y - b.view_y;
		check(view_px(cx + 6, cy) == 0xff0d1117u, "the pointer's ring drawn at once where it is");
		touch(230, 70, 0, t); gframes(40, 6, &t);
		check(b.ptr_x == a.ptr_x + 30 && b.ptr_y == a.ptr_y + 10 && gpx == b.ptr_x && gpy == b.ptr_y,
		      "a finger moved 30, 10: the pointer too (one to one), TempleOS's with it");
		check(!strchr(log_, 'L') && !strchr(log_, 'R'), "and no button");
		nui_render(&r0, &r1);
		check(view_px(cx + 6, cy) == (0xff000000u | src[(cy + b.view_y) * 640 + cx + 6 + b.view_x]),
		      "the ring gone a second after the finger");
		log_[0] = 0;
		tos_presses = tos_releases = 0;
		touch(300, 30, 1, t); gframes(2, 6, &t);
		touch(300, 30, 0, t); gframes(40, 6, &t);
		nui_get_state(&a);
		check(!strchr(log_, 'm') && tos_presses == 1 && tos_releases == 1 && tos_down_x == b.ptr_x && tos_down_y == b.ptr_y &&
		      a.ptr_x == b.ptr_x, "a tap anywhere: a click where the pointer is, which stays");
		log_[0] = 0;
		touch(300, 30, 1, t); gframes(20, 6, &t);	/* 660 ms still */
		touch(300, 30, 0, t); gframes(40, 6, &t);
		check(!strcmp(log_, "+R -R "), "held still, then let go: the right button");
		tos_presses = tos_releases = 0;
		touch(300, 30, 1, t); gframes(20, 6, &t);	/* held still */
		for (int i = 1; i <= 5; i++) {
			touch(300 + 4 * i, 30, 1, t); gframes(1, 6, &t);
		}
		touch(320, 30, 0, t); gframes(60, 6, &t);
		check(tos_presses == 1 && tos_releases == 1 && tos_down_x == b.ptr_x && tos_held_x == b.ptr_x + 20,
		      "held still, then moved: a drag from where the pointer was to 20 further");
		/* far to the right: the view goes with the pointer */
		for (int k = 0; k < 4; k++) {
			touch(20, 50, 1, t); gframes(1, 6, &t);
			for (int i = 1; i <= 20; i++) {
				touch(20 + 18 * i, 50, 1, t); gframes(1, 6, &t);
			}
			touch(380, 50, 0, t); gframes(2, 6, &t);
		}
		gframes(60, 6, &t);
		nui_get_state(&a);
		check(a.ptr_x == 639 && a.view_x > 0 && a.ptr_x - a.view_x >= 0 && a.ptr_x - a.view_x < NUI_W && gpx == 639,
		      "slid far right: the pointer at TempleOS's right edge, the view moved to show it");
	}
	printf(bad ? "NANO_UI_HOST_FAIL\n" : "NANO_UI_HOST_OK\n");
	return bad != 0;
}
