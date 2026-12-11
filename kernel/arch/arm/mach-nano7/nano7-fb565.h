/* SPDX-License-Identifier: GPL-2.0-only */
/* Android's RGB565 frame, as fb565_lite (drivers/android) made it, for the
 * GPU (mbx.c); set once by fb565_lite, kept in lcd.c (always built) */
#ifndef NANO7_FB565_H
#define NANO7_FB565_H
#include <linux/types.h>
struct nano7_fb565 {
	void *va;		/* kernel address (cached RAM, alloc_pages_exact) */
	phys_addr_t pa;
	size_t len;		/* bytes, a whole number of pages */
	u32 width, height;	/* pixels; rows of width * 2 bytes */
};
extern struct nano7_fb565 nano7_fb565;
#endif
