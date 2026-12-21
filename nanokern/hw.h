/* SPDX-License-Identifier: GPL-2.0-only */
/* nanokern: the iPod nano 7G's registers (S5L8740), as our Linux port has
 * them (kernel/arch/arm/mach-nano7, nano7.dts) */
#ifndef HW_H
#define HW_H
#include <stdint.h>
#include <stddef.h>

#define REG32(a)	(*(volatile uint32_t *)(uintptr_t)(a))

#define RAM_BASE	0x08000000u
#define FB_PA		0x0be00000u	/* the framebuffer: 240 x 432, 32-bit */
#define NANDMAP_PA	0x0be80000u	/* the iOS app's map of the flash */
#define NRFS_PA		0x0bd00000u	/* the bundle's file table (shim.c) */
#define DTB_PA		0x09f00000u

#define UART3		0x3dd00000u
#define TIMER		0x3c700000u
#define VIC0		0x38e00000u
#define VIC1		0x38e01000u
#define VIC_EDGE	0x38e02000u
#define WDT		0x3c800000u
#define LCD		0x38900000u
#define DSI_BRIDGE	0x38300000u
#define DSI_HOST	0x3d800000u

#define FB_W		240
#define FB_H		432

/* kernel services */
void uart_putc(char c);
void kputs(const char *s);
void log_putc(char c);
int log_tail(char lines[][56], int n, int w);
int kprintf(const char *fmt, ...);
int ksnprintf(char *b, size_t n, const char *fmt, ...);
uint32_t now_us(void);
void udelay(uint32_t us);
extern volatile uint32_t jiffies;	/* timer ticks */
#define HZ 1000
int real_hw(void);
void timer_init(void);
void lcd_frame(void);
void lcd_tick(void);
extern int lcd_auto;
void fb_fill(uint32_t rgb);
void fb_text(int x, int y, const char *s, uint32_t fg, uint32_t bg, int scale);
void panic(const char *fmt, ...) __attribute__((noreturn));
static inline void irq_enable(void) { __asm__ volatile("cpsie i" ::: "memory"); }
static inline void irq_disable(void) { __asm__ volatile("cpsid i" ::: "memory"); }
#endif
