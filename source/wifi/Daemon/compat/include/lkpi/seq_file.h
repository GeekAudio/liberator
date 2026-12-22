/*
 * seq_file.h
 * RTW89 for macOS
 *
 * debugfs has no file system in the daemon, so seq_file output goes nowhere: the calls exist so debugfs code compiles and runs.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_SEQ_FILE_H
#define LKPI_SEQ_FILE_H
#include <lkpi/lkpi.h>

struct seq_file {
	void *private;
};

static inline void seq_printf(struct seq_file *m, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static inline void seq_printf(struct seq_file *m, const char *fmt, ...) { (void)m; (void)fmt; }
static inline void seq_puts(struct seq_file *m, const char *s) { (void)m; (void)s; }
static inline void seq_putc(struct seq_file *m, char c) { (void)m; (void)c; }
static inline void seq_write(struct seq_file *m, const void *d, unsigned long n) { (void)m; (void)d; (void)n; }
static inline void seq_hex_dump(struct seq_file *m, const char *prefix, int rowtype, int rowsize, int groupsize, const void *buf,
				unsigned long len, bool ascii)
{
	(void)m; (void)prefix; (void)rowtype; (void)rowsize; (void)groupsize; (void)buf; (void)len; (void)ascii;
}
#endif
