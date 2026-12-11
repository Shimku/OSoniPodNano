// touchhid: the iPod's touch screen and buttons for webOS 1.4's LunaSysMgr,
// in place of hidd's Pixi plugins (which read the Pixi's own touch chip).
// LunaSysMgr binds a datagram socket for each hidd plugin and reads Linux
// input_event records from it (HostArm::readHidEvents). For a touch, Palm's
// plugin sends, per change: type 7 (Palm's finger id: code = the finger's
// down time in ms, value = seconds), ABS_X, ABS_Y (screen pixels), BTN_TOUCH
// and EV_SYN. Keys go to the keypad socket, as webOS's codes: Power is the
// Pixi's KEY_END, Home its centre button; Play/Pause is the Back gesture.
//   touchhid ROOT [W H]   (ROOT: where webOS's / is, e.g. /tmp/w; W x H:
//                          webOS's screen when fbscale shows it smaller,
//                          e.g. 320 576: touches are scaled to it)
// The sockets are in webOS's /var/tmp/hidd, and its /var/tmp is a link to
// /tmp: from outside webOS that link would lead to this system's /tmp, so
// ROOT/tmp/hidd is used.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

/* the 32-bit input_event both this kernel and webOS 1.4 use (16 bytes) */
struct ev32 { uint32_t sec, usec; uint16_t type, code; int32_t value; };

#define BITS(n) (((n) + 31) / 32)

static int has_bit(const unsigned *b, int n) { return b[n / 32] >> (n % 32) & 1; }

static void send_events(int s, const char *path, struct ev32 *ev, int n)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };

	static int logged;
	int r;

	strncpy(a.sun_path, path, sizeof(a.sun_path) - 1);
	r = (int)sendto(s, ev, n * sizeof(*ev), 0, (struct sockaddr *)&a, sizeof(a));
	if (logged < 20) {	/* the first sends, sent or not, for the log */
		fprintf(stderr, "touchhid: %d events (type %u code %u value %d) to %s: %s\n", n,
			ev[0].type, ev[0].code, ev[0].value, path, r < 0 ? strerror(errno) : "sent");
		logged++;
	}
}

static void set(struct ev32 *e, const struct ev32 *t, int type, int code, int value);

/* webOS's Back, as the Pixi's touch panel plugin sends it: a finger drawn
 * right to left across the gesture area (below the screen's last row), and
 * on its last report, with the finger up, the gesture itself: an event of
 * type 6, code 0 (LunaSysMgr's HostArm::penEventCallback and lookupGesture;
 * the gesture is stored in the current finger's record, so a type 6 event
 * with no finger before it crashed LunaSysMgr: NanoEmu, 8 Dec) */
static void back_gesture(int s, const char *tp, int w, int h)
{
	struct ev32 t = { 0 }, out[6];
	struct timespec ts;
	int k;

	clock_gettime(CLOCK_REALTIME, &ts);
	t.sec = ts.tv_sec;
	t.usec = ts.tv_nsec / 1000;
	for (k = 0; k < 4; k++) {
		struct ev32 n = t;
		long us = t.usec + 30000L * k;
		int i = 0;

		n.sec = t.sec + us / 1000000;
		n.usec = us % 1000000;
		set(&out[i++], &n, 7, (t.usec / 1000) & 0xffff, t.sec);
		set(&out[i++], &n, EV_ABS, ABS_X, w * (7 - 2 * k) / 8);
		set(&out[i++], &n, EV_ABS, ABS_Y, h + 20);
		if (k == 3)
			set(&out[i++], &n, 6, 0, 1);
		set(&out[i++], &n, EV_KEY, BTN_TOUCH, k < 3);
		set(&out[i++], &n, EV_SYN, SYN_REPORT, 0);
		send_events(s, tp, out, i);
		usleep(30000);
	}
}

static void set(struct ev32 *e, const struct ev32 *t, int type, int code, int value)
{
	e->sec = t->sec;
	e->usec = t->usec;
	e->type = type;
	e->code = code;
	e->value = value;
}

