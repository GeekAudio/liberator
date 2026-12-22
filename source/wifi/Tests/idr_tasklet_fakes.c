/*
 * idr_tasklet_fakes.c
 * RTW89 for macOS
 *
 * System-header half of idr_tasklet_selftest.c: the compat headers cannot share a file with libc's.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdio.h>
#include <stdlib.h>

void *fake_calloc(unsigned long n) { return calloc(1, n); }
void *fake_realloc(void *p, unsigned long n) { return realloc(p, n); }
void fake_free(void *p) { free(p); }
void say(const char *s) { puts(s); }
void say_n(const char *s, int n, int f) { printf("%s %d checks, %d failed\n", s, n, f); }

#include <unistd.h>
void nap_ms(int ms) { usleep((useconds_t)ms * 1000); }

void *fake_aligned(unsigned long n) { void *p = 0; return posix_memalign(&p, 4096, n) ? 0 : p; }
