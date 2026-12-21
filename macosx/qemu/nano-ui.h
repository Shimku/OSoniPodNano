/* SPDX-License-Identifier: GPL-2.0 */
/*
 * The iPod nano's screen, touch screen, buttons and an on-screen PC
 * keyboard for a PC guest (TempleOS) in QEMU: everything but QEMU itself
 * (nano-display.c joins the two). Kept apart so it can be tested on the
 * build computer (tests/nano_ui_host_test.c).
 *
 * The iPod is held on its side with Home on the right, as the Linux tile's
 * own keyboard (initramfs/term.c): a 432 x 240 view, view (x, y) being
 * panel (239 - y, x) on the 240 x 432 panel.
 */
#ifndef NANO_UI_H
#define NANO_UI_H

#include <stdint.h>

#define NUI_W 432		/* the sideways view */
#define NUI_H 240
#define NUI_PW 240		/* the panel */
#define NUI_PH 432

/* the keys the keyboard sends, as QEMU's key names (QKeyCode) */
enum {
	NK_ESC, NK_1, NK_2, NK_3, NK_4, NK_5, NK_6, NK_7, NK_8, NK_9, NK_0, NK_MINUS, NK_EQUAL, NK_BACKSPACE,
	NK_TAB, NK_Q, NK_W, NK_E, NK_R, NK_T, NK_Y, NK_U, NK_I, NK_O, NK_P, NK_BRACKET_LEFT, NK_BRACKET_RIGHT,
	NK_RET, NK_CTRL, NK_A, NK_S, NK_D, NK_F, NK_G, NK_H, NK_J, NK_K, NK_L, NK_SEMICOLON, NK_APOSTROPHE,
	NK_GRAVE, NK_SHIFT, NK_BACKSLASH, NK_Z, NK_X, NK_C, NK_V, NK_B, NK_N, NK_M, NK_COMMA, NK_DOT, NK_SLASH,
	NK_ALT, NK_SPC, NK_F1, NK_F2, NK_F3, NK_F4, NK_F5, NK_F6, NK_F7, NK_F8, NK_F9, NK_F10, NK_F11, NK_F12,
	NK_HOME, NK_UP, NK_PGUP, NK_LEFT, NK_RIGHT, NK_END, NK_DOWN, NK_PGDN, NK_INSERT, NK_DELETE, NK_META,
	NK_COUNT
};
extern const char *const nui_key_names[NK_COUNT];

/* the iPod's buttons */
enum { NB_HOME, NB_POWER, NB_VOLUP, NB_VOLDOWN, NB_PLAY };

/* what the user interface asks of the guest */
struct nui_ops {
	void (*key)(void *o, int nk, int down);
	void (*rel)(void *o, int dx, int dy);	/* the PS/2 mouse, in its own counts */
	void (*btn)(void *o, int right, int down);
	void (*sync)(void *o);
	void (*log)(void *o, const char *what);	/* a line for the kernel log, or NULL */
};

/* back: the panel's back buffer, 240 x 432, stride in pixels (0xAARRGGBB) */
void nui_init(uint32_t *back, int stride, const struct nui_ops *ops, void *o);
/* the guest's screen (0x..RRGGBB, stride in pixels); NULL: none yet */
void nui_source(const uint32_t *px, int w, int h, int stride);
/* a part of it changed (now: ms) */
void nui_source_update(int x, int y, int w, int h, uint64_t now);
/* a touch: panel pixels (ABS_X 0..239, ABS_Y 0..431), finger down or not */
void nui_touch(int px, int py, int down, uint64_t now);
/* the touch screen's own time of the report about to come (ms, any
 * clock): a Mac's trackpad goes by the finger's speed, and QEMU may read
 * several reports at once */
void nui_touch_time(uint64_t ms);
void nui_button(int b, int down, uint64_t now);
/* the guest's own frame count, if it has one (TempleOS: how often it chose
 * VGA plane 1 for writing, once a frame): the mouse's buttons then wait for
 * its frames (nano-ui.c's top) */
void nui_guest_frames(unsigned count);
/* timers: key repeat, long press, the zoom label, the mouse's queue (call
 * every frame) */
void nui_tick(uint64_t now);
/* what changed, drawn into the back buffer: returns 1 and the panel rows
 * to copy (row0 to row1, inclusive), or 0 when nothing changed */
int nui_render(int *row0, int *row1);

/* a Mac guest (after nui_init): the keyboard's modifiers read cmd (ctrl's
 * key), opt (alt) and ctrl (win), all three held for the next key or
 * locked; touch as a trackpad (a press held still, then let go: Control
 * and a click, the Mac's contextual menu); it opens on the whole screen,
 * the keyboard hidden */
void nui_mac(void);
/* a Mac: Volume - held 1 s shows the iPod's load for 12 s; while
 * nui_status_wanted() the display gives the text each second */
int nui_status_wanted(uint64_t now);
/* nothing moving or waiting on our side (nano-display: a slower refresh) */
int nui_still(void);
/* a Mac: the common things done once behind a screen of its own, so the
 * Mac's code they run is translated before the user's first taps */
void nui_warmup(uint64_t now);
int nui_warming(void);
/* the CPU's idle time so far and the kernel's time, ms (nanokern's
 * /proc/nanokern/idle), read at now: the warm-up's steps wait for the Mac
 * to be done by it */
void nui_idle_sample(uint64_t idle_ms, uint64_t kern_ms, uint64_t now);
/* QEMU's count of translated blocks so far: a warm-up step is done when it
 * stops growing */
void nui_code_sample(unsigned blocks, uint64_t now);
void nui_status_text(const char *text, uint64_t now);

/* the view while the guest is not running yet: two lines on the dark
 * background (the keyboard stays) */
void nui_splash(const char *line1, const char *line2);

/* for tests and the log */
/* what touching the guest's screen does: the pointer moved like a
 * trackpad's (the default), a click where the finger is, the view moved */
enum { NUI_PAD, NUI_TAP, NUI_PAN };

struct nui_state {
	int zoom;		/* 0 whole screen, 1 full width, 2 one to one, 3 double */
	int kb_shown, layer, touch;	/* touch: NUI_PAD, NUI_TAP or NUI_PAN */
	int view_x, view_y;	/* the view's top left in scaled guest pixels */
	int ptr_x, ptr_y;	/* where the guest's pointer is (guest pixels) */
	int focus_x, focus_y;	/* what was last typed into (guest pixels) */
	int shift, ctrl, alt, win;	/* 0 off, 1 once, 2 locked */
};
void nui_get_state(struct nui_state *s);

#endif