int main(int argc, char **argv)
{
	char tp[160], kp[160], dev[64];
	int touch = -1, keys = -1, s, x = 0, y = 0, down = 0, was = 0;
	int vw = argc > 3 ? atoi(argv[2]) : 0, vh = argc > 3 ? atoi(argv[3]) : 0, tw = 240, th = 432;
	uint32_t t0s = 0, t0u = 0;
	struct dirent *d;
	DIR *dir = opendir("/dev/input");

	if (argc < 2 || !dir)
		return fprintf(stderr, "touchhid ROOT\n"), 1;
	snprintf(tp, sizeof(tp), "%s/tmp/hidd/TouchpanelEventSocket", argv[1]);
	snprintf(kp, sizeof(kp), "%s/tmp/hidd/KeypadEventSocket", argv[1]);
	while ((d = readdir(dir))) {
		unsigned ev[BITS(EV_MAX + 1)] = { 0 }, key[BITS(KEY_MAX + 1)] = { 0 };
		int fd;

		if (strncmp(d->d_name, "event", 5))
			continue;
		snprintf(dev, sizeof(dev), "/dev/input/%s", d->d_name);
		fd = open(dev, O_RDONLY);
		if (fd < 0)
			continue;
		ioctl(fd, EVIOCGBIT(0, sizeof(ev)), ev);
		ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key)), key);
		if (has_bit(ev, EV_ABS) && touch < 0) {
			struct input_absinfo ax, ay;

			touch = fd;
			if (!ioctl(fd, EVIOCGABS(ABS_X), &ax) && !ioctl(fd, EVIOCGABS(ABS_Y), &ay) &&
			    ax.maximum > 0 && ay.maximum > 0)
				tw = ax.maximum + 1, th = ay.maximum + 1;
			printf("touchhid: touch %s (%d x %d)\n", dev, tw, th);
		} else if (has_bit(ev, EV_KEY) && !has_bit(key, BTN_TOUCH) && keys < 0) {
			keys = fd;
			printf("touchhid: keys %s\n", dev);
		} else {
			close(fd);
		}
	}
	closedir(dir);
	s = socket(AF_UNIX, SOCK_DGRAM, 0);
	if (touch < 0 || s < 0)
		return fprintf(stderr, "touchhid: no touch screen\n"), 1;
	fflush(stdout);
	for (;;) {
		struct pollfd p[2] = { { touch, POLLIN, 0 }, { keys, POLLIN, 0 } };
		struct ev32 in, out[5];

		if (poll(p, keys >= 0 ? 2 : 1, -1) < 0)
			continue;
		if (p[1].revents & POLLIN && read(keys, &in, sizeof(in)) == sizeof(in)) {
			/* webOS's key codes (HostArmPixie::lookupKey): the Pixi's power
			 * button is KEY_END, its gesture area's centre button (the card
			 * view) KEY_REPLY; volume keys are the same */
			if (in.type == EV_KEY && in.code == KEY_POWER)
				in.code = KEY_END;
			else if (in.type == EV_KEY && in.code == KEY_HOME)
				in.code = KEY_REPLY;
			if (in.type == EV_KEY && in.code == KEY_PLAYPAUSE) {
				/* Play/Pause: Back (the gesture), when pressed, with no
				 * finger on the screen */
				if (in.value == 1 && !down)
					back_gesture(s, tp, vw > 0 ? vw : tw, vh > 0 ? vh : th);
			} else if (in.type == EV_KEY || in.type == EV_SYN)
				send_events(s, kp, &in, 1);
		}
		if (!(p[0].revents & POLLIN) || read(touch, &in, sizeof(in)) != sizeof(in))
			continue;
		if (in.type == EV_ABS && in.code == ABS_X)
			x = in.value;
		else if (in.type == EV_ABS && in.code == ABS_Y)
			y = in.value;
		else if (in.type == EV_KEY && in.code == BTN_TOUCH)
			down = in.value != 0;
		else if (in.type == EV_SYN && in.code == SYN_REPORT) {
			if (down && !was) {
				t0s = in.sec;		/* a new finger: its id is its down time */
				t0u = in.usec;
			}
			if (down || was) {
				set(&out[0], &in, 7, (t0u / 1000) & 0xffff, t0s);
				set(&out[1], &in, EV_ABS, ABS_X, vw > 0 ? x * vw / tw : x);
				set(&out[2], &in, EV_ABS, ABS_Y, vh > 0 ? y * vh / th : y);
				set(&out[3], &in, EV_KEY, BTN_TOUCH, down);
				set(&out[4], &in, EV_SYN, SYN_REPORT, 0);
				send_events(s, tp, out, 5);
			}
			was = down;
		}
	}
}
