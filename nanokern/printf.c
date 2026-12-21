/* SPDX-License-Identifier: GPL-2.0-only */
/* nanokern: a small printf (%d %u %x %p %s %c, widths, 0 padding, l) */
#include <stdarg.h>
#include "hw.h"

struct out { char *b; size_t n, i; int uart; };

/* the kernel's log: the serial port and the last 8 KB in RAM (the boot
 * screen and the stop screen show its end) */
static char logbuf[8192];
static unsigned logw;
void log_hook(void) __attribute__((weak));
void log_putc(char c)
{
	if (c == '\n')
		uart_putc('\r');
	uart_putc(c);
	logbuf[logw++ % sizeof(logbuf)] = c;
	if (c == '\n' && log_hook) log_hook();
}

/* the last n (at most 64) lines of the log, oldest first, each cut at w
 * characters; returns how many */
int log_tail(char lines[][56], int n, int w)
{
	static char lin[8192];
	unsigned len = logw < sizeof(logbuf) ? logw : sizeof(logbuf);
	int st[64], en[64], cnt = 0, end;
	for (unsigned j = 0; j < len; j++) lin[j] = logbuf[(logw - len + j) % sizeof(logbuf)];
	end = (int)len;
	if (end && lin[end - 1] == '\n') end--;
	if (n > 64) n = 64;
	if (w > 55) w = 55;
	while (cnt < n && end > 0) {
		int s = end;
		while (s > 0 && lin[s - 1] != '\n') s--;
		st[cnt] = s; en[cnt] = end; cnt++;
		end = s - 1;
	}
	for (int k = 0; k < cnt; k++) {
		int s = st[cnt - 1 - k], m = 0;
		for (int j = s; j < en[cnt - 1 - k] && m < w; j++) {
			char c = lin[j];
			lines[k][m++] = c >= ' ' && c < 127 ? c : ' ';
		}
		lines[k][m] = 0;
	}
	return cnt;
}

static void put(struct out *o, char c)
{
	if (o->uart) {
		log_putc(c);
	} else if (o->i + 1 < o->n) {
		o->b[o->i] = c;
	}
	o->i++;
}

static void vfmt(struct out *o, const char *f, va_list ap)
{
	for (; *f; f++) {
		if (*f != '%') { put(o, *f); continue; }
		f++;
		int zero = 0, w = 0, lng = 0;
		if (*f == '0') { zero = 1; f++; }
		while (*f >= '0' && *f <= '9') w = w * 10 + (*f++ - '0');
		while (*f == 'l') { lng++; f++; }
		char tmp[24]; int k = 0; unsigned long long v; int neg = 0;
		switch (*f) {
		case 'd':
			{ long long s = lng >= 2 ? va_arg(ap, long long) : va_arg(ap, int);
			  if (s < 0) { neg = 1; v = -s; } else v = s; }
			goto dec;
		case 'u':
			v = lng >= 2 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned);
		dec:
			do tmp[k++] = '0' + v % 10; while (v /= 10);
			if (neg) tmp[k++] = '-';
			break;
		case 'p': put(o, '0'); put(o, 'x'); zero = 1; w = 8; /* fall through */
		case 'x':
			v = lng >= 2 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned);
			do tmp[k++] = "0123456789abcdef"[v & 15]; while (v >>= 4);
			break;
		case 's':
			{ const char *s = va_arg(ap, const char *); if (!s) s = "(null)";
			  int len = 0; while (s[len]) len++;
			  for (; len < w; w--) put(o, ' ');
			  while (*s) put(o, *s++); }
			continue;
		case 'c': put(o, (char)va_arg(ap, int)); continue;
		case '%': put(o, '%'); continue;
		default: put(o, '%'); put(o, *f); continue;
		}
		for (; k < w; w--) put(o, zero ? '0' : ' ');
		while (k) put(o, tmp[--k]);
	}
}

int kprintf(const char *fmt, ...)
{
	struct out o = { 0, 0, 0, 1 };
	va_list ap;
	va_start(ap, fmt); vfmt(&o, fmt, ap); va_end(ap);
	return (int)o.i;
}

int kvsnprintf(char *b, size_t n, const char *fmt, va_list ap)
{
	struct out o = { b, n, 0, 0 };
	vfmt(&o, fmt, ap);
	if (n) b[o.i < n ? o.i : n - 1] = 0;
	return (int)o.i;
}

int ksnprintf(char *b, size_t n, const char *fmt, ...)
{
	va_list ap;
	int r;
	va_start(ap, fmt); r = kvsnprintf(b, n, fmt, ap); va_end(ap);
	return r;
}

void kputs(const char *s) { kprintf("%s", s); }
