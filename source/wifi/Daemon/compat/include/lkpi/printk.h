/*
 * printk.h
 * RTW89 for macOS
 *
 * printk and related macros, WARN/BUG, the kernel snprintf, kstrto* and hex helpers.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_PRINTK_H
#define LKPI_PRINTK_H
#include <lkpi/types.h>

#define KERN_SOH "\001"
#define KERN_EMERG KERN_SOH "0"
#define KERN_ALERT KERN_SOH "1"
#define KERN_CRIT KERN_SOH "2"
#define KERN_ERR KERN_SOH "3"
#define KERN_WARNING KERN_SOH "4"
#define KERN_NOTICE KERN_SOH "5"
#define KERN_INFO KERN_SOH "6"
#define KERN_DEBUG KERN_SOH "7"
#define KERN_CONT KERN_SOH "c"
#define KERN_DEFAULT ""
int printk(const char *fmt, ...) __printf(1, 2);
int vprintk(const char *fmt, va_list ap) __printf(1, 0);

struct va_format { const char *fmt; va_list *va; };
int lkpi_snprintf(char *buf, size_t size, const char *fmt, ...) __printf(3, 4);
int lkpi_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) __printf(3, 0);
int scnprintf(char *buf, size_t size, const char *fmt, ...) __printf(3, 4);
int vscnprintf(char *buf, size_t size, const char *fmt, va_list ap) __printf(3, 0);
int lkpi_sprintf(char *buf, const char *fmt, ...) __printf(2, 3);
int lkpi_sscanf(const char *s, const char *fmt, ...);
#define snprintf lkpi_snprintf
#define vsnprintf lkpi_vsnprintf
#define sprintf lkpi_sprintf
#define sscanf lkpi_sscanf
#define sysfs_emit(buf, fmt, ...) scnprintf((buf), PAGE_SIZE, fmt, ##__VA_ARGS__)

#define pr_fmt(fmt) fmt
#define pr_emerg(fmt, ...) printk(KERN_EMERG pr_fmt(fmt), ##__VA_ARGS__)
#define pr_alert(fmt, ...) printk(KERN_ALERT pr_fmt(fmt), ##__VA_ARGS__)
#define pr_crit(fmt, ...) printk(KERN_CRIT pr_fmt(fmt), ##__VA_ARGS__)
#define pr_err(fmt, ...) printk(KERN_ERR pr_fmt(fmt), ##__VA_ARGS__)
#define pr_warn(fmt, ...) printk(KERN_WARNING pr_fmt(fmt), ##__VA_ARGS__)
#define pr_warning pr_warn
#define pr_notice(fmt, ...) printk(KERN_NOTICE pr_fmt(fmt), ##__VA_ARGS__)
#define pr_info(fmt, ...) printk(KERN_INFO pr_fmt(fmt), ##__VA_ARGS__)
#define pr_cont(fmt, ...) printk(KERN_CONT fmt, ##__VA_ARGS__)
#define pr_debug(fmt, ...) printk(KERN_DEBUG pr_fmt(fmt), ##__VA_ARGS__)
#define pr_devel pr_debug
#define pr_err_once pr_err
#define pr_warn_once pr_warn
#define pr_info_once pr_info
#define pr_err_ratelimited pr_err
#define pr_warn_ratelimited pr_warn
#define pr_info_ratelimited pr_info
#define pr_debug_ratelimited pr_debug
#define printk_once printk
#define printk_ratelimit() 1
#define net_ratelimit() 1
#define no_printk(fmt, ...) ({ if (0) printk(fmt, ##__VA_ARGS__); 0; })

struct device;
const char *lkpi_dev_name(const struct device *dev);
int lkpi_dev_printk(const char *level, const struct device *dev, const char *fmt, ...) __printf(3, 4);
#define dev_printk(level, dev, fmt, ...) lkpi_dev_printk(level, (dev), fmt, ##__VA_ARGS__)
#define dev_emerg(dev, fmt, ...) lkpi_dev_printk(KERN_EMERG, (dev), fmt, ##__VA_ARGS__)
#define dev_crit(dev, fmt, ...) lkpi_dev_printk(KERN_CRIT, (dev), fmt, ##__VA_ARGS__)
#define dev_alert(dev, fmt, ...) lkpi_dev_printk(KERN_ALERT, (dev), fmt, ##__VA_ARGS__)
#define dev_err(dev, fmt, ...) lkpi_dev_printk(KERN_ERR, (dev), fmt, ##__VA_ARGS__)
#define dev_warn(dev, fmt, ...) lkpi_dev_printk(KERN_WARNING, (dev), fmt, ##__VA_ARGS__)
#define dev_notice(dev, fmt, ...) lkpi_dev_printk(KERN_NOTICE, (dev), fmt, ##__VA_ARGS__)
#define dev_info(dev, fmt, ...) lkpi_dev_printk(KERN_INFO, (dev), fmt, ##__VA_ARGS__)
#define dev_dbg(dev, fmt, ...) lkpi_dev_printk(KERN_DEBUG, (dev), fmt, ##__VA_ARGS__)
#define dev_vdbg dev_dbg
#define dev_err_once dev_err
#define dev_warn_once dev_warn
#define dev_info_once dev_info
#define dev_dbg_once dev_dbg
#define dev_err_ratelimited dev_err
#define dev_warn_ratelimited dev_warn
#define dev_info_ratelimited dev_info
#define dev_dbg_ratelimited dev_dbg
#define dev_err_probe(dev, err, fmt, ...) ({ int _dep_e = (err); dev_err((dev), fmt, ##__VA_ARGS__); _dep_e; })

void lkpi_warn(const char *file, int line, const char *cond, const char *fmt, ...);
void lkpi_bug(const char *file, int line, const char *cond) __noreturn;
#define WARN(cond, fmt...) ({ int _w_c = !!(cond); if (unlikely(_w_c)) lkpi_warn(__FILE__, __LINE__, #cond, fmt); unlikely(_w_c); })
#define WARN_ON(cond) ({ int _wo_c = !!(cond); if (unlikely(_wo_c)) lkpi_warn(__FILE__, __LINE__, #cond, NULL); unlikely(_wo_c); })
#define WARN_ONCE(cond, fmt...) ({ static bool _wn_d; int _wn_c = !!(cond); \
	if (unlikely(_wn_c) && !_wn_d) { _wn_d = true; lkpi_warn(__FILE__, __LINE__, #cond, fmt); } unlikely(_wn_c); })
#define WARN_ON_ONCE(cond) ({ static bool _woo_d; int _woo_c = !!(cond); \
	if (unlikely(_woo_c) && !_woo_d) { _woo_d = true; lkpi_warn(__FILE__, __LINE__, #cond, NULL); } unlikely(_woo_c); })
#define BUG() lkpi_bug(__FILE__, __LINE__, "BUG")
#define BUG_ON(cond) do { if (unlikely(cond)) lkpi_bug(__FILE__, __LINE__, #cond); } while (0)
#define dump_stack() do { } while (0)

enum { DUMP_PREFIX_NONE, DUMP_PREFIX_ADDRESS, DUMP_PREFIX_OFFSET };
void print_hex_dump(const char *level, const char *prefix, int type, int rowsize, int groupsize, const void *buf,
		    size_t len, bool ascii);
#define print_hex_dump_bytes(p, t, b, l) print_hex_dump(KERN_DEBUG, p, t, 16, 1, b, l, true)
#define print_hex_dump_debug print_hex_dump
int hex_dump_to_buffer(const void *buf, size_t len, int rowsize, int groupsize, char *lb, size_t lbl, bool ascii);

extern const char hex_asc[];
#define hex_asc_lo(x) hex_asc[((x) & 0x0f)]
#define hex_asc_hi(x) hex_asc[((x) & 0xf0) >> 4]
static inline char *hex_byte_pack(char *b, u8 v) { *b++ = hex_asc_hi(v); *b++ = hex_asc_lo(v); return b; }
int hex_to_bin(unsigned char ch);
int hex2bin(u8 *dst, const char *src, size_t count);
char *bin2hex(char *dst, const void *src, size_t count);

int kstrtoint(const char *s, unsigned int base, int *res);
int kstrtouint(const char *s, unsigned int base, unsigned int *res);
int kstrtol(const char *s, unsigned int base, long *res);
int kstrtoul(const char *s, unsigned int base, unsigned long *res);
int kstrtoll(const char *s, unsigned int base, long long *res);
int kstrtoull(const char *s, unsigned int base, unsigned long long *res);
int kstrtou8(const char *s, unsigned int base, u8 *res);
int kstrtos8(const char *s, unsigned int base, s8 *res);
int kstrtou16(const char *s, unsigned int base, u16 *res);
int kstrtou32(const char *s, unsigned int base, u32 *res);
int kstrtos32(const char *s, unsigned int base, s32 *res);
int kstrtobool(const char *s, bool *res);
unsigned long simple_strtoul(const char *cp, char **endp, unsigned int base);
long simple_strtol(const char *cp, char **endp, unsigned int base);
#endif
