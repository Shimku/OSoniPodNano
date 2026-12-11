// SPDX-License-Identifier: MIT
/*
 * nano-homekey: the iPod's Home button in Sailfish (a short press).
 *
 * Sailfish phones have no Home button, so nothing in Sailfish reads it
 * (kit-22 on the iPod: "home, nothing happens"). This reads the iPod's
 * buttons (the input device "iPod nano buttons", the same events mce and
 * lipstick get) and, when Home is pressed and let go within 1.5 s:
 *   - with the screen off or dimmed: turns it on (mcetool -U), as Power
 *     does; it shows the lock screen if Sailfish had locked;
 *   - with the screen on: brings the home screen to the front (the
 *     compositor's goToHome, through NanoHomeKey.qml on the session bus),
 *     as a swipe in from the side edge does; the app stays open as a card.
 * Holding Home 2 s still restarts the iPod (the kernel does that; this
 * does nothing for a press that long).
 *
 * Static (no library from the Sailfish image); it runs dbus-send and
 * mcetool from the image.
 */
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#define NAME	"iPod nano buttons"
#define SHORT_MS 1500

static int open_buttons(void)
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
		fd = open(path, O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			continue;
		memset(name, 0, sizeof(name));
		if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0 || strcmp(name, NAME)) {
			close(fd);
			fd = -1;
		}
	}
	closedir(d);
	return fd;
}

/* the display's state from mce: 1 on, 0 off or dimmed, -1 unknown */
static int display_on(void)
{
	char line[256];
	int on = -1;
	FILE *p = popen("dbus-send --system --print-reply --dest=com.nokia.mce /com/nokia/mce/request "
			"com.nokia.mce.request.get_display_status 2>/dev/null", "r");

	if (!p)
		return -1;
	while (fgets(line, sizeof(line), p)) {
		if (strstr(line, "string \"on\""))
			on = 1;
		else if (strstr(line, "string \"off\"") || strstr(line, "string \"dim\""))
			on = 0;
	}
	pclose(p);
	return on;
}

static void run(const char *cmd)
{
	int r = system(cmd);

	if (r != 0)
		fprintf(stderr, "nano-homekey: \"%s\" returned %d\n", cmd, r);
}

int main(void)
{
	struct input_event ev;
	long long down = -1;
	int fd, i;

	/* the device is there from the start; a few tries in case it is not yet */
	for (i = 0; i < 30 && (fd = open_buttons()) < 0; i++)
		sleep(1);
	if (fd < 0) {
		fprintf(stderr, "nano-homekey: no \"%s\" input device\n", NAME);
		return 1;
	}
	fprintf(stderr, "nano-homekey: Home shows the home screen (and wakes the screen)\n");
	while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
		long long ms = (long long)ev.input_event_sec * 1000 + ev.input_event_usec / 1000;

		if (ev.type != EV_KEY || ev.code != KEY_HOME)
			continue;
		if (ev.value == 1) {
			down = ms;
		} else if (ev.value == 0 && down >= 0) {
			long long held = ms - down;

			down = -1;
			if (held >= SHORT_MS)
				continue;
			if (display_on() == 1)
				run("dbus-send --session --type=method_call --dest=org.nano.homekey / "
				    "org.nano.homekey.goHome");
			else
				run("mcetool -U >/dev/null");
		}
	}
	fprintf(stderr, "nano-homekey: the buttons went away\n");
	return 1;
}
