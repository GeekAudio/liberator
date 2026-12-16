/*
 * bits.h
 * RTW89 for macOS
 *
 * BIT/GENMASK, bitfield.h (FIELD_*, *_get_bits), bitops and bitmaps, byte order, unaligned access.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_BITS_H
#define LKPI_BITS_H
#include <lkpi/types.h>

#define BITS_PER_BYTE 8
#define BITS_PER_LONG 64
#define BITS_PER_LONG_LONG 64
#define BITS_PER_TYPE(t) (sizeof(t) * BITS_PER_BYTE)
#define BIT(n) (1UL << (n))
#define BIT_ULL(n) (1ULL << (n))
#define BIT_U8(n) ((u8)BIT(n))
#define BIT_U16(n) ((u16)BIT(n))
#define BIT_U32(n) ((u32)BIT(n))
#define BIT_U64(n) ((u64)BIT_ULL(n))
#define BIT_MASK(n) (1UL << ((n) % BITS_PER_LONG))
#define BIT_WORD(n) ((n) / BITS_PER_LONG)
#define BITS_TO_LONGS(n) DIV_ROUND_UP(n, BITS_PER_LONG)
#define BITS_TO_BYTES(n) DIV_ROUND_UP(n, BITS_PER_BYTE)
#define BITS_TO_U32(n) DIV_ROUND_UP(n, 32)

#define GENMASK(h, l) ((~0UL << (l)) & (~0UL >> (BITS_PER_LONG - 1 - (h))))
#define GENMASK_ULL(h, l) ((~0ULL << (l)) & (~0ULL >> (63 - (h))))
#define GENMASK_U8(h, l) ((u8)GENMASK(h, l))
#define GENMASK_U16(h, l) ((u16)GENMASK(h, l))
#define GENMASK_U32(h, l) ((u32)GENMASK(h, l))
#define GENMASK_U64(h, l) ((u64)GENMASK_ULL(h, l))

#define __bf_shf(x) (__builtin_ffsll(x) - 1)
#define FIELD_MAX(mask) ((__typeof__(mask))((mask) >> __bf_shf(mask)))
#define FIELD_FIT(mask, val) (!((((__typeof__(mask))(val)) << __bf_shf(mask)) & ~(mask)))
#define FIELD_PREP(mask, val) (((__typeof__(mask))(val) << __bf_shf(mask)) & (mask))
#define FIELD_PREP_CONST(mask, val) FIELD_PREP(mask, val)
#define FIELD_GET(mask, reg) ((__typeof__(mask))(((reg) & (mask)) >> __bf_shf(mask)))
#define FIELD_MODIFY(mask, regp, val) do { *(regp) = (*(regp) & ~(mask)) | FIELD_PREP(mask, val); } while (0)

#define field_prep(mask, val) ((((u64)(val)) << __bf_shf(mask)) & (mask))
#define field_get(mask, reg) (((reg) & (mask)) >> __bf_shf(mask))

#define __LKPI_BF_FUNCS(type, from, to)                                                                              \
	static inline type type##_encode_bits(u64 v, u64 field)                                                    \
	{ return to((type)((v << __bf_shf(field)) & field)); }                                                     \
	static inline type type##_replace_bits(type old, u64 val, u64 field)                                       \
	{ return (old & ~to((type)field)) | type##_encode_bits(val, field); }                                      \
	static inline void type##p_replace_bits(type *p, u64 val, u64 field)                                       \
	{ *p = (*p & ~to((type)field)) | type##_encode_bits(val, field); }                                         \
	static inline type type##_get_bits(type v, u64 field)                                                      \
	{ return (type)((from(v) & field) >> __bf_shf(field)); }
#define __lkpi_id(x) (x)
__LKPI_BF_FUNCS(u8, __lkpi_id, __lkpi_id)
__LKPI_BF_FUNCS(u16, __lkpi_id, __lkpi_id)
__LKPI_BF_FUNCS(u32, __lkpi_id, __lkpi_id)
__LKPI_BF_FUNCS(u64, __lkpi_id, __lkpi_id)

__LKPI_BF_FUNCS(__le16, __lkpi_id, __lkpi_id)
__LKPI_BF_FUNCS(__le32, __lkpi_id, __lkpi_id)
__LKPI_BF_FUNCS(__le64, __lkpi_id, __lkpi_id)
#define le16_encode_bits __le16_encode_bits
#define le16_replace_bits __le16_replace_bits
#define le16p_replace_bits __le16p_replace_bits
#define le16_get_bits __le16_get_bits
#define le32_encode_bits __le32_encode_bits
#define le32_replace_bits __le32_replace_bits
#define le32p_replace_bits __le32p_replace_bits
#define le32_get_bits __le32_get_bits
#define le64_encode_bits __le64_encode_bits
#define le64_replace_bits __le64_replace_bits
#define le64p_replace_bits __le64p_replace_bits
#define le64_get_bits __le64_get_bits
static inline __be32 be32_encode_bits(u64 v, u64 field) { return __builtin_bswap32((u32)((v << __bf_shf(field)) & field)); }
static inline u32 be32_get_bits(__be32 v, u64 field) { return (u32)((__builtin_bswap32(v) & field) >> __bf_shf(field)); }
static inline __be16 be16_encode_bits(u64 v, u64 field) { return __builtin_bswap16((u16)((v << __bf_shf(field)) & field)); }
static inline u16 be16_get_bits(__be16 v, u64 field) { return (u16)((__builtin_bswap16(v) & field) >> __bf_shf(field)); }

#define __LITTLE_ENDIAN 1234
#define __LITTLE_ENDIAN_BITFIELD 1
#define swab16(x) __builtin_bswap16(x)
#define swab32(x) __builtin_bswap32(x)
#define swab64(x) __builtin_bswap64(x)
#define cpu_to_le16(x) ((__le16)(u16)(x))
#define cpu_to_le32(x) ((__le32)(u32)(x))
#define cpu_to_le64(x) ((__le64)(u64)(x))
#define le16_to_cpu(x) ((u16)(__le16)(x))
#define le32_to_cpu(x) ((u32)(__le32)(x))
#define le64_to_cpu(x) ((u64)(__le64)(x))
#define cpu_to_be16(x) ((__be16)__builtin_bswap16((u16)(x)))
#define cpu_to_be32(x) ((__be32)__builtin_bswap32((u32)(x)))
#define cpu_to_be64(x) ((__be64)__builtin_bswap64((u64)(x)))
#define be16_to_cpu(x) ((u16)__builtin_bswap16((u16)(x)))
#define be32_to_cpu(x) ((u32)__builtin_bswap32((u32)(x)))
#define be64_to_cpu(x) ((u64)__builtin_bswap64((u64)(x)))
#define __cpu_to_le16 cpu_to_le16
#define __cpu_to_le32 cpu_to_le32
#define __le16_to_cpu le16_to_cpu
#define __le32_to_cpu le32_to_cpu
#define __cpu_to_le64 cpu_to_le64
#define __le64_to_cpu le64_to_cpu
#define __cpu_to_be16 cpu_to_be16
#define __cpu_to_be32 cpu_to_be32
#define __cpu_to_be64 cpu_to_be64
#define __be16_to_cpu be16_to_cpu
#define __be32_to_cpu be32_to_cpu
#define __be64_to_cpu be64_to_cpu

#undef htons
#undef ntohs
#undef htonl
#undef ntohl
#define htons(x) cpu_to_be16(x)
#define ntohs(x) be16_to_cpu(x)
#define htonl(x) cpu_to_be32(x)
#define ntohl(x) be32_to_cpu(x)
static inline u16 le16_to_cpup(const __le16 *p) { return le16_to_cpu(*p); }
static inline u32 le32_to_cpup(const __le32 *p) { return le32_to_cpu(*p); }
static inline u64 le64_to_cpup(const __le64 *p) { return le64_to_cpu(*p); }
static inline u16 be16_to_cpup(const __be16 *p) { return be16_to_cpu(*p); }
static inline u32 be32_to_cpup(const __be32 *p) { return be32_to_cpu(*p); }
static inline void le16_add_cpu(__le16 *v, u16 d) { *v = cpu_to_le16(le16_to_cpu(*v) + d); }
static inline void le32_add_cpu(__le32 *v, u32 d) { *v = cpu_to_le32(le32_to_cpu(*v) + d); }
static inline void le64_add_cpu(__le64 *v, u64 d) { *v = cpu_to_le64(le64_to_cpu(*v) + d); }
static inline void be16_add_cpu(__be16 *v, u16 d) { *v = cpu_to_be16(be16_to_cpu(*v) + d); }
static inline void cpu_to_le32_array(u32 *p, size_t n) { (void)p; (void)n; }
static inline void le32_to_cpu_array(u32 *p, size_t n) { (void)p; (void)n; }

#define __LKPI_UNALIGNED(bits)                                                                                       \
	static inline u##bits get_unaligned_le##bits(const void *p) { u##bits v; __builtin_memcpy(&v, p, sizeof(v)); return v; } \
	static inline void put_unaligned_le##bits(u##bits v, void *p) { __builtin_memcpy(p, &v, sizeof(v)); }
__LKPI_UNALIGNED(16)
__LKPI_UNALIGNED(32)
__LKPI_UNALIGNED(64)
static inline u16 get_unaligned_be16(const void *p) { return __builtin_bswap16(get_unaligned_le16(p)); }
static inline u32 get_unaligned_be32(const void *p) { return __builtin_bswap32(get_unaligned_le32(p)); }
static inline u64 get_unaligned_be64(const void *p) { return __builtin_bswap64(get_unaligned_le64(p)); }
static inline void put_unaligned_be16(u16 v, void *p) { put_unaligned_le16(__builtin_bswap16(v), p); }
static inline void put_unaligned_be32(u32 v, void *p) { put_unaligned_le32(__builtin_bswap32(v), p); }
static inline void put_unaligned_be64(u64 v, void *p) { put_unaligned_le64(__builtin_bswap64(v), p); }
static inline u32 get_unaligned_le24(const void *p) { const u8 *b = p; return b[0] | b[1] << 8 | (u32)b[2] << 16; }
static inline void put_unaligned_le24(u32 v, void *p) { u8 *b = p; b[0] = v; b[1] = v >> 8; b[2] = v >> 16; }
#define get_unaligned(ptr) ({ __typeof__(*(ptr)) _gu_v; __builtin_memcpy(&_gu_v, (ptr), sizeof(_gu_v)); _gu_v; })
#define put_unaligned(val, ptr) do { __typeof__(*(ptr)) _pu_v = (val); __builtin_memcpy((ptr), &_pu_v, sizeof(_pu_v)); } while (0)

#define ffs(x) __builtin_ffs((int)(x))
static inline int __lkpi_fls(unsigned int x) { return x ? 32 - __builtin_clz(x) : 0; }
#define fls(x) __lkpi_fls((unsigned int)(x))
static inline int fls64(u64 x) { return x ? 64 - __builtin_clzll(x) : 0; }
static inline unsigned long __ffs(unsigned long x) { return (unsigned long)__builtin_ctzl(x); }
static inline unsigned long __fls(unsigned long x) { return (unsigned long)(63 - __builtin_clzl(x)); }
static inline unsigned long __ffs64(u64 x) { return (unsigned long)__builtin_ctzll(x); }
static inline unsigned long ffz(unsigned long x) { return __ffs(~x); }
#define hweight8(x) ((unsigned int)__builtin_popcount((u8)(x)))
#define hweight16(x) ((unsigned int)__builtin_popcount((u16)(x)))
#define hweight32(x) ((unsigned int)__builtin_popcount((u32)(x)))
#define hweight64(x) ((unsigned int)__builtin_popcountll((u64)(x)))
#define hweight_long(x) ((unsigned int)__builtin_popcountl((unsigned long)(x)))
#define ilog2(n) ((n) ? 63 - __builtin_clzll((u64)(n)) : -1)
#define is_power_of_2(n) ((n) != 0 && (((n) & ((n) - 1)) == 0))
#define roundup_pow_of_two(n) ((n) <= 1 ? 1UL : 1UL << fls64((u64)(n) - 1))
#define rounddown_pow_of_two(n) (1UL << ilog2(n))
#define order_base_2(n) ((n) > 1 ? ilog2((n) - 1) + 1 : 0)
static inline u32 ror32(u32 w, unsigned s) { return (w >> (s & 31)) | (w << ((-s) & 31)); }
static inline u32 rol32(u32 w, unsigned s) { return (w << (s & 31)) | (w >> ((-s) & 31)); }
static inline s32 sign_extend32(u32 v, int index) { u8 sh = 31 - index; return (s32)(v << sh) >> sh; }
static inline s64 sign_extend64(u64 v, int index) { u8 sh = 63 - index; return (s64)(v << sh) >> sh; }
static inline u8 bitrev8(u8 b) { b = (b & 0xF0) >> 4 | (b & 0x0F) << 4; b = (b & 0xCC) >> 2 | (b & 0x33) << 2;
	return (b & 0xAA) >> 1 | (b & 0x55) << 1; }

static inline void set_bit(long nr, volatile unsigned long *a)
{ __atomic_fetch_or(&a[BIT_WORD(nr)], BIT_MASK(nr), __ATOMIC_SEQ_CST); }
static inline void clear_bit(long nr, volatile unsigned long *a)
{ __atomic_fetch_and(&a[BIT_WORD(nr)], ~BIT_MASK(nr), __ATOMIC_SEQ_CST); }
static inline void change_bit(long nr, volatile unsigned long *a)
{ __atomic_fetch_xor(&a[BIT_WORD(nr)], BIT_MASK(nr), __ATOMIC_SEQ_CST); }
static inline bool test_and_set_bit(long nr, volatile unsigned long *a)
{ return __atomic_fetch_or(&a[BIT_WORD(nr)], BIT_MASK(nr), __ATOMIC_SEQ_CST) & BIT_MASK(nr); }
static inline bool test_and_clear_bit(long nr, volatile unsigned long *a)
{ return __atomic_fetch_and(&a[BIT_WORD(nr)], ~BIT_MASK(nr), __ATOMIC_SEQ_CST) & BIT_MASK(nr); }
static inline bool test_bit(long nr, const volatile unsigned long *a)
{ return (__atomic_load_n(&a[BIT_WORD(nr)], __ATOMIC_RELAXED) >> (nr % BITS_PER_LONG)) & 1; }
#define test_bit_acquire test_bit
#define clear_bit_unlock clear_bit
static inline void __set_bit(long nr, volatile unsigned long *a) { a[BIT_WORD(nr)] |= BIT_MASK(nr); }
static inline void __clear_bit(long nr, volatile unsigned long *a) { a[BIT_WORD(nr)] &= ~BIT_MASK(nr); }
static inline void __change_bit(long nr, volatile unsigned long *a) { a[BIT_WORD(nr)] ^= BIT_MASK(nr); }
static inline void __assign_bit(long nr, volatile unsigned long *a, bool v) { if (v) __set_bit(nr, a); else __clear_bit(nr, a); }
static inline void assign_bit(long nr, volatile unsigned long *a, bool v) { if (v) set_bit(nr, a); else clear_bit(nr, a); }
static inline bool __test_and_set_bit(long nr, volatile unsigned long *a)
{ bool o = test_bit(nr, a); __set_bit(nr, a); return o; }
static inline bool __test_and_clear_bit(long nr, volatile unsigned long *a)
{ bool o = test_bit(nr, a); __clear_bit(nr, a); return o; }

#define DECLARE_BITMAP(name, bits) unsigned long name[BITS_TO_LONGS(bits)]
#define BITMAP_LAST_WORD_MASK(n) (~0UL >> (-(n) & (BITS_PER_LONG - 1)))
unsigned long find_next_bit(const unsigned long *a, unsigned long size, unsigned long off);
unsigned long find_next_zero_bit(const unsigned long *a, unsigned long size, unsigned long off);
unsigned long find_last_bit(const unsigned long *a, unsigned long size);
#define find_first_bit(a, size) find_next_bit((a), (size), 0)
#define find_first_zero_bit(a, size) find_next_zero_bit((a), (size), 0)
#define for_each_set_bit(bit, a, size) \
	for ((bit) = find_first_bit((a), (size)); (bit) < (size); (bit) = find_next_bit((a), (size), (bit) + 1))
#define for_each_clear_bit(bit, a, size) \
	for ((bit) = find_first_zero_bit((a), (size)); (bit) < (size); (bit) = find_next_zero_bit((a), (size), (bit) + 1))
static inline void bitmap_zero(unsigned long *d, unsigned int n) { __builtin_memset(d, 0, BITS_TO_LONGS(n) * sizeof(long)); }
static inline void bitmap_fill(unsigned long *d, unsigned int n)
{
	unsigned int w = BITS_TO_LONGS(n);
	__builtin_memset(d, 0xff, w * sizeof(long));
	if (n % BITS_PER_LONG)
		d[w - 1] &= BITMAP_LAST_WORD_MASK(n);
}
static inline void bitmap_copy(unsigned long *d, const unsigned long *s, unsigned int n)
{ __builtin_memcpy(d, s, BITS_TO_LONGS(n) * sizeof(long)); }
unsigned int bitmap_weight(const unsigned long *s, unsigned int n);
bool bitmap_empty(const unsigned long *s, unsigned int n);
bool bitmap_full(const unsigned long *s, unsigned int n);
bool bitmap_equal(const unsigned long *a, const unsigned long *b, unsigned int n);
bool bitmap_and(unsigned long *d, const unsigned long *a, const unsigned long *b, unsigned int n);
void bitmap_or(unsigned long *d, const unsigned long *a, const unsigned long *b, unsigned int n);
bool bitmap_andnot(unsigned long *d, const unsigned long *a, const unsigned long *b, unsigned int n);
bool bitmap_intersects(const unsigned long *a, const unsigned long *b, unsigned int n);
void bitmap_set(unsigned long *d, unsigned int start, unsigned int len);
void bitmap_clear(unsigned long *d, unsigned int start, unsigned int len);
void bitmap_from_arr32(unsigned long *d, const u32 *s, unsigned int n);
void bitmap_to_arr32(u32 *d, const unsigned long *s, unsigned int n);
#endif
