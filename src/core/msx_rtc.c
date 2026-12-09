#include "msx_rtc.h"

#include <stdlib.h>
#include <string.h>

/* RP5C01 register blocks: 0 = time, 1 = alarm, 2/3 = 4-bit RAM. */
#define RTC_MODE_REG   13
#define RTC_TEST_REG   14
#define RTC_RESET_REG  15
#define RTC_TIME_BLOCK 0
#define RTC_ALARM_BLOCK 1
#define RTC_MODE_BLOCK_MASK 0x03
#define RTC_MODE_TIMER_ENABLE 0x08

struct MSX_RTC {
    uint8_t regs[4 * 13];
    uint8_t modeReg;
    uint8_t testReg;
    uint8_t resetReg;
    uint8_t latch;
    int64_t lastUpdate;
    unsigned seconds;
    unsigned minutes;
    unsigned hours;
    unsigned dayWeek;
    int days;
    int months;
    unsigned years;
    unsigned leapYear;
    unsigned fraction;
};

/* 0-bits are ignored on write and read as zero (openMSX RP5C01 masks). */
static const uint8_t rtc_masks[4][13] = {
    {0xF,0x7,0xF,0x7,0xF,0x3,0x7,0xF,0x3,0xF,0x1,0xF,0xF},
    {0x0,0x0,0xF,0x7,0xF,0x3,0x7,0xF,0x3,0x0,0x1,0x3,0x0},
    {0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF},
    {0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF,0xF}
};

static int days_in_month(int month, unsigned leapYear)
{
    static const uint8_t days[12] = {
        31,28,31,30,31,30,31,31,30,31,30,31
    };
    month %= 12;
    if (month < 0) month += 12;
    return (month == 1 && leapYear == 0) ? 29 : days[month];
}

static void rtc_time_to_regs(MSX_RTC *rtc)
{
    unsigned hours = rtc->hours;
    if (!rtc->regs[RTC_ALARM_BLOCK * 13 + 10]) {
        /* 12-hour mode. */
        if (hours >= 12) hours = (hours - 12) + 20;
    }
    rtc->regs[0]  = rtc->seconds % 10;
    rtc->regs[1]  = rtc->seconds / 10;
    rtc->regs[2]  = rtc->minutes % 10;
    rtc->regs[3]  = rtc->minutes / 10;
    rtc->regs[4]  = hours % 10;
    rtc->regs[5]  = hours / 10;
    rtc->regs[6]  = rtc->dayWeek;
    rtc->regs[7]  = (unsigned)(rtc->days + 1) % 10;
    rtc->regs[8]  = (unsigned)(rtc->days + 1) / 10;
    rtc->regs[9]  = (unsigned)(rtc->months + 1) % 10;
    rtc->regs[10] = (unsigned)(rtc->months + 1) / 10;
    rtc->regs[11] = rtc->years % 10;
    rtc->regs[12] = rtc->years / 10;
    rtc->regs[RTC_ALARM_BLOCK * 13 + 11] = rtc->leapYear;
}

static void rtc_regs_to_time(MSX_RTC *rtc)
{
    rtc->seconds = rtc->regs[0] + 10 * rtc->regs[1];
    rtc->minutes = rtc->regs[2] + 10 * rtc->regs[3];
    rtc->hours   = rtc->regs[4] + 10 * rtc->regs[5];
    rtc->dayWeek = rtc->regs[6];
    rtc->days    = rtc->regs[7] + 10 * rtc->regs[8] - 1;
    rtc->months  = rtc->regs[9] + 10 * rtc->regs[10] - 1;
    rtc->years   = rtc->regs[11] + 10 * rtc->regs[12];
    rtc->leapYear = rtc->regs[RTC_ALARM_BLOCK * 13 + 11];
    if (!rtc->regs[RTC_ALARM_BLOCK * 13 + 10]) {
        if (rtc->hours >= 20) rtc->hours = (rtc->hours - 20) + 12;
    }
}

/* Days since 1970-01-01 -> Gregorian year/month/day (UTC). The RTC has no
 * timezone database; the host supplies UTC seconds and the app may add its
 * local offset before calling the core. */
static void civil_from_days(int64_t z, int *yy, int *mm, int *dd)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = (int)yoe + (int)era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp + (mp < 10 ? 3 : (unsigned)-9);
    y += (m <= 2);
    *yy = y;
    *mm = (int)m;
    *dd = (int)d;
}

