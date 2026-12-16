// SPDX-License-Identifier: MIT
/*
 * nano-keys: the iPod's Play button for Firefox OS 1.0.
 *
 * The iPod's buttons come as KEY_PLAYPAUSE (Play), and Gecko 18 knows only
 * Home, Power, Back, Menu, Search and the volume keys (nsAppShell.cpp,
 * maybeSendKeyEvent): Play was dropped there, whatever the key layout said.
 * This reads the iPod's buttons and passes Play on, from a uinput device of
 * its own, as KEY_MENU. Gecko sends that to Gaia's system app as
 * "menu-button-press", which Gaia 1.0 has no other use for; the system app
 * plays or pauses Music with it (fxbuild.sh, nano_play.js). The other
 * buttons are not touched (no grab): they reach Gecko as before.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define BUTTONS "iPod nano buttons"

static void say(const char *m)
{
	int k = open("/dev/kmsg", O_WRONLY);

	if (k >= 0) {
		dprintf(k, "nano-keys: %s\n", m);
		close(k);
	}
}

/* the iPod's buttons: the event device of that name */
static int buttons(void)
{
	char path[300], name[64];
	struct dirent *e;
	DIR *d = opendir("/dev/input");
	int fd = -1;

	if (!d)
		return -1;
	while (fd < 0 && (e = readdir(d))) {
		if (strncmp(e->d_name, "event", 5))
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		memset(name, 0, sizeof(name));
		if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0 || strcmp(name, BUTTONS)) {
			close(fd);
			fd = -1;
		}
	}
	closedir(d);
	return fd;
}

static int relay(void)
{
	static const char *const paths[] = { "/dev/uinput", "/dev/input/uinput", "/dev/misc/uinput" };
	struct uinput_user_dev u;
	unsigned i;
	int fd = -1;

	for (i = 0; fd < 0 && i < sizeof(paths) / sizeof(paths[0]); i++)
		fd = open(paths[i], O_WRONLY);
	if (fd < 0)
		return -1;
	memset(&u, 0, sizeof(u));
	snprintf(u.name, sizeof(u.name), "iPod nano Play");
	u.id.bustype = BUS_VIRTUAL;
	if (ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0 || ioctl(fd, UI_SET_KEYBIT, KEY_MENU) < 0 ||
	    write(fd, &u, sizeof(u)) != (ssize_t)sizeof(u) || ioctl(fd, UI_DEV_CREATE) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static void send_key(int fd, int down)
{
	struct input_event ev[2];

	memset(ev, 0, sizeof(ev));
	ev[0].type = EV_KEY;
	ev[0].code = KEY_MENU;
	ev[0].value = down;
	ev[1].type = EV_SYN;
	ev[1].code = SYN_REPORT;
	if (write(fd, ev, sizeof(ev)) < 0)
		say("could not pass Play on");
}

int main(void)
{
	struct input_event ev;
	int in = -1, out, tries;

	/* (the buttons' device node can come a little after init starts us) */
	for (tries = 0; in < 0 && tries < 30; tries++) {
		in = buttons();
		if (in < 0)
			sleep(1);
	}
	if (in < 0) {
		say("no \"" BUTTONS "\" device");
		return 1;
	}
	out = relay();
	if (out < 0) {
		say("no uinput");
		return 1;
	}
	say("ready: Play passed on as Menu");
	for (;;) {
		ssize_t n = read(in, &ev, sizeof(ev));

		if (n < 0 && errno == EINTR)
			continue;
		if (n != (ssize_t)sizeof(ev))
			return 1;
		/* down and up; the kernel's repeats (value 2) left out */
		if (ev.type == EV_KEY && ev.code == KEY_PLAYPAUSE && ev.value < 2)
			send_key(out, ev.value);
	}
}
