// SPDX-License-Identifier: MIT
/*
 * nano-permission: Android's "permission" binder service (IPermissionController)
 * for Firefox OS 1.0 on the iPod, where nothing else provides it.
 *
 * In Android the permission service is part of system_server (Java), which
 * Firefox OS does not run. Android 4.0's mediaserver asks it whether a caller
 * may change audio settings (MODIFY_AUDIO_SETTINGS) and waits until a
 * "permission" service exists: Firefox OS 1.0's first volume call then waited
 * for ever on its main thread, before its first frame (Firefox OS 2.2 has
 * its own; 1.0 has not). This answers every checkPermission with yes, as
 * Firefox OS's own service did: on the iPod, Firefox OS is the only caller.
 *
 * Plain binder (protocol 7: Android 4.4 and earlier, 32-bit), the way
 * Android 4.0's servicemanager talks to the driver: no Android libraries.
 */
#define BINDER_IPC_32BIT 1
#include <errno.h>
#include <fcntl.h>
#include <linux/android/binder.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define SVC_MGR_ADD_SERVICE 3
#define CHECK_PERMISSION_TRANSACTION 1	/* IBinder::FIRST_CALL_TRANSACTION */
#define INTERFACE_TRANSACTION 0x5f4e5446	/* '_NTF' */

static int fd;

static void say(const char *m)
{
	int k = open("/dev/kmsg", O_WRONLY);

	if (k >= 0) {
		dprintf(k, "nano-permission: %s\n", m);
		close(k);
	}
}

static int bwrite(const void *data, size_t len)
{
	struct binder_write_read bwr = { 0 };

	bwr.write_size = len;
	bwr.write_buffer = (uintptr_t)data;
	return ioctl(fd, BINDER_WRITE_READ, &bwr);
}

/* a parcel being written */
struct parcel {
	uint8_t buf[256];
	size_t len;
	binder_size_t offs[2];
	size_t noffs;
};

static void put32(struct parcel *p, uint32_t v)
{
	memcpy(p->buf + p->len, &v, 4);
	p->len += 4;
}

static void put_str16(struct parcel *p, const char *s)
{
	size_t n = strlen(s), i;

	put32(p, n);
	for (i = 0; i <= n; i++) {
		uint16_t c = (uint8_t)s[i];

		memcpy(p->buf + p->len, &c, 2);
		p->len += 2;
	}
	p->len = (p->len + 3) & ~3u;
}

static void put_binder(struct parcel *p, uintptr_t ptr)
{
	struct flat_binder_object o = { 0 };

	o.hdr.type = BINDER_TYPE_BINDER;
	o.flags = 0x7f | FLAT_BINDER_FLAG_ACCEPTS_FDS;
	o.binder = ptr;
	o.cookie = ptr;
	p->offs[p->noffs++] = p->len;
	memcpy(p->buf + p->len, &o, sizeof(o));
	p->len += sizeof(o);
}

/* a transaction (to handle 0, the service manager) or a reply */
static int send_txn(uint32_t cmd, uint32_t code, struct parcel *p, uint32_t flags)
{
	struct {
		uint32_t cmd;
		struct binder_transaction_data t;
	} __attribute__((packed)) w;

	memset(&w, 0, sizeof(w));
	w.cmd = cmd;
	w.t.target.handle = 0;
	w.t.code = code;
	w.t.flags = flags;
	w.t.data_size = p->len;
	w.t.offsets_size = p->noffs * sizeof(binder_size_t);
	w.t.data.ptr.buffer = (uintptr_t)p->buf;
	w.t.data.ptr.offsets = (uintptr_t)p->offs;
	return bwrite(&w, sizeof(w));
}

static void free_buffer(binder_uintptr_t b)
{
	struct {
		uint32_t cmd;
		binder_uintptr_t b;
	} __attribute__((packed)) w = { BC_FREE_BUFFER, b };

	bwrite(&w, sizeof(w));
}

static char service_token;	/* the address of this is the service's binder */

int main(void)
{
	struct parcel p = { 0 };
	uint32_t rbuf[128];
	uint32_t v;
	int registered = 0;

	fd = open("/dev/binder", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		say("no /dev/binder");
		return 1;
	}
	if (mmap(NULL, 128 * 1024, PROT_READ, MAP_PRIVATE, fd, 0) == MAP_FAILED) {
		say("binder mmap failed");
		return 1;
	}
	/* addService("permission", this) to the service manager */
	put32(&p, 0);				/* strict mode policy */
	put_str16(&p, "android.os.IServiceManager");
	put_str16(&p, "permission");
	put_binder(&p, (uintptr_t)&service_token);
	if (send_txn(BC_TRANSACTION, SVC_MGR_ADD_SERVICE, &p, 0) < 0) {
		say("addService failed");
		return 1;
	}
	v = BC_ENTER_LOOPER;
	bwrite(&v, 4);
	for (;;) {
		struct binder_write_read bwr = { 0 };
		uint8_t *q, *end;

		bwr.read_size = sizeof(rbuf);
		bwr.read_buffer = (uintptr_t)rbuf;
		if (ioctl(fd, BINDER_WRITE_READ, &bwr) < 0) {
			if (errno == EINTR)
				continue;
			say("binder read failed");
			return 1;
		}
		q = (uint8_t *)rbuf;
		end = q + bwr.read_consumed;
		while (q + 4 <= end) {
			uint32_t cmd;

			memcpy(&cmd, q, 4);
			q += 4;
			switch (cmd) {
			case BR_NOOP:
			case BR_TRANSACTION_COMPLETE:
			case BR_SPAWN_LOOPER:
				break;
			case BR_INCREFS:
			case BR_ACQUIRE: {
				struct {
					uint32_t cmd;
					binder_uintptr_t ptr, cookie;
				} __attribute__((packed)) w;

				w.cmd = cmd == BR_INCREFS ? BC_INCREFS_DONE : BC_ACQUIRE_DONE;
				memcpy(&w.ptr, q, sizeof(w.ptr) * 2);
				bwrite(&w, sizeof(w));
				q += sizeof(binder_uintptr_t) * 2;
				break;
			}
			case BR_RELEASE:
			case BR_DECREFS:
				q += sizeof(binder_uintptr_t) * 2;
				break;
			case BR_REPLY: {
				struct binder_transaction_data t;

				memcpy(&t, q, sizeof(t));
				q += sizeof(t);
				free_buffer(t.data.ptr.buffer);
				if (!registered) {
					registered = 1;
					say("the permission service is up (every check: yes)");
				}
				break;
			}
			case BR_TRANSACTION: {
				struct binder_transaction_data t;
				struct parcel r = { 0 };

				memcpy(&t, q, sizeof(t));
				q += sizeof(t);
				if (t.code == INTERFACE_TRANSACTION)
					put_str16(&r, "android.os.IPermissionController");
				else if (t.code == CHECK_PERMISSION_TRANSACTION) {
					put32(&r, 0);	/* no exception */
					put32(&r, 1);	/* granted */
				} else
					put32(&r, 0);
				free_buffer(t.data.ptr.buffer);
				if (!(t.flags & TF_ONE_WAY))
					send_txn(BC_REPLY, 0, &r, 0);
				break;
			}
			case BR_DEAD_REPLY:
			case BR_FAILED_REPLY:
				say(registered ? "a transaction failed" : "addService was refused");
				break;
			default:
				/* anything else: stop reading this batch */
				q = end;
				break;
			}
		}
	}
}