static void rtc_load_time(MSX_RTC *rtc, int64_t now)
{
    int64_t days = now / 86400;
    int64_t sod = now % 86400;
    if (sod < 0) {
        sod += 86400;
        days--;
    }
    int year, month, day;
    civil_from_days(days, &year, &month, &day);
    rtc->seconds = (unsigned)(sod % 60);
    rtc->minutes = (unsigned)((sod / 60) % 60);
    rtc->hours   = (unsigned)(sod / 3600);
    rtc->dayWeek = (unsigned)((days + 4) % 7); /* 1970-01-01 was Thursday */
    rtc->days    = day - 1;
    rtc->months  = month - 1;
    rtc->years   = (unsigned)((year - 1980) % 100);
    if ((int)rtc->years < 0) rtc->years += 100;
    rtc->leapYear = (unsigned)(year % 4);
    rtc->fraction = 0;
    rtc_time_to_regs(rtc);
}

static void rtc_update(MSX_RTC *rtc, int64_t now)
{
    if (!rtc) return;
    if (now < rtc->lastUpdate) rtc->lastUpdate = now;
    unsigned long long elapsed = (unsigned long long)(now - rtc->lastUpdate);
    if (!elapsed) return;
    rtc->lastUpdate = now;
    if (!(rtc->modeReg & RTC_MODE_TIMER_ENABLE)) return;

    unsigned long long add = elapsed;
    rtc->seconds += (unsigned)(add % 60);
    add /= 60;
    rtc->minutes += (unsigned)(add % 60);
    add /= 60;
    rtc->hours += (unsigned)(add % 24);
    add /= 24;

    rtc->minutes += rtc->seconds / 60;
    rtc->seconds %= 60;
    rtc->hours += rtc->minutes / 60;
    rtc->minutes %= 60;
    unsigned long long days = add + rtc->hours / 24;
    rtc->hours %= 24;

    if (days) {
        rtc->dayWeek = (rtc->dayWeek + (unsigned)(days % 7)) % 7;
        rtc->days += (int)days;
        while (rtc->days >= days_in_month(rtc->months, rtc->leapYear)) {
            rtc->days -= days_in_month(rtc->months, rtc->leapYear);
            if (++rtc->months >= 12) {
                rtc->months = 0;
                rtc->years = (rtc->years + 1) % 100;
                rtc->leapYear = (rtc->leapYear + 1) % 4;
            }
        }
    }
    rtc_time_to_regs(rtc);
}

MSX_RTC *msx_rtc_create(int64_t now)
{
    MSX_RTC *rtc = (MSX_RTC *)calloc(1, sizeof *rtc);
    if (!rtc) return NULL;
    rtc->lastUpdate = now;
    msx_rtc_reset(rtc, now);
    return rtc;
}

void msx_rtc_destroy(MSX_RTC *rtc)
{
    free(rtc);
}

void msx_rtc_reset(MSX_RTC *rtc, int64_t now)
{
    if (!rtc) return;
    rtc->modeReg = RTC_MODE_TIMER_ENABLE;
    rtc->testReg = 0;
    rtc->resetReg = 0;
    rtc->latch = 0;
    rtc->lastUpdate = now;
    rtc_load_time(rtc, now);
}

void msx_rtc_set_time(MSX_RTC *rtc, int64_t now)
{
    if (!rtc) return;
    rtc->lastUpdate = now;
    rtc_load_time(rtc, now);
}

uint8_t msx_rtc_read(MSX_RTC *rtc, unsigned port, int64_t now)
{
    if (!rtc) return 0xFF;
    if (!(port & 1)) return 0xFF; /* B4 is write-only register select. */
    if (rtc->latch == RTC_MODE_REG) return 0xF0 | rtc->modeReg;
    if (rtc->latch == RTC_TEST_REG || rtc->latch == RTC_RESET_REG)
        return 0xFF;
    unsigned block = rtc->modeReg & RTC_MODE_BLOCK_MASK;
    if (block < 2) rtc_update(rtc, now);
    return (uint8_t)(0xF0 | (rtc->regs[block * 13 + rtc->latch] &
                             rtc_masks[block][rtc->latch]));
}

void msx_rtc_write(MSX_RTC *rtc, unsigned port, uint8_t value, int64_t now)
{
    if (!rtc) return;
    value &= 0x0F;
    if (!(port & 1)) {
        rtc->latch = value;
        return;
    }
    if (rtc->latch == RTC_MODE_REG) {
        rtc_update(rtc, now);
        rtc->modeReg = value;
        return;
    }
    if (rtc->latch == RTC_TEST_REG) {
        rtc_update(rtc, now);
        rtc->testReg = value;
        return;
    }
    if (rtc->latch == RTC_RESET_REG) {
        rtc->resetReg = value;
        if (value & 0x02) rtc->fraction = 0;
        return;
    }
    unsigned block = rtc->modeReg & RTC_MODE_BLOCK_MASK;
    if (block < 2) rtc_update(rtc, now);
    rtc->regs[block * 13 + rtc->latch] = value & rtc_masks[block][rtc->latch];
    if (block < 2) rtc_regs_to_time(rtc);
}