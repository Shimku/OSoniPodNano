// SPDX-License-Identifier: MIT
/*
 * nano-ril: the phone radio's socket for Firefox OS 1.0, on an iPod that
 * has no radio.
 *
 * Gecko talks to the radio through Android's rild, on the socket
 * /dev/socket/rilproxy. With nothing there it tried again every second for
 * as long as it ran, each time with "I/Gonk: Cannot open socket for RIL!"
 * in the log (the kernel log here, and the screen while it starts: iPod,
 * 14 Dec). This listens on that socket and reads what Gecko sends without
 * answering, so Gecko connects once and waits for a radio that never says
 * it is there: what Firefox OS shows does not change (no SIM, no network).
 *
 * init makes the socket ("socket rilproxy stream" in init.rc) and hands it
 * over in ANDROID_SOCKET_rilproxy.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAXC 4

static void say(const char *m)
{
	int k = open("/dev/kmsg", O_WRONLY);

	if (k >= 0) {
		dprintf(k, "nano-ril: %s\n", m);
		close(k);
	}
}

int main(void)
{
	struct pollfd p[1 + MAXC];
	char buf[4096];
	const char *env = getenv("ANDROID_SOCKET_rilproxy");
	int lfd = env ? atoi(env) : -1, n = 1, i;

	if (lfd < 0 || listen(lfd, 4) != 0) {
		say("no rilproxy socket from init");
		return 1;
	}
	say("ready: no radio here");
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
				n++;
			} else if (c >= 0) {
				close(c);
			}
		}
		for (i = 1; i < n; i++) {
			if (!(p[i].revents & (POLLIN | POLLHUP | POLLERR)))
				continue;
			if (read(p[i].fd, buf, sizeof(buf)) <= 0) {
				/* gone: the last one takes its place */
				close(p[i].fd);
				p[i] = p[n - 1];
				n--;
				i--;
			}
		}
	}
}
