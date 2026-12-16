/* SPDX-License-Identifier: GPL-2.0 */
/*
 * QEMU's display for the iPod nano 7G (-display nano): the guest's screen on
 * the iPod's 240 x 432 /dev/fb0, its touch screen as the guest's PS/2 mouse,
 * its buttons and an on-screen PC keyboard as the guest's PS/2 keyboard.
 * What is shown and how the controls behave is nano-ui.c; this is the part
 * that talks to QEMU (a display change listener, the input layer) and to
 * Linux (the framebuffer, the input devices "touch" and "buttons").
 *
 * The screen is drawn into a back buffer and the rows that changed are
 * copied to the framebuffer after each frame. Linux's text console is put
 * in graphics mode so it does not draw over it.
 */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qapi/qapi-types-ui.h"
#include "ui/console.h"
#include "ui/input.h"
#include "hw/display/vga.h"
#include "sysemu/runstate.h"
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include "nano-ui.h"

static DisplayChangeListener nano_dcl;
static uint32_t *fb_screen, *fb_back;
static int fb_stride, fb_line;
static int ts_fd = -1, bt_fd = -1;
static int ts_x, ts_y, ts_down;
static QKeyCode qcodes[NK_COUNT];

static uint64_t now_ms(void)
{
    return qemu_clock_get_ms(QEMU_CLOCK_REALTIME);
}

/* ---- nano-ui's requests to the guest ---- */
static void op_key(void *o, int nk, int down)
{
    qemu_input_event_send_key_qcode(NULL, qcodes[nk], down);
}

static void op_rel(void *o, int dx, int dy)
{
    qemu_input_queue_rel(NULL, INPUT_AXIS_X, dx);
    qemu_input_queue_rel(NULL, INPUT_AXIS_Y, dy);
}

static void op_btn(void *o, int right, int down)
{
    qemu_input_queue_btn(NULL, right ? INPUT_BUTTON_RIGHT : INPUT_BUTTON_LEFT, down);
}

static void op_sync(void *o)
{
    qemu_input_event_sync();
}

static void op_log(void *o, const char *what)
{
    int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);

    if (fd >= 0) {
        dprintf(fd, "nano display: %s\n", what);
        close(fd);
    }
}

static const struct nui_ops ops = { op_key, op_rel, op_btn, op_sync, op_log };

/* ---- the display ---- */
static void nano_update(DisplayChangeListener *dcl, int x, int y, int w, int h)
{
    nui_source_update(x, y, w, h, now_ms());
}

static int running;

static void nano_switch(DisplayChangeListener *dcl, DisplaySurface *s)
{
    if (!running) {
        return;     /* shown from the first frame it runs */
    }
    if (s && surface_bits_per_pixel(s) == 32) {
        nui_source((const uint32_t *)surface_data(s), surface_width(s), surface_height(s),
                   surface_stride(s) / 4);
    } else {
        nui_source(NULL, 0, 0, 0);
    }
}

static bool nano_check_format(DisplayChangeListener *dcl, pixman_format_code_t format)
{
    return format == PIXMAN_x8r8g8b8 || format == PIXMAN_a8r8g8b8;
}

/* the kernel's status lines ("Starting TempleOS") off once it runs */
static void status_clear(void)
{
    int fd = open("/sys/module/nano7_lcd/parameters/status", O_WRONLY | O_CLOEXEC);

    if (fd >= 0) {
        if (write(fd, "\n", 1) < 0) {
            /* nothing to do */
        }
        close(fd);
    }
}

static void nano_refresh(DisplayChangeListener *dcl)
{
    int r0, r1;

    if (!running) {
        /* the saved state is still loading: QEMU's own picture of a
         * display not yet set up is not shown */
        if (!runstate_is_running()) {
            static int said;

            if (!said++) {
                nui_splash("TempleOS", "starting (the saved machine loads)");
            }
            goto draw;
        }
        running = 1;
        status_clear();
        op_log(NULL, "TempleOS runs");
        nano_switch(dcl, qemu_console_surface(dcl->con));
    }
    graphic_hw_update(dcl->con);
draw:
    /* TempleOS's frames, as QEMU's VGA counts them: the mouse's buttons
     * wait for them (nano-ui.c). How many a second, in the kernel log 10 s
     * after it runs and then each minute (how fast it is on this iPod) */
    {
        static uint64_t fps_ms;
        static unsigned fps_n, reports;
        unsigned n = qatomic_read(&vga_plane1_selects);
        uint64_t now = now_ms();

        nui_guest_frames(n);
        if (running && !fps_ms) {
            fps_ms = now;
            fps_n = n;
        } else if (running && now - fps_ms >= (reports ? 60000u : 10000u)) {
            char b[64];

            snprintf(b, sizeof(b), "TempleOS draws %.1f frames a second",
                     (n - fps_n) * 1000.0 / (now - fps_ms));
            op_log(NULL, b);
            reports++;
            fps_ms = now;
            fps_n = n;
        }
    }
    nui_tick(now_ms());
    if (nui_render(&r0, &r1)) {
        for (int r = r0; r <= r1; r++) {
            memcpy((char *)fb_screen + (size_t)r * fb_line, fb_back + (size_t)r * fb_stride,
                   NUI_PW * 4);
        }
    }
}

