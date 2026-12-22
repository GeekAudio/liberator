/*
 * lkpi_printf.c
 * RTW89 for macOS
 *
 * Kernel-style printf, logging, WARN/BUG, hex dumps and kstrto*.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

#define LINE_MAX_LKPI 1024

const char hex_asc[] = "0123456789abcdef";
static const char hex_asc_upper[] = "0123456789ABCDEF";

struct out {
	char *buf;
	size_t size;
	size_t len;
};

static void emit(struct out *o, char c)
{
	if (o->len + 1 < o->size)
		o->buf[o->len] = c;
	o->len++;
}

static void emits(struct out *o, const char *s, size_t n)
{
	for (size_t i = 0; i < n; i++)
		emit(o, s[i]);
}

static void emitz(struct out *o, const char *s)
{
	while (*s)
		emit(o, *s++);
}

#define F_LEFT   0x01
#define F_ZERO   0x02
#define F_PLUS   0x04
#define F_SPACE  0x08
#define F_ALT    0x10
#define F_UPPER  0x20

struct spec {
	int flags;
	int width;
	int prec;
	unsigned base;
};

static void pad(struct out *o, int n, char c)
{
	while (n-- > 0)
		emit(o, c);
}

static void put_num(struct out *o, u64 v, bool neg, const struct spec *s)
{
	char digits[24];
	int nd = 0;
	const char *tab = (s->flags & F_UPPER) ? hex_asc_upper : hex_asc;
	char sign = neg ? '-' : ((s->flags & F_PLUS) ? '+' : ((s->flags & F_SPACE) ? ' ' : 0));
	int zeros, total, left;

	if (v == 0)
		digits[nd++] = '0';
	while (v) {
		digits[nd++] = tab[v % s->base];
		v /= s->base;
	}

	if (s->prec == 0 && nd == 1 && digits[0] == '0')
		nd = 0;
	zeros = s->prec > nd ? s->prec - nd : 0;
	total = nd + zeros + (sign ? 1 : 0) + ((s->flags & F_ALT) && s->base == 16 ? 2 : 0);

	if ((s->flags & F_ZERO) && !(s->flags & F_LEFT) && s->prec < 0 && s->width > total) {
		zeros += s->width - total;
		total = s->width;
	}
	left = s->width > total ? s->width - total : 0;
	if (!(s->flags & F_LEFT))
		pad(o, left, ' ');
	if (sign)
		emit(o, sign);
	if ((s->flags & F_ALT) && s->base == 16) {
		emit(o, '0');
		emit(o, (s->flags & F_UPPER) ? 'X' : 'x');
	}
	pad(o, zeros, '0');
	while (nd)
		emit(o, digits[--nd]);
	if (s->flags & F_LEFT)
		pad(o, left, ' ');
}

static void put_str(struct out *o, const char *str, const struct spec *s)
{
	size_t n = 0;
	int left;

	if (!str)
		str = "(null)";
	while (str[n] && (s->prec < 0 || n < (size_t)s->prec))
		n++;
	left = s->width > (int)n ? s->width - (int)n : 0;
	if (!(s->flags & F_LEFT))
		pad(o, left, ' ');
	emits(o, str, n);
	if (s->flags & F_LEFT)
		pad(o, left, ' ');
}

static const struct { int e; const char *n; } errno_names[] = {
	{ EPERM, "EPERM" }, { ENOENT, "ENOENT" }, { EINTR, "EINTR" }, { EIO, "EIO" }, { ENXIO, "ENXIO" },
	{ EAGAIN, "EAGAIN" }, { ENOMEM, "ENOMEM" }, { EACCES, "EACCES" }, { EFAULT, "EFAULT" }, { EBUSY, "EBUSY" },
	{ EEXIST, "EEXIST" }, { ENODEV, "ENODEV" }, { EINVAL, "EINVAL" }, { ENOSPC, "ENOSPC" }, { ERANGE, "ERANGE" },
	{ ENOSYS, "ENOSYS" }, { ENODATA, "ENODATA" }, { EPROTO, "EPROTO" }, { EOVERFLOW, "EOVERFLOW" },
	{ EOPNOTSUPP, "EOPNOTSUPP" }, { EMSGSIZE, "EMSGSIZE" }, { ENOBUFS, "ENOBUFS" }, { ETIMEDOUT, "ETIMEDOUT" },
	{ ECONNRESET, "ECONNRESET" }, { EALREADY, "EALREADY" }, { EINPROGRESS, "EINPROGRESS" }, { ENOLINK, "ENOLINK" },
	{ EBADMSG, "EBADMSG" }, { ENOTSUPP, "ENOTSUPP" }, { EPROBE_DEFER, "EPROBE_DEFER" },
};

static const char *errno_name(long e)
{
	if (e < 0)
		e = -e;
	for (unsigned i = 0; i < ARRAY_SIZE(errno_names); i++)
		if (errno_names[i].e == e)
			return errno_names[i].n;
	return NULL;
}

static void put_mac(struct out *o, const u8 *m, bool reverse, char sep)
{
	for (int i = 0; i < 6; i++) {
		u8 b = reverse ? m[5 - i] : m[i];

		if (i && sep)
			emit(o, sep);
		emit(o, hex_asc[b >> 4]);
		emit(o, hex_asc[b & 0xf]);
	}
}

static void put_hexbytes(struct out *o, const u8 *p, int n, char sep)
{
	if (n < 0)
		n = 1;
	if (n > 64)
		n = 64;
	for (int i = 0; i < n; i++) {
		if (i && sep)
			emit(o, sep);
		emit(o, hex_asc[p[i] >> 4]);
		emit(o, hex_asc[p[i] & 0xf]);
	}
}

static int put_pointer(struct out *o, const char *f, const void *ptr, struct spec *s, va_list *ap)
{
	switch (f[0]) {
	case 'M':
	case 'm': {
		bool rev = f[1] == 'R';
		char sep = f[0] == 'M' ? ':' : 0;

		if (f[0] == 'M' && f[1] == 'F')
			sep = '-';
		if (!ptr) {
			emitz(o, "(null)");
			return (f[1] == 'R' || f[1] == 'F') ? 2 : 1;
		}
		put_mac(o, (const u8 *)ptr, rev, sep);
		return (f[1] == 'R' || f[1] == 'F') ? 2 : 1;
	}
	case 'h': {

		char sep = ' ';
		int used = 1;

		if (f[1] == 'C') { sep = ':'; used = 2; }
		else if (f[1] == 'D') { sep = '-'; used = 2; }
		else if (f[1] == 'N') { sep = 0; used = 2; }
		if (!ptr)
			emitz(o, "(null)");
		else
			put_hexbytes(o, (const u8 *)ptr, s->width, sep);
		s->width = 0;
		return used;
	}
	case 'e': {
		const char *n = errno_name((long)(intptr_t)ptr);

		if (n) {
			emit(o, '-');
			emitz(o, n);
		} else {
			s->base = 16;
			s->flags |= F_ALT;
			put_num(o, (u64)(uintptr_t)ptr, false, s);
		}
		return 1;
	}
	case 'S': case 's': case 'B': case 'F': case 'f':

		s->base = 16;
		s->flags |= F_ALT;
		put_num(o, (u64)(uintptr_t)ptr, false, s);
		return 1;
	case 'a': {

		u64 v = ptr ? *(const u64 *)ptr : 0;
		int used = (f[1] == 'd' || f[1] == 'p') ? 2 : 1;

		s->base = 16;
		s->flags |= F_ALT;
		put_num(o, v, false, s);
		return used;
	}
	case 'I':
		if (f[1] == '4') {
			const u8 *b = (const u8 *)ptr;
			struct spec d = { 0, 0, -1, 10 };

			for (int i = 0; i < 4; i++) {
				if (i)
					emit(o, '.');
				put_num(o, b ? b[i] : 0, false, &d);
			}
			return 2;
		}
		break;
	case 'U': {

		static const u8 be[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
		static const u8 le[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };
		const u8 *ord = (f[1] == 'l' || f[1] == 'L') ? le : be;
		const u8 *b = (const u8 *)ptr;

		if (!b) {
			emitz(o, "(null)");
			return f[1] ? 2 : 1;
		}
		for (int i = 0; i < 16; i++) {
			if (i == 4 || i == 6 || i == 8 || i == 10)
				emit(o, '-');
			emit(o, hex_asc[b[ord[i]] >> 4]);
			emit(o, hex_asc[b[ord[i]] & 0xf]);
		}
		return (f[1] == 'b' || f[1] == 'B' || f[1] == 'l' || f[1] == 'L') ? 2 : 1;
	}
	case 'V': {
		const struct va_format *vaf = (const struct va_format *)ptr;

		if (vaf && vaf->fmt && vaf->va) {
			va_list copy;

			va_copy(copy, *vaf->va);
			{

				char tmp[LINE_MAX_LKPI];
				int n = lkpi_vsnprintf(tmp, sizeof(tmp), vaf->fmt, copy);

				emits(o, tmp, (size_t)(n < 0 ? 0 : (n > (int)sizeof(tmp) - 1 ? (int)sizeof(tmp) - 1 : n)));
			}
			va_end(copy);
		}
		return 1;
	}
	default:
		break;
	}

	(void)ap;
	s->base = 16;
	s->flags |= F_ALT;
	put_num(o, (u64)(uintptr_t)ptr, false, s);
	return 0;
}

int lkpi_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap_in)
{
	struct out o = { buf, size, 0 };

	va_list ap;

	va_copy(ap, ap_in);
	if (!fmt)
		fmt = "(null fmt)";
	while (*fmt) {
		struct spec s = { 0, 0, -1, 10 };
		int qual = 0;
		bool sgn = false;

		if (*fmt != '%') {
			emit(&o, *fmt++);
			continue;
		}
		fmt++;
		if (*fmt == '%') {
			emit(&o, '%');
			fmt++;
			continue;
		}
		for (;; fmt++) {
			if (*fmt == '-') s.flags |= F_LEFT;
			else if (*fmt == '0') s.flags |= F_ZERO;
			else if (*fmt == '+') s.flags |= F_PLUS;
			else if (*fmt == ' ') s.flags |= F_SPACE;
			else if (*fmt == '#') s.flags |= F_ALT;
			else break;
		}
		if (*fmt == '*') {
			s.width = va_arg(ap, int);
			if (s.width < 0) {
				s.flags |= F_LEFT;
				s.width = -s.width;
			}
			fmt++;
		} else {
			while (*fmt >= '0' && *fmt <= '9')
				s.width = s.width * 10 + (*fmt++ - '0');
		}
		if (*fmt == '.') {
			fmt++;
			s.prec = 0;
			if (*fmt == '*') {
				s.prec = va_arg(ap, int);
				fmt++;
			} else {
				while (*fmt >= '0' && *fmt <= '9')
					s.prec = s.prec * 10 + (*fmt++ - '0');
			}
			if (s.prec < 0)
				s.prec = -1;
		}
		if (*fmt == 'h') {
			qual = 'h';
			fmt++;
			if (*fmt == 'h') { qual = 'H'; fmt++; }
		} else if (*fmt == 'l') {
			qual = 'l';
			fmt++;
			if (*fmt == 'l') { qual = 'q'; fmt++; }
		} else if (*fmt == 'z' || *fmt == 't' || *fmt == 'j') {
			qual = 'q';
			fmt++;
		} else if (*fmt == 'L') {
			qual = 'q';
			fmt++;
		}

		switch (*fmt) {
		case 'c': {
			char c = (char)va_arg(ap, int);
			int left = s.width > 1 ? s.width - 1 : 0;

			if (!(s.flags & F_LEFT))
				pad(&o, left, ' ');
			emit(&o, c);
			if (s.flags & F_LEFT)
				pad(&o, left, ' ');
			fmt++;
			continue;
		}
		case 's':
			put_str(&o, va_arg(ap, const char *), &s);
			fmt++;
			continue;
		case 'p': {
			const void *p = va_arg(ap, const void *);

			fmt++;
			fmt += put_pointer(&o, fmt, p, &s, &ap);
			continue;
		}
		case 'd': case 'i': sgn = true; s.base = 10; break;
		case 'u': s.base = 10; break;
		case 'o': s.base = 8; break;
		case 'x': s.base = 16; break;
		case 'X': s.base = 16; s.flags |= F_UPPER; break;
		case 'f': case 'F': case 'e': case 'E': case 'g': case 'G':

			emit(&o, '%');
			emit(&o, *fmt);
			emitz(&o, "?<no-fp>");
			fmt++;
			continue;
		case '\0':
			emit(&o, '%');
			continue;
		default:
			emit(&o, '%');
			emit(&o, *fmt);
			fmt++;
			continue;
		}
		{
			u64 v;
			bool neg = false;

			if (sgn) {
				s64 sv;

				switch (qual) {
				case 'H': sv = (signed char)va_arg(ap, int); break;
				case 'h': sv = (short)va_arg(ap, int); break;
				case 'l': sv = va_arg(ap, long); break;
				case 'q': sv = va_arg(ap, long long); break;
				default: sv = va_arg(ap, int); break;
				}
				neg = sv < 0;
				v = neg ? (u64)(-(sv + 1)) + 1 : (u64)sv;
			} else {
				switch (qual) {
				case 'H': v = (unsigned char)va_arg(ap, unsigned int); break;
				case 'h': v = (unsigned short)va_arg(ap, unsigned int); break;
				case 'l': v = va_arg(ap, unsigned long); break;
				case 'q': v = va_arg(ap, unsigned long long); break;
				default: v = va_arg(ap, unsigned int); break;
				}
			}
			put_num(&o, v, neg, &s);
		}
		fmt++;
	}
	if (size) {
		size_t at = o.len < size ? o.len : size - 1;

		buf[at] = '\0';
	}
	va_end(ap);
	return (int)o.len;
}

int lkpi_snprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = lkpi_vsnprintf(buf, size, fmt, ap);
	va_end(ap);
	return n;
}

int vscnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
	int n = lkpi_vsnprintf(buf, size, fmt, ap);

	if (size == 0)
		return 0;
	return n >= (int)size ? (int)size - 1 : n;
}

int scnprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vscnprintf(buf, size, fmt, ap);
	va_end(ap);
	return n;
}

int lkpi_sprintf(char *buf, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = lkpi_vsnprintf(buf, LINE_MAX_LKPI, fmt, ap);
	va_end(ap);
	return n;
}

int lkpi_sscanf(const char *s, const char *fmt, ...)
{

	lkpi_bug(__FILE__, __LINE__, "lkpi_sscanf has no caller in rtw89; implement it when one appears");
	(void)s;
	(void)fmt;
}

static u64 log_epoch;

static size_t stamp(char *buf, size_t size)
{
	u64 now = lkpi_host_mono_ns();
	u64 d;

	if (log_epoch == 0) {

		__atomic_compare_exchange_n(&log_epoch, &(u64){ 0 }, now, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
		if (log_epoch == 0)
			log_epoch = now;
	}
	d = now - log_epoch;

	return (size_t)lkpi_snprintf(buf, size, "[%5llu.%06llu] ", (unsigned long long)(d / 1000000000ull),
				     (unsigned long long)((d % 1000000000ull) / 1000ull));
}

static int split_level(const char **fmt)
{
	const char *f = *fmt;

	if (f[0] == '\001' && f[1]) {
		int lvl = f[1] == 'c' ? 8 : (f[1] >= '0' && f[1] <= '7' ? f[1] - '0' : 6);

		*fmt = f + 2;
		return lvl;
	}
	return 6;
}

static const char *level_tag(int lvl)
{
	static const char *tags[] = { "emerg", "alert", "crit", "err", "warn", "notice", "info", "debug" };

	return lvl >= 0 && lvl <= 7 ? tags[lvl] : "info";
}

static void line_out(int lvl, const char *devname, const char *driver, const char *fmt, va_list ap)
{
	char buf[LINE_MAX_LKPI];
	size_t n = 0;
	int body;
	bool cont = lvl == 8;

	if (!cont) {
		n = stamp(buf, sizeof(buf));
		n += (size_t)lkpi_snprintf(buf + n, sizeof(buf) - n, "%s: ", level_tag(lvl));
		if (driver && *driver)
			n += (size_t)lkpi_snprintf(buf + n, sizeof(buf) - n, "%s ", driver);
		if (devname && *devname)
			n += (size_t)lkpi_snprintf(buf + n, sizeof(buf) - n, "%s: ", devname);
	}
	if (n >= sizeof(buf) - 2)
		n = sizeof(buf) - 2;
	body = lkpi_vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
	if (body < 0)
		body = 0;
	if ((size_t)body >= sizeof(buf) - n) {

		static const char mark[] = "…<truncated>";

		n = sizeof(buf) - 1 - (sizeof(mark) - 1) - 1;
		for (size_t i = 0; i < sizeof(mark) - 1; i++)
			buf[n + i] = mark[i];
		n += sizeof(mark) - 1;
	} else {
		n += (size_t)body;
	}
	if (n == 0 || buf[n - 1] != '\n') {
		if (n < sizeof(buf) - 1)
			buf[n++] = '\n';
		else
			buf[sizeof(buf) - 2] = '\n';
	}
	lkpi_host_log(buf, n);
}

int printk(const char *fmt, ...)
{
	va_list ap;
	int lvl;

	if (!fmt)
		return 0;
	lvl = split_level(&fmt);
	va_start(ap, fmt);
	line_out(lvl, NULL, NULL, fmt, ap);
	va_end(ap);
	return 0;
}

int vprintk(const char *fmt, va_list ap)
{
	int lvl;

	if (!fmt)
		return 0;
	lvl = split_level(&fmt);
	line_out(lvl, NULL, NULL, fmt, ap);
	return 0;
}

int lkpi_dev_printk(const char *level, const struct device *dev, const char *fmt, ...)
{
	va_list ap;
	int lvl = 6;
	const char *drv = NULL;
	const char *name = NULL;

	if (level)
		lvl = split_level(&level);
	if (dev) {
		name = lkpi_dev_name(dev);
		if (dev->lkpi)
			drv = dev->lkpi->driver;
	}
	va_start(ap, fmt);
	line_out(lvl, name, drv, fmt ? fmt : "(null)", ap);
	va_end(ap);
	return 0;
}

void lkpi_warn(const char *file, int line, const char *cond, const char *fmt, ...)
{

	printk(KERN_WARNING "------------[ cut here ]------------\n");
	printk(KERN_WARNING "WARNING: %s:%d %s\n", file, line, cond ? cond : "");
	if (fmt && *fmt) {
		va_list ap;

		va_start(ap, fmt);
		line_out(4, NULL, NULL, fmt, ap);
		va_end(ap);
	}
}

void lkpi_bug(const char *file, int line, const char *cond)
{
	printk(KERN_EMERG "BUG: %s:%d %s — aborting\n", file, line, cond ? cond : "");
	lkpi_host_abort();
}

void lkpi_panic(const char *fmt, ...)
{
	char msg[LINE_MAX_LKPI];
	va_list ap;

	va_start(ap, fmt);
	lkpi_vsnprintf(msg, sizeof(msg), fmt ? fmt : "panic", ap);
	va_end(ap);
	printk(KERN_EMERG "panic: %s\n", msg);
	lkpi_host_abort();
}

#define TODO_LINE_CAP 32
static unsigned todo_seen;

void lkpi_todo(const char *func, const char *file, int line)
{
	unsigned n = __atomic_add_fetch(&todo_seen, 1, __ATOMIC_RELAXED);

	if (n < TODO_LINE_CAP)
		printk(KERN_WARNING "TODO: %s() reached an unimplemented path at %s:%d\n",
		       func ? func : "?", file, line);
	else if (n == TODO_LINE_CAP)
		printk(KERN_WARNING "TODO: %s() at %s:%d — and that is the %uth; no more TODO lines will be "
		       "printed, so any later count of %u is THIS CAP and not a measurement\n",
		       func ? func : "?", file, line, TODO_LINE_CAP, TODO_LINE_CAP);
}

unsigned lkpi_todo_count(void)
{
	return __atomic_load_n(&todo_seen, __ATOMIC_RELAXED);
}

int hex_dump_to_buffer(const void *buf, size_t len, int rowsize, int groupsize, char *lb, size_t lbl, bool ascii)
{
	const u8 *p = (const u8 *)buf;
	struct out o = { lb, lbl, 0 };
	size_t i;

	if (rowsize <= 0)
		rowsize = 16;
	if (groupsize != 1 && groupsize != 2 && groupsize != 4 && groupsize != 8)
		groupsize = 1;
	if ((size_t)rowsize < len)
		len = (size_t)rowsize;
	for (i = 0; i < len; i += (size_t)groupsize) {
		if (i)
			emit(&o, ' ');

		for (int b = groupsize - 1; b >= 0; b--) {
			if (i + (size_t)b < len) {
				emit(&o, hex_asc[p[i + b] >> 4]);
				emit(&o, hex_asc[p[i + b] & 0xf]);
			} else {
				emit(&o, ' ');
				emit(&o, ' ');
			}
		}
	}
	if (ascii) {
		emits(&o, "  ", 2);
		for (i = 0; i < len; i++)
			emit(&o, (p[i] >= 0x20 && p[i] < 0x7f) ? (char)p[i] : '.');
	}
	if (lbl) {
		size_t at = o.len < lbl ? o.len : lbl - 1;

		lb[at] = '\0';
	}
	return (int)o.len;
}

void print_hex_dump(const char *level, const char *prefix, int type, int rowsize, int groupsize, const void *buf,
		    size_t len, bool ascii)
{
	const u8 *p = (const u8 *)buf;
	size_t off = 0;

	if (rowsize <= 0)
		rowsize = 16;
	while (off < len) {
		char row[256];
		size_t n = len - off < (size_t)rowsize ? len - off : (size_t)rowsize;

		hex_dump_to_buffer(p + off, n, rowsize, groupsize, row, sizeof(row), ascii);
		switch (type) {
		case DUMP_PREFIX_ADDRESS:
			printk("%s%s%p: %s\n", level ? level : KERN_DEBUG, prefix ? prefix : "", p + off, row);
			break;
		case DUMP_PREFIX_OFFSET:
			printk("%s%s%.8zx: %s\n", level ? level : KERN_DEBUG, prefix ? prefix : "", off, row);
			break;
		default:
			printk("%s%s%s\n", level ? level : KERN_DEBUG, prefix ? prefix : "", row);
			break;
		}
		off += n;
	}
}

int hex_to_bin(unsigned char ch)
{
	if (ch >= '0' && ch <= '9')
		return ch - '0';
	if (ch >= 'a' && ch <= 'f')
		return ch - 'a' + 10;
	if (ch >= 'A' && ch <= 'F')
		return ch - 'A' + 10;
	return -1;
}

int hex2bin(u8 *dst, const char *src, size_t count)
{
	while (count--) {
		int hi = hex_to_bin((unsigned char)*src++);
		int lo = hex_to_bin((unsigned char)*src++);

		if (hi < 0 || lo < 0)
			return -EINVAL;
		*dst++ = (u8)((hi << 4) | lo);
	}
	return 0;
}

char *bin2hex(char *dst, const void *src, size_t count)
{
	const u8 *s = (const u8 *)src;

	while (count--) {
		*dst++ = hex_asc[*s >> 4];
		*dst++ = hex_asc[*s & 0xf];
		s++;
	}
	return dst;
}

static int parse_ull(const char *s, unsigned int base, unsigned long long *res, bool *neg)
{
	unsigned long long v = 0;
	bool any = false;

	if (!s || !res)
		return -EINVAL;
	while (*s == ' ' || *s == '\t' || *s == '\n')
		s++;
	*neg = false;
	if (*s == '-') { *neg = true; s++; }
	else if (*s == '+') s++;
	if (base == 0) {
		if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
		else if (s[0] == '0' && s[1]) { base = 8; s++; }
		else base = 10;
	} else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		s += 2;
	}
	for (;;) {
		int d = hex_to_bin((unsigned char)*s);

		if (d < 0 || (unsigned)d >= base)
			break;

		if (v > (U64_MAX - (unsigned long long)d) / base)
			return -ERANGE;
		v = v * base + (unsigned long long)d;
		any = true;
		s++;
	}
	if (!any)
		return -EINVAL;
	while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
		s++;
	if (*s)
		return -EINVAL;
	*res = v;
	return 0;
}

int kstrtoull(const char *s, unsigned int base, unsigned long long *res)
{
	unsigned long long v;
	bool neg;
	int rc = parse_ull(s, base, &v, &neg);

	if (rc)
		return rc;
	if (neg)
		return -EINVAL;
	*res = v;
	return 0;
}

int kstrtoll(const char *s, unsigned int base, long long *res)
{
	unsigned long long v;
	bool neg;
	int rc = parse_ull(s, base, &v, &neg);

	if (rc)
		return rc;
	if (neg ? v > (unsigned long long)S64_MAX + 1ull : v > (unsigned long long)S64_MAX)
		return -ERANGE;
	*res = neg ? -(long long)v : (long long)v;
	return 0;
}

#define KSTRTO_UNSIGNED(name, type, maxv)                                            \
	int name(const char *s, unsigned int base, type *res)                        \
	{                                                                            \
		unsigned long long v;                                                \
		int rc = kstrtoull(s, base, &v);                                     \
											     \
		if (rc)                                                              \
			return rc;                                                   \
		if (v > (unsigned long long)(maxv))                                  \
			return -ERANGE;                                              \
		*res = (type)v;                                                      \
		return 0;                                                            \
	}
#define KSTRTO_SIGNED(name, type, minv, maxv)                                        \
	int name(const char *s, unsigned int base, type *res)                        \
	{                                                                            \
		long long v;                                                         \
		int rc = kstrtoll(s, base, &v);                                      \
											     \
		if (rc)                                                              \
			return rc;                                                   \
		if (v < (long long)(minv) || v > (long long)(maxv))                   \
			return -ERANGE;                                              \
		*res = (type)v;                                                      \
		return 0;                                                            \
	}
KSTRTO_UNSIGNED(kstrtoul, unsigned long, U64_MAX)
KSTRTO_UNSIGNED(kstrtouint, unsigned int, U32_MAX)
KSTRTO_UNSIGNED(kstrtou32, u32, U32_MAX)
KSTRTO_UNSIGNED(kstrtou16, u16, U16_MAX)
KSTRTO_UNSIGNED(kstrtou8, u8, U8_MAX)
KSTRTO_SIGNED(kstrtol, long, S64_MIN, S64_MAX)
KSTRTO_SIGNED(kstrtoint, int, S32_MIN, S32_MAX)
KSTRTO_SIGNED(kstrtos32, s32, S32_MIN, S32_MAX)
KSTRTO_SIGNED(kstrtos8, s8, S8_MIN, S8_MAX)

int kstrtobool(const char *s, bool *res)
{
	if (!s || !res)
		return -EINVAL;
	switch (s[0]) {
	case 'y': case 'Y': case 't': case 'T': case '1':
		*res = true;
		return 0;
	case 'n': case 'N': case 'f': case 'F': case '0':
		*res = false;
		return 0;
	case 'o': case 'O':
		if (s[1] == 'n' || s[1] == 'N') { *res = true; return 0; }
		if (s[1] == 'f' || s[1] == 'F') { *res = false; return 0; }
		break;
	}
	return -EINVAL;
}

unsigned long simple_strtoul(const char *cp, char **endp, unsigned int base)
{
	unsigned long v = 0;

	if (base == 0) {
		if (cp[0] == '0' && (cp[1] == 'x' || cp[1] == 'X')) { base = 16; cp += 2; }
		else if (cp[0] == '0') { base = 8; cp++; }
		else base = 10;
	}
	for (;;) {
		int d = hex_to_bin((unsigned char)*cp);

		if (d < 0 || (unsigned)d >= base)
			break;
		v = v * base + (unsigned long)d;
		cp++;
	}
	if (endp)
		*endp = (char *)cp;
	return v;
}

long simple_strtol(const char *cp, char **endp, unsigned int base)
{
	if (*cp == '-')
		return -(long)simple_strtoul(cp + 1, endp, base);
	return (long)simple_strtoul(cp, endp, base);
}
