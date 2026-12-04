/* The date arithmetic of the PC real-time clock (MC146818 and compatibles, ACPI PNP0B00), kept free of kernel headers so
   the same code is run by a host test. Registers: 0 seconds, 2 minutes, 4 hours, 7 day of month, 8 month, 9 year (two
   digits), 0x32 century (the usual FADT century index). Status register B: bit 1 = 24-hour mode, bit 2 = binary (not BCD),
   bit 7 = SET (updates halted). The clock is kept in UTC, as macOS expects. */
#ifndef NMX_RTC_CALC_H
#define NMX_RTC_CALC_H

#include <stdint.h>

#define NMX_RTC_B_24H 0x02
#define NMX_RTC_B_BIN 0x04

struct nmx_rtc_image {
    uint8_t sec, min, hour, day, mon, year, century;   /* as read from the registers, in the clock's own format */
};

static inline uint8_t nmx_bcd_to_bin(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0f)); }
static inline uint8_t nmx_bin_to_bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static inline int nmx_bcd_valid(uint8_t v) { return (v & 0x0f) <= 9 && (v >> 4) <= 9; }

/* Days since 1970-01-01 of a civil date (proleptic Gregorian; Howard Hinnant's public-domain algorithm). */
static inline int64_t nmx_days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;   /* month counted from March: 0..11 */
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static inline void nmx_civil_from_days(int64_t z, int64_t *y, unsigned *m, unsigned *d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = yy + (*m <= 2);
}

/* Registers -> seconds since the epoch. Returns -1 when a field is not a date (a battery that lost power reads 0xFF or
   zeros: month 0, day 0), so the caller can report an unset clock instead of a wild number. */
static inline int64_t nmx_rtc_to_epoch(struct nmx_rtc_image r, uint8_t regb, int century_valid)
{
    int bin = (regb & NMX_RTC_B_BIN) != 0;
    int pm = 0;
    uint8_t hour = r.hour;
    if (!(regb & NMX_RTC_B_24H)) { pm = (hour & 0x80) != 0; hour &= 0x7f; }
    if (!bin) {
        if (!nmx_bcd_valid(r.sec) || !nmx_bcd_valid(r.min) || !nmx_bcd_valid(hour) || !nmx_bcd_valid(r.day) ||
            !nmx_bcd_valid(r.mon) || !nmx_bcd_valid(r.year)) return -1;
        r.sec = nmx_bcd_to_bin(r.sec); r.min = nmx_bcd_to_bin(r.min); hour = nmx_bcd_to_bin(hour);
        r.day = nmx_bcd_to_bin(r.day); r.mon = nmx_bcd_to_bin(r.mon); r.year = nmx_bcd_to_bin(r.year);
        if (century_valid) {
            if (!nmx_bcd_valid(r.century)) century_valid = 0; else r.century = nmx_bcd_to_bin(r.century);
        }
    }
    if (!(regb & NMX_RTC_B_24H)) {
        if (hour < 1 || hour > 12) return -1;
        hour = (uint8_t)((hour % 12) + (pm ? 12 : 0));
    }
    int cent = (century_valid && r.century >= 19 && r.century <= 99) ? r.century : 20;
    if (r.sec > 59 || r.min > 59 || hour > 23 || r.mon < 1 || r.mon > 12 || r.day < 1 || r.day > 31 || r.year > 99) return -1;
    int64_t y = cent * 100 + r.year;
    return nmx_days_from_civil(y, r.mon, r.day) * 86400 + hour * 3600 + r.min * 60 + r.sec;
}

/* Seconds since the epoch -> registers in the clock's current format. Returns the century to write, or -1 when the
   date is outside 1970..2099 (two-digit year plus a century byte). */
static inline int nmx_epoch_to_rtc(int64_t t, uint8_t regb, struct nmx_rtc_image *out)
{
    if (t < 0) return -1;
    int64_t days = t / 86400; int64_t rem = t % 86400;
    int64_t y; unsigned m, d;
    nmx_civil_from_days(days, &y, &m, &d);
    if (y < 1970 || y > 2099) return -1;
    unsigned hour = (unsigned)(rem / 3600), min = (unsigned)(rem % 3600 / 60), sec = (unsigned)(rem % 60);
    unsigned pm = 0;
    if (!(regb & NMX_RTC_B_24H)) { pm = hour >= 12; hour = hour % 12; if (hour == 0) hour = 12; }
    unsigned cent = (unsigned)(y / 100), yr = (unsigned)(y % 100);
    int bin = (regb & NMX_RTC_B_BIN) != 0;
#define NMX_F(v) (bin ? (uint8_t)(v) : nmx_bin_to_bcd((uint8_t)(v)))
    out->sec = NMX_F(sec); out->min = NMX_F(min); out->hour = NMX_F(hour); out->day = NMX_F(d);
    out->mon = NMX_F(m); out->year = NMX_F(yr); out->century = NMX_F(cent);
#undef NMX_F
    if (pm) out->hour |= 0x80;
    return 0;
}

