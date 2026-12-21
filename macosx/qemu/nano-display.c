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
/* a Mac's slower refresh when all is still (nano_busy, below) */
static int mac_refresh, slow_refresh, refresh_ms = 33;
static uint64_t busy_ms;
static void nano_busy(void);
static void nano_busy_at(int ms);
/* QEMU-ppc's (the Mac's): how long it took to read its last mouse packet
 * (cuda.c) and how often the translation cache filled (tb-maint.c); not
 * there in other QEMUs */
extern int nano_cuda_gap_ms __attribute__((weak));
extern unsigned nano_tb_flushes __attribute__((weak));
extern unsigned nano_tb_gen __attribute__((weak));
extern void nano_tbc_export(void) __attribute__((weak));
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
    /* a Mac's warm-up (NANO_WARMUP, nano-ui.c), 3 s after it runs */
    {
        static uint64_t ran_ms;
        static int warm;
        uint64_t now = now_ms();

        /* the kernel's idle time, twice a second while it warms up, and
         * QEMU's count of translated blocks */
        if (warm && nui_warming()) {
            static uint64_t idle_read;

            if (&nano_tb_gen) {
                nui_code_sample(nano_tb_gen, now);
            }

            if (now - idle_read >= 500) {
                char t[48];
                int fd = open("/proc/nanokern/idle", O_RDONLY | O_CLOEXEC);
                unsigned long a, b;

                idle_read = now;
                if (fd >= 0) {
                    ssize_t n = read(fd, t, sizeof(t) - 1);

                    close(fd);
                    if (n > 0) {
                        t[n] = 0;
                        if (sscanf(t, "%lu %lu", &a, &b) == 2) {
                            nui_idle_sample(a, b, now);
                        }
                    }
                }
            }
        }
        /* the warm-up over: its translations written out (NANO_TBEXPORT, the emulator) */
        if (warm == 1 && !nui_warming()) {
            warm = 2;
            if (getenv("NANO_TBEXPORT") && &nano_tbc_export) {
                op_log(NULL, "writing the translations out");
                nano_tbc_export();
            }
        }
        /* the warm-up over, the Mac's picture up: the whole QEMU saved by
         * nanokern for the iPod to resume (NANO_CKPT: the emulator making
         * a kit, nanokern/ckpt.c). The write returns when it is saved,
         * and again on the iPod, which goes on from here */
        {
            static uint64_t ckpt_at;

            if (warm == 2 && !ckpt_at && getenv("NANO_CKPT")) {
                ckpt_at = now + 3000;
            }
            if (ckpt_at > 1 && now >= ckpt_at) {
                int fd = open("/proc/nanokern/checkpoint", O_WRONLY | O_CLOEXEC);
                ssize_t n = fd >= 0 ? write(fd, "1\n", 2) : -1;

                if (fd >= 0) {
                    close(fd);
                }
                op_log(NULL, n == 2 ? "saved for the iPod (or resumed from that)" : "not saved");
                ckpt_at = 1;
            }
        }
        if (running && mac_refresh && !warm && getenv("NANO_WARMUP")) {
            if (!ran_ms) {
                ran_ms = now;
            } else if (now - ran_ms >= 3000) {
                warm = 1;
                op_log(NULL, "warm-up");
                nui_warmup(now);
            }
        }
    }
    /* a Mac's load figures (Volume - held, nano-ui.c): the kernel's for
     * the last 10 s, then the Mac's own pace, each second while shown */
    {
        static uint64_t st_ms;
        uint64_t now = now_ms();

        if (nui_status_wanted(now) && now - st_ms >= 1000) {
            char k[320] = "", p[160] = "", b[560];
            int fd = open("/proc/nanokern/stats", O_RDONLY | O_CLOEXEC);
            ssize_t n = fd >= 0 ? read(fd, k, sizeof(k) - 1) : -1;
            const char *dil = getenv("NANO_TB_DILATE");

            if (fd >= 0) {
                close(fd);
            }
            if (n > 0) {
                k[n] = 0;
            } else {
                snprintf(k, sizeof(k), "no figures from the kernel");
            }
            /* where the CPU's time went in the last 10 s ("nanokern prof"
             * in run.txt): read on a photo, named on the computer */
            fd = open("/proc/nanokern/prof", O_RDONLY | O_CLOEXEC);
            n = fd >= 0 ? read(fd, p, sizeof(p) - 1) : -1;
            if (fd >= 0) {
                close(fd);
            }
            p[n > 0 ? n : 0] = 0;
            snprintf(b, sizeof(b), "%s. Mac: time x%s, mouse %d ms, code cache %u.%s%s", k,
                     dil && *dil ? dil : "1", &nano_cuda_gap_ms ? nano_cuda_gap_ms : -1,
                     &nano_tb_flushes ? nano_tb_flushes : 0, p[0] ? " " : "", p);
            nui_status_text(b, now);
            st_ms = now;
        }
    }
    nui_tick(now_ms());
    if (nui_render(&r0, &r1)) {
        for (int r = r0; r <= r1; r++) {
            memcpy((char *)fb_screen + (size_t)r * fb_line, fb_back + (size_t)r * fb_stride,
                   NUI_PW * 4);
        }
        if (mac_refresh) {
            /* the guest's picture changed (or ours): ours at the full rate */
            nano_busy_at(nui_still() ? 66 : 33);
        }
    }
    if (mac_refresh && running) {
        if (!nui_still()) {
            nano_busy();
        } else if (!slow_refresh && now_ms() - busy_ms >= 2000) {
            slow_refresh = 1;
            update_displaychangelistener(dcl, 100);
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

/*
 * A Mac (NANO_MAC): the refresh every 33 ms while anything of ours happens
 * (a touch, a button, our ring or queue), every 66 ms while only the
 * guest's picture changes (a slow iPod's Mac draws a few frames a second),
 * every 100 ms once all has been still for 2 s. Each refresh asks QEMU's
 * VGA which lines changed, which walks the guest's TLB (dirty tracking),
 * and converts them: about a tenth of the iPod's time while a window drew.
 */
static void nano_busy_at(int ms)
{
    busy_ms = now_ms();
    if (slow_refresh || refresh_ms != ms) {
        slow_refresh = 0;
        refresh_ms = ms;
        update_displaychangelistener(&nano_dcl, ms);
    }
}

static void nano_busy(void)
{
    nano_busy_at(33);
}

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
            /* the report's own time: a Mac's trackpad goes by the finger's speed */
            nui_touch_time((uint64_t)e.input_event_sec * 1000 + e.input_event_usec / 1000);
            nui_touch(ts_x, ts_y, ts_down, now_ms());
            if (mac_refresh) {
                nano_busy();
            }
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
            if (mac_refresh) {
                nano_busy();
            }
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
    mac_refresh = getenv("NANO_MAC") != NULL;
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