static const DisplayChangeListenerOps nano_ops = {
    .dpy_name = "nano",
    .dpy_refresh = nano_refresh,
    .dpy_gfx_update = nano_update,
    .dpy_gfx_switch = nano_switch,
    .dpy_gfx_check_format = nano_check_format,
};

/* ---- the iPod's input devices ---- */
static int open_by_name(const char *want)
{
    char path[32], name[64];

    for (int i = 0; i < 8; i++) {
        int fd;

        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        name[0] = 0;
        ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        if (strstr(name, want)) {
            return fd;
        }
        close(fd);
    }
    return -1;
}

static void ts_read(void *opaque)
{
    struct input_event e;

    while (read(ts_fd, &e, sizeof(e)) == sizeof(e)) {
        if (e.type == EV_ABS && e.code == ABS_X) {
            ts_x = e.value;
        } else if (e.type == EV_ABS && e.code == ABS_Y) {
            ts_y = e.value;
        } else if (e.type == EV_KEY && e.code == BTN_TOUCH) {
            ts_down = e.value;
        } else if (e.type == EV_SYN && e.code == SYN_REPORT) {
            nui_touch(ts_x, ts_y, ts_down, now_ms());
        }
    }
}

static void bt_read(void *opaque)
{
    struct input_event e;

    while (read(bt_fd, &e, sizeof(e)) == sizeof(e)) {
        int b = -1;

        if (e.type != EV_KEY || e.value == 2) {
            continue;   /* autorepeat */
        }
        switch (e.code) {
        case KEY_HOME: b = NB_HOME; break;
        case KEY_POWER: b = NB_POWER; break;
        case KEY_VOLUMEUP: b = NB_VOLUP; break;
        case KEY_VOLUMEDOWN: b = NB_VOLDOWN; break;
        case KEY_PLAYPAUSE: b = NB_PLAY; break;
        }
        if (b >= 0) {
            nui_button(b, e.value, now_ms());
        }
    }
}

static void nano_display_init(DisplayState *ds, DisplayOptions *opts)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fd, tty;

    for (int i = 0; i < NK_COUNT; i++) {
        qcodes[i] = qapi_enum_parse(&QKeyCode_lookup, nui_key_names[i], Q_KEY_CODE_UNMAPPED, &error_fatal);
    }
    fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f) ||
        v.xres != NUI_PW || v.yres < NUI_PH || v.bits_per_pixel != 32) {
        error_report("nano display: no 240 x 432 32-bit /dev/fb0");
        exit(1);
    }
    fb_line = f.line_length;
    fb_screen = mmap(NULL, (size_t)f.line_length * NUI_PH, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb_screen == MAP_FAILED) {
        error_report("nano display: cannot map /dev/fb0");
        exit(1);
    }
    fb_stride = NUI_PW;
    fb_back = g_new0(uint32_t, (size_t)NUI_PW * NUI_PH);
    tty = open("/dev/tty1", O_RDWR | O_CLOEXEC);
    if (tty >= 0) {
        ioctl(tty, KDSETMODE, KD_GRAPHICS);    /* the text console stops drawing */
    }
    nui_init(fb_back, fb_stride, &ops, NULL);

    ts_fd = open_by_name("touch");
    bt_fd = open_by_name("buttons");
    if (ts_fd >= 0) {
        qemu_set_fd_handler(ts_fd, ts_read, NULL, NULL);
    } else {
        warn_report("nano display: no touch screen");
    }
    if (bt_fd >= 0) {
        qemu_set_fd_handler(bt_fd, bt_read, NULL, NULL);
    }

    nano_dcl.con = qemu_console_lookup_default();
    nano_dcl.ops = &nano_ops;
    register_displaychangelistener(&nano_dcl);
    update_displaychangelistener(&nano_dcl, 33);
}

static QemuDisplay qemu_display_nano = {
    .type = DISPLAY_TYPE_NANO,
    .init = nano_display_init,
};

static void register_nano(void)
{
    qemu_display_register(&qemu_display_nano);
}

type_init(register_nano);
