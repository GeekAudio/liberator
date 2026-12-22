/*
 * lkpi_bits.c
 * RTW89 for macOS
 *
 * The out-of-line bitmap search and set operations.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>

#define WORD(b) ((b) / BITS_PER_LONG)
#define OFFS(b) ((b) % BITS_PER_LONG)

unsigned long find_next_bit(const unsigned long *a, unsigned long size, unsigned long off)
{
	unsigned long w;

	if (off >= size)
		return size;
	w = a[WORD(off)] & (~0UL << OFFS(off));
	for (;;) {
		unsigned long base = off & ~(unsigned long)(BITS_PER_LONG - 1);

		if (w) {
			unsigned long bit = base + (unsigned long)__builtin_ctzl(w);

			return bit < size ? bit : size;
		}
		base += BITS_PER_LONG;
		if (base >= size)
			return size;
		off = base;
		w = a[WORD(off)];
	}
}

unsigned long find_next_zero_bit(const unsigned long *a, unsigned long size, unsigned long off)
{
	unsigned long w;

	if (off >= size)
		return size;
	w = ~a[WORD(off)] & (~0UL << OFFS(off));
	for (;;) {
		unsigned long base = off & ~(unsigned long)(BITS_PER_LONG - 1);

		if (w) {
			unsigned long bit = base + (unsigned long)__builtin_ctzl(w);

			return bit < size ? bit : size;
		}
		base += BITS_PER_LONG;
		if (base >= size)
			return size;
		off = base;
		w = ~a[WORD(off)];
	}
}

unsigned long find_last_bit(const unsigned long *a, unsigned long size)
{
	unsigned long words, i;

	if (size == 0)
		return 0;
	words = BITS_TO_LONGS(size);
	for (i = words; i > 0; i--) {
		unsigned long w = a[i - 1];

		if (i == words && (size % BITS_PER_LONG))
			w &= BITMAP_LAST_WORD_MASK(size);
		if (w)
			return (i - 1) * BITS_PER_LONG + (BITS_PER_LONG - 1 - (unsigned long)__builtin_clzl(w));
	}
	return size;
}

unsigned int bitmap_weight(const unsigned long *s, unsigned int n)
{
	unsigned int words = (unsigned int)BITS_TO_LONGS(n), r = 0;

	for (unsigned int i = 0; i < words; i++) {
		unsigned long w = s[i];

		if (i == words - 1 && (n % BITS_PER_LONG))
			w &= BITMAP_LAST_WORD_MASK(n);
		r += (unsigned int)__builtin_popcountl(w);
	}
	return r;
}

bool bitmap_empty(const unsigned long *s, unsigned int n)
{
	return bitmap_weight(s, n) == 0;
}

bool bitmap_full(const unsigned long *s, unsigned int n)
{
	return bitmap_weight(s, n) == n;
}

bool bitmap_equal(const unsigned long *a, const unsigned long *b, unsigned int n)
{
	unsigned int words = (unsigned int)BITS_TO_LONGS(n);

	for (unsigned int i = 0; i < words; i++) {
		unsigned long x = a[i], y = b[i];

		if (i == words - 1 && (n % BITS_PER_LONG)) {
			x &= BITMAP_LAST_WORD_MASK(n);
			y &= BITMAP_LAST_WORD_MASK(n);
		}
		if (x != y)
			return false;
	}
	return true;
}

bool bitmap_and(unsigned long *d, const unsigned long *a, const unsigned long *b, unsigned int n)
{
	unsigned int words = (unsigned int)BITS_TO_LONGS(n);
	unsigned long acc = 0;

	for (unsigned int i = 0; i < words; i++) {
		unsigned long v = a[i] & b[i];

		if (i == words - 1 && (n % BITS_PER_LONG))
			v &= BITMAP_LAST_WORD_MASK(n);
		d[i] = v;
		acc |= v;
	}
	return acc != 0;
}

void bitmap_or(unsigned long *d, const unsigned long *a, const unsigned long *b, unsigned int n)
{
	unsigned int words = (unsigned int)BITS_TO_LONGS(n);

	for (unsigned int i = 0; i < words; i++)
		d[i] = a[i] | b[i];
}

bool bitmap_andnot(unsigned long *d, const unsigned long *a, const unsigned long *b, unsigned int n)
{
	unsigned int words = (unsigned int)BITS_TO_LONGS(n);
	unsigned long acc = 0;

	for (unsigned int i = 0; i < words; i++) {
		unsigned long v = a[i] & ~b[i];

		if (i == words - 1 && (n % BITS_PER_LONG))
			v &= BITMAP_LAST_WORD_MASK(n);
		d[i] = v;
		acc |= v;
	}
	return acc != 0;
}

bool bitmap_intersects(const unsigned long *a, const unsigned long *b, unsigned int n)
{
	unsigned int words = (unsigned int)BITS_TO_LONGS(n);

	for (unsigned int i = 0; i < words; i++) {
		unsigned long v = a[i] & b[i];

		if (i == words - 1 && (n % BITS_PER_LONG))
			v &= BITMAP_LAST_WORD_MASK(n);
		if (v)
			return true;
	}
	return false;
}

void bitmap_set(unsigned long *d, unsigned int start, unsigned int len)
{

	for (unsigned int b = start; b < start + len; b++)
		d[WORD(b)] |= 1UL << OFFS(b);
}

void bitmap_clear(unsigned long *d, unsigned int start, unsigned int len)
{
	for (unsigned int b = start; b < start + len; b++)
		d[WORD(b)] &= ~(1UL << OFFS(b));
}

void bitmap_from_arr32(unsigned long *d, const u32 *s, unsigned int n)
{
	unsigned int words = (unsigned int)BITS_TO_LONGS(n);
	unsigned int n32 = (n + 31) / 32;

	for (unsigned int i = 0; i < words; i++) {
		unsigned long v = 0;

		if (i * 2 < n32)
			v |= (unsigned long)s[i * 2];
		if (i * 2 + 1 < n32)
			v |= (unsigned long)s[i * 2 + 1] << 32;
		d[i] = v;
	}
	if (n % BITS_PER_LONG)
		d[words - 1] &= BITMAP_LAST_WORD_MASK(n);
}

void bitmap_to_arr32(u32 *d, const unsigned long *s, unsigned int n)
{
	unsigned int n32 = (n + 31) / 32;

	for (unsigned int i = 0; i < n32; i++)
		d[i] = (u32)(s[i / 2] >> ((i & 1) ? 32 : 0));

	if (n32 && (n % 32))
		d[n32 - 1] &= (u32)((1ull << (n % 32)) - 1);
}
