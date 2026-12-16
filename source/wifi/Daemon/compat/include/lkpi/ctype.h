/*
 * ctype.h
 * RTW89 for macOS
 *
 * ASCII character classes for <linux/ctype.h>: locale-free, like the kernel's. Included only by linux/ctype.h, so a file that
 * includes libc's <ctype.h> itself keeps libc's definitions (each name is skipped if already a macro).
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_CTYPE_H
#define LKPI_CTYPE_H

#ifndef isprint
static inline int isprint(int c) { return c >= 0x20 && c < 0x7f; }
#endif
#ifndef isascii
static inline int isascii(int c) { return (unsigned)c < 0x80u; }
#endif
#ifndef isdigit
static inline int isdigit(int c) { return c >= '0' && c <= '9'; }
#endif
#ifndef islower
static inline int islower(int c) { return c >= 'a' && c <= 'z'; }
#endif
#ifndef isupper
static inline int isupper(int c) { return c >= 'A' && c <= 'Z'; }
#endif
#ifndef isalpha
static inline int isalpha(int c) { return islower(c) || isupper(c); }
#endif
#ifndef isalnum
static inline int isalnum(int c) { return isalpha(c) || isdigit(c); }
#endif
#ifndef isxdigit
static inline int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
#endif
#ifndef isspace
static inline int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
#endif
#ifndef tolower
static inline int tolower(int c) { return isupper(c) ? c + ('a' - 'A') : c; }
#endif
#ifndef toupper
static inline int toupper(int c) { return islower(c) ? c - ('a' - 'A') : c; }
#endif

#endif
