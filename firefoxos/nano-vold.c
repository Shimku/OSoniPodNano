// SPDX-License-Identifier: MIT
/*
 * nano-vold: Android's volume daemon (vold), as far as Firefox OS 1.0 asks
 * it, for the iPod.
 *
 * Firefox OS's apps find their pictures and songs on the "memory card"
 * (/sdcard), and Gecko asks vold whether that card is there ("volume list"
 * on vold's socket). Android's vold looks for an SD card's block device,
 * which the iPod has not got: Gallery and Music then said "No memory card".
 * Here /sdcard is a folder (stage 1: the iPod's "Firefox OS" folder, read
 * only, or an empty one), always there, so this says the card is mounted
 * (state 4) and turns down everything else (mounting, sharing over USB).
 *
 * vold's protocol (Android 4.0 FrameworkListener): commands and answers are
 * text ended by a NUL, an answer a code and its words; 1xx are part of an
 * answer, 2xx and up end it. init makes the socket ("socket vold stream" in
 * init.rc) and hands it over in ANDROID_SOCKET_vold.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAXC 8

static void say(const char *m)
{
	int k = open("/dev/kmsg", O_WRONLY);

	if (k >= 0) {
		dprintf(k, "nano-vold: %s\n", m);
		close(k);
	}
}

static void answer(int fd, const char *line)
{
	size_t n = strlen(line) + 1;	/* with its NUL */

	if (write(fd, line, n) != (ssize_t)n)
		say("a client went away while being answered");
}

static void command(int fd, const char *cmd)
{
	char m[160];

	if (!strcmp(cmd, "volume list")) {
		answer(fd, "110 sdcard /sdcard 4");
		answer(fd, "200 Volumes listed.");
		return;
	}
	snprintf(m, sizeof(m), "not here: %.120s", cmd);
	say(m);
	answer(fd, "500 Command not supported on the iPod");
}

int main(void)
{
	struct pollfd p[1 + MAXC];
	char buf[MAXC][512];
	size_t len[MAXC];
	const char *env = getenv("ANDROID_SOCKET_vold");
	int lfd = env ? atoi(env) : -1, n = 1, i;

	if (lfd < 0 || listen(lfd, 4) != 0) {
		say("no vold socket from init");
		return 1;
	}
	say("ready: the memory card is /sdcard");
	p[0].fd = lfd;
	p[0].events = POLLIN;
	for (;;) {
		if (poll(p, (nfds_t)n, -1) < 0) {
			if (errno == EINTR)
				continue;
			return 1;
		}
		if (p[0].revents & POLLIN) {
			int c = accept(lfd, NULL, NULL);

			if (c >= 0 && n < 1 + MAXC) {
				p[n].fd = c;
				p[n].events = POLLIN;
				p[n].revents = 0;
				len[n - 1] = 0;
				n++;
			} else if (c >= 0) {
				close(c);
			}
		}
		for (i = 1; i < n; i++) {
			ssize_t r;
			size_t k, start;

			if (!(p[i].revents & (POLLIN | POLLHUP | POLLERR)))
				continue;
			r = read(p[i].fd, buf[i - 1] + len[i - 1], sizeof(buf[0]) - len[i - 1]);
			if (r <= 0) {
				/* gone: the last one takes its place */
				close(p[i].fd);
				p[i] = p[n - 1];
				memcpy(buf[i - 1], buf[n - 2], len[n - 2]);
				len[i - 1] = len[n - 2];
				n--;
				i--;
				continue;
			}
			len[i - 1] += (size_t)r;
			/* each command ends with a NUL */
			for (start = 0, k = 0; k < len[i - 1]; k++)
				if (buf[i - 1][k] == 0) {
					command(p[i].fd, buf[i - 1] + start);
					start = k + 1;
				}
			memmove(buf[i - 1], buf[i - 1] + start, len[i - 1] - start);
			len[i - 1] -= start;
			if (len[i - 1] == sizeof(buf[0]))
				len[i - 1] = 0;	/* a command too long for anyone: dropped */
		}
	}
}
