// SPDX-License-Identifier: MIT
/*
 * nanologd: Android's logd (5.0 and up) for the nano, the way the kernel's
 * logger_lite (/dev/log/...) is the log for 1.6 to 4.4. From 5.0 liblog
 * sends each message as a datagram to logd's socket /dev/socket/logdw
 * instead of writing to /dev/log/...; Google's logd keeps them in RAM for
 * logcat (a 1 to 3 MB process, on an iPod where 5.0 is short of every MB)
 * and none of them reach the kernel log, so the status lines, the USB log
 * and the tests see nothing of Android. This one keeps nothing: each text
 * message goes on to logger_lite, which puts it in the kernel log exactly
 * as for 1.6 to 4.4 (same "I/tag: text" lines, same logger_lite.min);
 * the binary events log is dropped there too. There is no logcat (its
 * sockets logd and logdr are never listened on, so it says it cannot
 * connect).
 *
 * Stage 1 (android/rootfs/init) binds this over the image's
 * /system/bin/logd, so init.rc's own "service logd" starts it with the
 * sockets init made: logdw comes as the fd in ANDROID_SOCKET_logdw.
 *
 * A datagram (system/core/liblog/logd_write.c, 5.0): log id (1 byte),
 * thread id (2), time (4 + 4), then what liblog writes to /dev/log/... on
 * older releases: priority (1), tag, NUL, text, NUL.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <unistd.h>

#define HDR 11	/* log id, tid, seconds, nanoseconds */

/* liblog's log ids (5.0): main 0, radio 1, events 2, system 3; later
 * releases add crash 4 and more, which go to main */
static const char *dev_name[] = { "main", "radio", "events", "system" };

static int open_dev(const char *name)
{
	char p[64];
	int fd;

	snprintf(p, sizeof(p), "/dev/log/%s", name);
	fd = open(p, O_WRONLY | O_CLOEXEC);
	if (fd >= 0)
		return fd;
	/* no node (ueventd not done yet, or a release whose ueventd no longer
	 * makes them): one of our own from the misc device's numbers */
	snprintf(p, sizeof(p), "/sys/class/misc/log_%s/dev", name);
	FILE *f = fopen(p, "r");
	unsigned ma, mi;
	if (!f)
		return -1;
	if (fscanf(f, "%u:%u", &ma, &mi) != 2) {
		fclose(f);
		return -1;
	}
	fclose(f);
	snprintf(p, sizeof(p), "/dev/.nanolog-%s", name);
	unlink(p);
	if (mknod(p, S_IFCHR | 0600, makedev(ma, mi)) != 0)
		return -1;
	fd = open(p, O_WRONLY | O_CLOEXEC);
	unlink(p);
	return fd;
}

static int logdw(void)
{
	const char *e = getenv("ANDROID_SOCKET_logdw");
	if (e && *e)
		return atoi(e);
	/* started by hand: make the socket as init would */
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (s < 0)
		return -1;
	strcpy(a.sun_path, "/dev/socket/logdw");
	unlink(a.sun_path);
	if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
		close(s);
		return -1;
	}
	chmod(a.sun_path, 0222);
	return s;
}

int main(void)
{
	static char buf[4096 + HDR + 1];
	int fds[4] = { -1, -1, -1, -1 };
	int s = logdw();

	if (s < 0) {
		fprintf(stderr, "nanologd: no logdw socket\n");
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);
	for (;;) {
		ssize_t n = recv(s, buf, sizeof(buf) - 1, 0);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			sleep(1);
			continue;
		}
		if (n < HDR + 2)
			continue;
		unsigned id = (unsigned char)buf[0];
		if (id == 2)	/* events: binary, dropped (as logger_lite does) */
			continue;
		if (id >= sizeof(dev_name) / sizeof(dev_name[0]))
			id = 0;
		if (fds[id] < 0 && (fds[id] = open_dev(dev_name[id])) < 0)
			continue;
		/* priority, tag, NUL, text, NUL: as liblog writes it to
		 * /dev/log/... before 5.0; logger_lite filters by priority */
		if (write(fds[id], buf + HDR, (size_t)n - HDR) < 0 && errno != EINTR) {
			close(fds[id]);
			fds[id] = -1;
		}
	}
}
