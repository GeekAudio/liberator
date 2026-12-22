/* Host test of nmx_rtc_calc.h: cc -Wall -Werror nmx_rtc_test.c -o /tmp/nmx_rtc_test && /tmp/nmx_rtc_test */
#include <stdio.h>
#include <string.h>
#include "nmx_rtc_calc.h"

static int bad;
#define ARM(name, cond) do { int ok_ = (cond); printf("%s %s\n", ok_ ? "ok  " : "FAIL", name); if (!ok_) bad++; } while (0)

static int64_t roundtrip(int64_t t, uint8_t b)
{
    struct nmx_rtc_image r;
    if (nmx_epoch_to_rtc(t, b, &r) != 0) return -2;
    return nmx_rtc_to_epoch(r, b, 1);
}

int main(void)
{
    ARM("1970-01-01 is day 0", nmx_days_from_civil(1970, 1, 1) == 0);
    ARM("2000-03-01 is day 11017", nmx_days_from_civil(2000, 3, 1) == 11017);
    ARM("1 January 2026 00:00:00 UTC is 1767225600", nmx_days_from_civil(2026, 1, 1) * 86400 == 1767225600LL);
    int64_t y; unsigned m, d;
    nmx_civil_from_days(11016, &y, &m, &d);
    ARM("the day before 2000-03-01 is the leap day 2000-02-29", y == 2000 && m == 2 && d == 29);
    nmx_civil_from_days(nmx_days_from_civil(2100, 3, 1) - 1, &y, &m, &d);
    ARM("2100 is not a leap year: the day before 2100-03-01 is 02-28", y == 2100 && m == 2 && d == 28);
    int64_t samples[] = {0, 951782400LL, 1767225600LL, 1782345678LL, 4102444799LL, 1709164799LL};
    uint8_t modes[] = {NMX_RTC_B_24H, NMX_RTC_B_24H | NMX_RTC_B_BIN, 0, NMX_RTC_B_BIN};
    int all = 1;
    for (unsigned i = 0; i < sizeof samples / sizeof *samples; i++)
        for (unsigned k = 0; k < sizeof modes; k++)
            if (roundtrip(samples[i], modes[k]) != samples[i]) { all = 0; printf("  mismatch %lld mode %02x\n", (long long)samples[i], modes[k]); }
    ARM("every sample survives a write and read in all four register formats (24h/12h, BCD/binary)", all);
    struct nmx_rtc_image r = {0x00, 0x30, 0x92, 0x15, 0x06, 0x26, 0x20};   /* 12h BCD: 12:30 PM -> hour byte 0x12|0x80 */
    r.hour = 0x12 | 0x80;
    ARM("12:30 PM in 12-hour BCD is 12:30", nmx_rtc_to_epoch(r, 0, 1) % 86400 == 12 * 3600 + 30 * 60);
    r.hour = 0x12;
    ARM("12:30 AM in 12-hour BCD is 00:30", nmx_rtc_to_epoch(r, 0, 1) % 86400 == 30 * 60);
    struct nmx_rtc_image dead = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    ARM("a clock that lost its battery (all 0xFF) is reported unset, not as a date", nmx_rtc_to_epoch(dead, NMX_RTC_B_24H, 1) == -1);
    struct nmx_rtc_image zero = {0, 0, 0, 0, 0, 0, 0};
    ARM("all zeros (month 0, day 0) is unset", nmx_rtc_to_epoch(zero, NMX_RTC_B_24H, 1) == -1);
    struct nmx_rtc_image nocent = {0x00, 0x00, 0x00, 0x01, 0x01, 0x26, 0x00};
    ARM("a missing century byte falls back to 20xx", nmx_rtc_to_epoch(nocent, NMX_RTC_B_24H, 1) == 1767225600LL);
    struct nmx_rtc_image o;
    ARM("a date after 2099 is refused by the writer", nmx_epoch_to_rtc(4200000000000LL, NMX_RTC_B_24H, &o) == -1);
    ARM("a negative time is refused by the writer", nmx_epoch_to_rtc(-5, NMX_RTC_B_24H, &o) == -1);
    /* the RAM checksums against the memory dump of a MacBookPro12,1 printed in OpenCorePkg's AppleRtc.h (BSD-3) */
    static const uint8_t dump[256] = {
        0x33,0x02,0x01,0x00,0x12,0x22,0x04,0x16,0x04,0x20,0x26,0x02,0x70,0x80,0xFF,0xFF,
        0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
        0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
        0x01,0xFE,0x20,0xFF,0xFF,0xFF,0xFF,0xFF,0xF8,0x11,0xFF,0xFF,0xFF,0x00,0x1A,0x7C,
        0x00,0x00,0x00,0x00,0xFE,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0x0B,0xD1,0x80,0x00,0x05,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
        0x44,0x45,0x41,0x44, 0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0x76,0xCF,0x85,0x13, 0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0 };
    ARM("the core checksum of the real Mac dump is reproduced (0x3E 0x3F = 1A 7C)",
        nmx_ram_checksum(dump + NMX_RAM_START, NMX_RAM_CORE_CKS1 - NMX_RAM_START) == 0x3e1a);
    ARM("both checksums of the real Mac dump verify", nmx_ram_checksums_ok(dump));
    uint8_t img[256]; for (int i = 0; i < 256; i++) img[i] = dump[i];
    img[0x90] ^= 1;
    ARM("a flipped bit in the RAM is caught", !nmx_ram_checksums_ok(img));
    nmx_ram_fix_checksums(img);
    ARM("fixing the checksums after a change makes the image verify again", nmx_ram_checksums_ok(img));
    ARM("a read of the extended byte 0xB4 is allowed when the second bank is there", nmx_ram_access_ok(0xb4, 1, 1, 0));
    ARM("the same read is refused without the second bank", !nmx_ram_access_ok(0xb4, 1, 0, 0));
    ARM("a 32-byte key write at 0xD0 is allowed", nmx_ram_access_ok(0xd0, 32, 1, 1));
    ARM("a write running past the end of RAM is refused", !nmx_ram_access_ok(0xf0, 32, 1, 1));
    ARM("a write over the core checksum is refused", !nmx_ram_access_ok(0x3c, 4, 1, 1));
    ARM("a write over the main checksum is refused", !nmx_ram_access_ok(0x59, 1, 1, 1));
    ARM("a write into the clock bytes is refused", !nmx_ram_access_ok(0x00, 1, 1, 1));
    ARM("a zero-length or wrapping request is refused", !nmx_ram_access_ok(0x20, 0, 1, 0) && !nmx_ram_access_ok(0x20, (uint64_t)-0x10, 1, 0));
    ARM("rewriting the unchanged dump's checksums changes nothing", (nmx_ram_fix_checksums((uint8_t *)memcpy(img, dump, 256)), memcmp(img, dump, 256) == 0));
    ARM("the hibernation variables are 44 bytes, from address 0x80", NMX_RAM_HIB_LEN == 4 + 4 + 20 + 16 && NMX_RAM_HIB_ADDR == 0x80);
    struct nmx_rtc_image al;
    ARM("a wake 90 minutes ahead is programmable", nmx_alarm_for(1000000, 1000000 + 5400, NMX_RTC_B_24H | NMX_RTC_B_BIN, &al) == 0);
    ARM("its alarm fields are the target's time of day in binary",
        al.sec == (1000000 + 5400) % 60 && al.min == ((1000000 + 5400) % 3600) / 60 && al.hour == ((1000000 + 5400) % 86400) / 3600);
    ARM("a wake two days ahead is refused, not armed on the wrong day", nmx_alarm_for(1000000, 1000000 + 2 * 86400, NMX_RTC_B_24H, &al) == -1);
    ARM("a wake in the past is refused", nmx_alarm_for(1000000, 999999, NMX_RTC_B_24H, &al) == -1);
    ARM("a wake exactly 24 hours ahead is refused (it would fire a day early)", nmx_alarm_for(1000000, 1000000 + 86400, NMX_RTC_B_24H, &al) == -1);
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad ? 1 : 0;
}
