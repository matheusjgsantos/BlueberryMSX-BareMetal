#ifndef MSX_RTC_H
#define MSX_RTC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* RP5C01-compatible real-time clock for MSX2.
 *
 * Ports: B4 = register/block latch, B5 = data (low nibble). The chip has
 * four 13-register blocks; block 0 is the clock, block 1 the alarm, and
 * blocks 2/3 are 4-bit battery-backed RAM. Reset policy: machine reset
 * loads the current host local time and clears the register latch; there is
 * no battery-file persistence yet. */
typedef struct MSX_RTC MSX_RTC;

MSX_RTC *msx_rtc_create(int64_t now);
void msx_rtc_destroy(MSX_RTC *rtc);
void msx_rtc_reset(MSX_RTC *rtc, int64_t now);
/* Test/utility hook: set the current time and refresh the registers. */
void msx_rtc_set_time(MSX_RTC *rtc, int64_t now);
/* port 0 = B4 (returns 0xFF), port 1 = B5 (data with high nibble 0xF0). */
uint8_t msx_rtc_read(MSX_RTC *rtc, unsigned port, int64_t now);
void msx_rtc_write(MSX_RTC *rtc, unsigned port, uint8_t value, int64_t now);

#ifdef __cplusplus
}
#endif

#endif /* MSX_RTC_H */