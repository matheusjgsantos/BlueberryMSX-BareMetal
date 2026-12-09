/* RP5C01 RTC: ports B4/B5, register/block selection, masks, time advance
 * and reset/persistence policy (MSX2 profile). */
#include "msx.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

static void rtc_write_reg(MSX_RTC *rtc, unsigned reg, uint8_t value,
                          time_t now)
{
    msx_rtc_write(rtc, 0, (uint8_t)reg, now);
    msx_rtc_write(rtc, 1, value, now);
}

static uint8_t rtc_read_reg(MSX_RTC *rtc, unsigned reg, time_t now)
{
    msx_rtc_write(rtc, 0, (uint8_t)reg, now);
    return msx_rtc_read(rtc, 1, now);
}

int main(void)
{
    MSX_Machine *m = msx_create_profile(MSX_MACHINE_MSX2);
    CHECK(m != NULL);
    CHECK(m->rtc != NULL);

    /* Bus-visible ports: B4 is write-only, B5 returns 4-bit data with the
     * high nibble set. */
    CHECK(m->bus.read_io(m->bus.ref, 0xB4) == 0xFF);
    CHECK((m->bus.read_io(m->bus.ref, 0xB5) & 0xF0) == 0xF0);
    m->bus.write_io(m->bus.ref, 0xB4, 0);
    m->bus.write_io(m->bus.ref, 0xB5, 5);
    CHECK(m->bus.read_io(m->bus.ref, 0xB5) == 0xF5);

    /* Register masks. */
    msx_rtc_write(m->rtc, 0, 1, 1000);
    msx_rtc_write(m->rtc, 1, 0x0F, 1000);
    CHECK(msx_rtc_read(m->rtc, 1, 1000) == 0xF7);
    msx_rtc_write(m->rtc, 0, 0, 1000);
    msx_rtc_write(m->rtc, 1, 0x0A, 1000);
    CHECK(msx_rtc_read(m->rtc, 1, 1000) == 0xFA);

    /* RAM blocks 2/3 are full 4-bit read/write; block 1 is masked. */
    msx_rtc_write(m->rtc, 0, 13, 1000);
    msx_rtc_write(m->rtc, 1, 2, 1000); /* block 2, timer disabled */
    rtc_write_reg(m->rtc, 0, 0x0A, 1000);
    CHECK(rtc_read_reg(m->rtc, 0, 1000) == 0xFA);
    msx_rtc_write(m->rtc, 0, 13, 1000);
    msx_rtc_write(m->rtc, 1, 1, 1000); /* block 1 */
    rtc_write_reg(m->rtc, 0, 0x0F, 1000);
    CHECK(rtc_read_reg(m->rtc, 0, 1000) == 0xF0); /* masked to zero */

    /* Mode register read, test/reset registers read 0xFF. */
    CHECK(rtc_read_reg(m->rtc, 13, 1000) == 0xF1);
    CHECK(rtc_read_reg(m->rtc, 14, 1000) == 0xFF);
    CHECK(rtc_read_reg(m->rtc, 15, 1000) == 0xFF);

    /* Time advances with the timer enabled and freezes when disabled. */
    msx_rtc_reset(m->rtc, 1000);
    uint8_t s0 = rtc_read_reg(m->rtc, 0, 1000) & 0x0F;
    uint8_t s1 = rtc_read_reg(m->rtc, 1, 1000) & 0x07;
    unsigned sec0 = s0 + 10 * s1;
    s0 = rtc_read_reg(m->rtc, 0, 1005) & 0x0F;
    s1 = rtc_read_reg(m->rtc, 1, 1005) & 0x07;
    unsigned sec1 = s0 + 10 * s1;
    CHECK((sec1 + 60 - sec0) % 60 == 5);

    msx_rtc_write(m->rtc, 0, 13, 1005);
    msx_rtc_write(m->rtc, 1, 0x00, 1005); /* timer disabled */
    s0 = rtc_read_reg(m->rtc, 0, 1010) & 0x0F;
    s1 = rtc_read_reg(m->rtc, 1, 1010) & 0x07;
    unsigned sec2 = s0 + 10 * s1;
    CHECK(sec2 == sec1);

    /* Reset restores the latch and timer mode; RAM blocks are preserved. */
    msx_rtc_write(m->rtc, 0, 13, 1010);
    msx_rtc_write(m->rtc, 1, 2, 1010);
    rtc_write_reg(m->rtc, 5, 0x09, 1010);
    msx_rtc_reset(m->rtc, 1010);
    CHECK(rtc_read_reg(m->rtc, 13, 1010) == 0xF8);
    msx_rtc_write(m->rtc, 0, 13, 1010);
    msx_rtc_write(m->rtc, 1, 2, 1010);
    CHECK(rtc_read_reg(m->rtc, 5, 1010) == 0xF9);

    msx_destroy(m);
    puts("PASS: MSX2 RP5C01 ports, blocks, masks, time and reset policy");
    return 0;
}