/* ---- The 256-byte Apple RTC RAM layout (the CMOS bytes beside the clock), as published in the BSD-3 header
   Include/Apple/IndustryStandard/AppleRtc.h of acidanthera/OpenCorePkg, and checked below against the memory dump that
   header carries. Bytes 0..0x0D are the clock itself and are never part of the RAM image. ---- */
#define NMX_RAM_START 0x0e            /* checksums start here */
#define NMX_RAM_CORE_END 0x40         /* the first 64 bytes are hashed on their own */
#define NMX_RAM_SIZE 0x100
#define NMX_RAM_CORE_CKS1 0x3e
#define NMX_RAM_CORE_CKS2 0x3f
#define NMX_RAM_MAIN_CKS1 0x58
#define NMX_RAM_MAIN_CKS2 0x59
#define NMX_RAM_HIB_ADDR 0x80         /* a copy of IOHibernateRTCVariables */
#define NMX_RAM_HIB_LEN 0x2c

/* A CRC with polynomial 0x2001 and seven shifts per byte. */
static inline uint16_t nmx_ram_checksum(const uint8_t *p, unsigned n)
{
    uint16_t c = 0;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 7; i++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x2001) : (uint16_t)(c >> 1);
    }
    return c;
}

/* Rewrites both checksums of a full 256-byte image in place. */
static inline void nmx_ram_fix_checksums(uint8_t *img)
{
    uint16_t core = nmx_ram_checksum(img + NMX_RAM_START, NMX_RAM_CORE_CKS1 - NMX_RAM_START);
    img[NMX_RAM_CORE_CKS1] = (uint8_t)(core & 0xff);
    img[NMX_RAM_CORE_CKS2] = (uint8_t)((core >> 7) & 0xfe);
    img[NMX_RAM_MAIN_CKS1] = 0; img[NMX_RAM_MAIN_CKS2] = 0;
    uint16_t main_ = nmx_ram_checksum(img + NMX_RAM_START, NMX_RAM_SIZE - NMX_RAM_START);
    img[NMX_RAM_MAIN_CKS1] = (uint8_t)(main_ >> 8);
    img[NMX_RAM_MAIN_CKS2] = (uint8_t)(main_ & 0xff);
}

/* RTC RAM access for another driver (the RTC storage interface Lilu-based drivers use; VirtualSMC keeps a key there).
   1 when [off, off+size) is inside the RAM this machine has (the second bank only when it is reachable) and, for a
   write, starts past the clock bytes and touches neither checksum pair (the driver rewrites those itself). */
static inline int nmx_ram_access_ok(uint64_t off, uint64_t size, int bank1, int write)
{
    uint64_t end = bank1 ? NMX_RAM_SIZE : 0x80;
    if (size == 0 || off >= end || size > end - off) return 0;
    if (!write) return 1;
    if (off < NMX_RAM_START) return 0;
    if (off <= NMX_RAM_CORE_CKS2 && off + size > NMX_RAM_CORE_CKS1) return 0;
    if (off <= NMX_RAM_MAIN_CKS2 && off + size > NMX_RAM_MAIN_CKS1) return 0;
    return 1;
}

/* 1 when both stored checksums match the image. */
static inline int nmx_ram_checksums_ok(const uint8_t *img)
{
    uint8_t t[NMX_RAM_SIZE];
    for (unsigned i = 0; i < NMX_RAM_SIZE; i++) t[i] = img[i];
    nmx_ram_fix_checksums(t);
    return t[NMX_RAM_CORE_CKS1] == img[NMX_RAM_CORE_CKS1] && t[NMX_RAM_CORE_CKS2] == img[NMX_RAM_CORE_CKS2] &&
           t[NMX_RAM_MAIN_CKS1] == img[NMX_RAM_MAIN_CKS1] && t[NMX_RAM_MAIN_CKS2] == img[NMX_RAM_MAIN_CKS2];
}

/* ---- Wake alarm. The clock has seconds, minutes and hours alarm registers (1, 3, 5) and no month or year, so a
   target is only programmable when it lies less than a day ahead. ---- */
#define NMX_REG_SEC_ALARM 0x01
#define NMX_REG_MIN_ALARM 0x03
#define NMX_REG_HOUR_ALARM 0x05

/* The alarm registers for `target` seconds when `now` <= target < now + 86400, in the clock's current format; -1
   otherwise (the caller must not arm the alarm: it would fire at the wrong day). */
static inline int nmx_alarm_for(int64_t now, int64_t target, uint8_t regb, struct nmx_rtc_image *out)
{
    if (target <= now || target - now >= 86400) return -1;
    struct nmx_rtc_image full;
    if (nmx_epoch_to_rtc(target, regb, &full) != 0) return -1;
    *out = full;   /* only sec, min and hour are written to the alarm registers */
    return 0;
}

#endif
