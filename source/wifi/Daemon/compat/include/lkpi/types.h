/*
 * types.h
 * RTW89 for macOS
 *
 * Base types of the userspace LinuxKPI layer that rtw89 compiles against unmodified.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_TYPES_H
#define LKPI_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <limits.h>
#include <stdarg.h>
#include <sys/types.h>
#include <sys/cdefs.h>

typedef uint8_t u8, __u8;
typedef int8_t s8, __s8;
typedef uint16_t u16, __u16;
typedef int16_t s16, __s16;
typedef uint32_t u32, __u32;
typedef int32_t s32, __s32;
typedef uint64_t u64, __u64;
typedef int64_t s64, __s64;

typedef uint16_t __le16, __be16, __sum16;
typedef uint32_t __le32, __be32, __wsum;
typedef uint64_t __le64, __be64;
typedef uint64_t dma_addr_t, phys_addr_t, resource_size_t;
typedef unsigned int gfp_t;
typedef long long loff_t;
typedef int64_t time64_t, ktime_t;
typedef unsigned long kernel_ulong_t;
typedef unsigned int fmode_t;
typedef unsigned short umode_t;
typedef int __bitwise_int;

#define __iomem
#define __force
#define __user
#define __kernel
#define __rcu
#define __percpu
#define __bitwise
#define __private
#define __acquires(x)
#define __releases(x)
#define __must_hold(x)
#define __cond_acquires(x)
#define __init
#define __exit
#define __initdata
#define __ro_after_init
#define __read_mostly
#define __cacheline_aligned __attribute__((__aligned__(64)))
#define ____cacheline_aligned __cacheline_aligned
#define __must_check __attribute__((__warn_unused_result__))
#define __maybe_unused __attribute__((__unused__))
#define __always_unused __attribute__((__unused__))
#define __always_inline inline __attribute__((__always_inline__))
#define noinline __attribute__((__noinline__))
#define __noreturn __attribute__((__noreturn__))
#define __cold __attribute__((__cold__))
#define __hot __attribute__((__hot__))
#define __printf(a, b) __attribute__((__format__(__printf__, a, b)))
#define __nonstring

#undef __counted_by
#undef __sized_by
#define __counted_by(m)
#define __counted_by_le(m)
#define __sized_by(m)
#define __no_randomize_layout
#define __randomize_layout
#define __designated_init
#define __flatten
#define __pure_fn __attribute__((__pure__))
#ifndef __packed
#define __packed __attribute__((__packed__))
#endif
#ifndef __aligned
#define __aligned(x) __attribute__((__aligned__(x)))
#endif
#ifndef __weak
#define __weak __attribute__((__weak__))
#endif
#ifndef __used
#define __used __attribute__((__used__))
#endif
#define fallthrough __attribute__((__fallthrough__))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define barrier() __asm__ __volatile__("" ::: "memory")
#define __stringify_1(x...) #x
#define __stringify(x...) __stringify_1(x)
#define __same_type(a, b) __builtin_types_compatible_p(__typeof__(a), __typeof__(b))
#define __is_constexpr(x) __builtin_constant_p(x)
#define __UNIQUE_ID(p) __PASTE(__PASTE(__lkpi_uid_, p), __COUNTER__)
#define ___PASTE(a, b) a##b
#define __PASTE(a, b) ___PASTE(a, b)
#define __CONCAT_LKPI(a, b) a##b

#define __lkpi_arg_placeholder_1 0,
#define __lkpi_second(ignored, val, ...) val
#define __lkpi_defined3(junk) __lkpi_second(junk 1, 0, 0)
#define __lkpi_defined2(val) __lkpi_defined3(__lkpi_arg_placeholder_##val)
#define __lkpi_defined(x) __lkpi_defined2(x)
#define IS_BUILTIN(option) __lkpi_defined(option)
#define IS_MODULE(option) __lkpi_defined(option##_MODULE)
#define IS_ENABLED(option) (IS_BUILTIN(option) || IS_MODULE(option))
#define IS_REACHABLE(option) IS_ENABLED(option)

#define __lkpi_static_assert(expr, msg, ...) _Static_assert(expr, msg)
#define static_assert(expr, ...) __lkpi_static_assert(expr, ##__VA_ARGS__, #expr)
#define BUILD_BUG_ON(cond) ((void)sizeof(char[1 - 2 * !!(cond)]))
#define BUILD_BUG_ON_MSG(cond, msg) BUILD_BUG_ON(cond)
#define BUILD_BUG_ON_ZERO(e) ((int)(sizeof(struct { int : (-!!(e)); })))
#define BUILD_BUG() do { } while (0)
#define __must_be_array(a) BUILD_BUG_ON_ZERO(__same_type((a), &(a)[0]))

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]) + __must_be_array(a))
#define container_of(ptr, type, member) ((type *)(void *)((char *)(ptr) - offsetof(type, member)))
#define container_of_const(ptr, type, member) container_of(ptr, type, member)
#define sizeof_field(t, m) sizeof(((t *)0)->m)
#define typeof_member(t, m) __typeof__(((t *)0)->m)
#define offsetofend(t, m) (offsetof(t, m) + sizeof_field(t, m))
#define struct_size(p, member, n) (sizeof(*(p)) + sizeof(*(p)->member) * (size_t)(n))
#define struct_size_t(type, member, n) (sizeof(type) + sizeof(((type *)0)->member[0]) * (size_t)(n))
#define flex_array_size(p, member, n) (sizeof(*(p)->member) * (size_t)(n))
#define array_size(a, b) ((size_t)(a) * (size_t)(b))
#define size_add(a, b) ((size_t)(a) + (size_t)(b))
#define size_mul(a, b) ((size_t)(a) * (size_t)(b))
#define check_add_overflow(a, b, d) __builtin_add_overflow(a, b, d)
#define check_sub_overflow(a, b, d) __builtin_sub_overflow(a, b, d)
#define check_mul_overflow(a, b, d) __builtin_mul_overflow(a, b, d)
#define DECLARE_FLEX_ARRAY(type, name) struct { struct { } __empty_##name; type name[]; }
#define __struct_group(tag, name, attrs, members...) \
	union { struct { members } attrs; struct tag { members } attrs name; } attrs
#define struct_group(name, members...) __struct_group( , name, , members)
#define struct_group_attr(name, attrs, members...) __struct_group( , name, attrs, members)
#define struct_group_tagged(tag, name, members...) __struct_group(tag, name, , members)

#define min(a, b) ({ __typeof__(a) _mn_a = (a); __typeof__(b) _mn_b = (b); _mn_a < _mn_b ? _mn_a : _mn_b; })
#define max(a, b) ({ __typeof__(a) _mx_a = (a); __typeof__(b) _mx_b = (b); _mx_a > _mx_b ? _mx_a : _mx_b; })
#define min3(a, b, c) min(min(a, b), c)
#define max3(a, b, c) max(max(a, b), c)
#define min_t(t, a, b) ({ t _mnt_a = (a); t _mnt_b = (b); _mnt_a < _mnt_b ? _mnt_a : _mnt_b; })
#define max_t(t, a, b) ({ t _mxt_a = (a); t _mxt_b = (b); _mxt_a > _mxt_b ? _mxt_a : _mxt_b; })
#define umin(a, b) min_t(unsigned long long, a, b)
#define umax(a, b) max_t(unsigned long long, a, b)
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define clamp_t(t, v, lo, hi) min_t(t, max_t(t, v, lo), hi)
#define clamp_val(v, lo, hi) clamp_t(__typeof__(v), v, lo, hi)
#define min_not_zero(a, b) ({ __typeof__(a) _mz_a = (a); __typeof__(b) _mz_b = (b); \
	_mz_a == 0 ? _mz_b : (_mz_b == 0 ? _mz_a : min(_mz_a, _mz_b)); })
#define swap(a, b) do { __typeof__(a) _sw_t = (a); (a) = (b); (b) = _sw_t; } while (0)
#define abs(x) ({ __typeof__(x) _ab_x = (x); _ab_x < 0 ? -_ab_x : _ab_x; })
#define abs_diff(a, b) ({ __typeof__(a) _ad_a = (a); __typeof__(b) _ad_b = (b); \
	_ad_a > _ad_b ? _ad_a - _ad_b : _ad_b - _ad_a; })
#define in_range(v, start, len) ((v) >= (start) && (v) < (start) + (len))

#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define DIV_ROUND_UP_ULL(n, d) DIV_ROUND_UP((unsigned long long)(n), (d))
#define DIV_ROUND_CLOSEST(x, d) ({ __typeof__(x) _dc_x = (x); __typeof__(d) _dc_d = (d); \
	(((__typeof__(x))-1) > 0 || ((__typeof__(d))-1) > 0 || ((_dc_x > 0) == (_dc_d > 0))) ? \
	((_dc_x + (_dc_d / 2)) / _dc_d) : ((_dc_x - (_dc_d / 2)) / _dc_d); })
#define DIV_ROUND_CLOSEST_ULL(x, d) (((unsigned long long)(x) + (d) / 2) / (d))
#define DIV_ROUND_DOWN_ULL(x, d) ((unsigned long long)(x) / (d))
#define div_u64(n, d) ((u64)(n) / (u32)(d))
#define div_s64(n, d) ((s64)(n) / (s32)(d))
#define div64_u64(n, d) ((u64)(n) / (u64)(d))
#define div64_s64(n, d) ((s64)(n) / (s64)(d))
static inline u64 div_u64_rem(u64 n, u32 d, u32 *rem) { *rem = (u32)(n % d); return n / d; }
#define do_div(n, base) ({ u32 _dd_b = (base); u32 _dd_r = (u32)((u64)(n) % _dd_b); (n) = (u64)(n) / _dd_b; _dd_r; })
#define mult_frac(x, n, d) ({ __typeof__(x) _mf_q = (x) / (d); __typeof__(x) _mf_r = (x) % (d); \
	(_mf_q * (n)) + ((_mf_r * (n)) / (d)); })
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
static inline u64 roundup_u64(u64 x, u32 y) { return ((x + y - 1) / y) * y; }
#define rounddown(x, y) ((x) - ((x) % (y)))
#define __round_mask(x, y) ((__typeof__(x))((y) - 1))
#define round_up(x, y) ((((x) - 1) | __round_mask(x, y)) + 1)
#define round_down(x, y) ((x) & ~__round_mask(x, y))
#define ALIGN(x, a) (((x) + ((__typeof__(x))(a) - 1)) & ~((__typeof__(x))(a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((__typeof__(x))(a) - 1))
#define PTR_ALIGN(p, a) ((__typeof__(p))ALIGN((unsigned long)(p), (a)))
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define upper_32_bits(n) ((u32)(((u64)(n) >> 16) >> 16))
#define lower_32_bits(n) ((u32)((n) & 0xffffffff))
#define upper_16_bits(n) ((u16)((n) >> 16))
#define lower_16_bits(n) ((u16)((n) & 0xffff))
#define U8_MAX ((u8)~0U)
#define S8_MAX ((s8)(U8_MAX >> 1))
#define S8_MIN ((s8)(-S8_MAX - 1))
#define U16_MAX ((u16)~0U)
#define S16_MAX ((s16)(U16_MAX >> 1))
#define S16_MIN ((s16)(-S16_MAX - 1))
#define U32_MAX ((u32)~0U)
#define S32_MAX ((s32)(U32_MAX >> 1))
#define S32_MIN ((s32)(-S32_MAX - 1))
#define U64_MAX ((u64)~0ULL)
#define S64_MAX ((s64)(U64_MAX >> 1))
#define S64_MIN ((s64)(-S64_MAX - 1))
#define SIZE_MAX_LKPI ((size_t)~(size_t)0)

#define READ_ONCE(x) (*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v) do { *(volatile __typeof__(x) *)&(x) = (v); } while (0)
#define data_race(expr) (expr)
#define ACCESS_PRIVATE(p, m) ((p)->m)

#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL << PAGE_SHIFT)
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define PAGE_ALIGN(x) ALIGN(x, PAGE_SIZE)
#define SZ_1K 0x400
#define SZ_2K 0x800
#define SZ_4K 0x1000
#define SZ_8K 0x2000
#define SZ_16K 0x4000
#define SZ_32K 0x8000
#define SZ_64K 0x10000
#define SZ_128K 0x20000
#define SZ_256K 0x40000
#define SZ_512K 0x80000
#define SZ_1M 0x100000
#define SZ_2M 0x200000
#define SZ_4M 0x400000

#define THIS_MODULE ((struct module *)0)
#define KBUILD_MODNAME "rtw89"
#define NUMA_NO_NODE (-1)
#define SMP_CACHE_BYTES 64
#define L1_CACHE_BYTES SMP_CACHE_BYTES
#define L1_CACHE_ALIGN(x) ALIGN((x), L1_CACHE_BYTES)
#define L1_CACHE_BYTES 64

#define typecheck(type, x) ({ type __tc_a; __typeof__(x) __tc_b; (void)(&__tc_a == &__tc_b); 1; })

#endif
