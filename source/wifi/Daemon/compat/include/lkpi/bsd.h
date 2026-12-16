/*
 * bsd.h
 * RTW89 for macOS
 *
 * The FreeBSD kernel idioms the vendored 802.11 headers use (they are FreeBSD's LinuxKPI headers, kept.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_BSD_H
#define LKPI_BSD_H
#include <lkpi/types.h>
#include <lkpi/printk.h>

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "lkpi/bsd.h: the byte-order helpers below assume a little-endian (x86_64) host"
#endif

#define nitems(x) (sizeof((x)) / sizeof((x)[0]))

#define CACHE_LINE_SIZE 64
#define CTASSERT(x) _Static_assert((x), "compile-time assertion failed: " #x)

#define KASSERT(exp, msg) do { if (unlikely(!(exp))) lkpi_warn(__FILE__, __LINE__, #exp, NULL); } while (0)
#define MPASS(exp) KASSERT((exp), ("MPASS"))

void lkpi_todo(const char *func, const char *file, int line);
#define TODO(...) lkpi_todo(__func__, __FILE__, __LINE__)
#define IMPROVE(...) do { } while (0)

void lkpi_panic(const char *fmt, ...) __printf(1, 2) __noreturn;
#define panic lkpi_panic

#define printf printk

#define htole16(x) ((uint16_t)(x))
#define htole32(x) ((uint32_t)(x))
#define htole64(x) ((uint64_t)(x))
#define le16toh(x) ((uint16_t)(x))
#define le32toh(x) ((uint32_t)(x))
#define le64toh(x) ((uint64_t)(x))
#define htobe16(x) __builtin_bswap16((uint16_t)(x))
#define htobe32(x) __builtin_bswap32((uint32_t)(x))
#define htobe64(x) __builtin_bswap64((uint64_t)(x))
#define be16toh(x) __builtin_bswap16((uint16_t)(x))
#define be32toh(x) __builtin_bswap32((uint32_t)(x))
#define be64toh(x) __builtin_bswap64((uint64_t)(x))

#endif
