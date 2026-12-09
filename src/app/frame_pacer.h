#ifndef MSX_FRAME_PACER_H
#define MSX_FRAME_PACER_H

#include <stdint.h>

// Circle's microsecond clock wraps every ~71 minutes. Signed differences are
// valid while active frame intervals stay below half that range. Reset on pause.
enum { FRAME_TARGET_HZ = 60 };
typedef struct {
	uint32_t deadline;
	unsigned remainder;
	unsigned late;
	unsigned resync;
} FramePacer;

static inline void frame_pacer_reset (FramePacer *p, uint32_t nNow)
	{
		p->deadline = nNow;
		p->remainder = 0;
		p->late = p->resync = 0;
	}

static inline unsigned frame_pacer_finish_hz (FramePacer *p, uint32_t nNow, unsigned nHz)
	{
		// Carry fractional microseconds: nHz intervals total exactly one second.
		if (nHz == 0) nHz = FRAME_TARGET_HZ;
		p->deadline += 1000000 / nHz;
		p->remainder += 1000000 % nHz;
		if (p->remainder >= nHz)
		{
			p->deadline++;
			p->remainder -= nHz;
		}
		int32_t nRemaining = (int32_t) (p->deadline - nNow);
		if (nRemaining >= 0) return (unsigned) nRemaining;

		p->late++;
		// Bound catch-up to less than one frame. A long stall or sustained
		// overload must not accumulate an ever-growing timing debt.
		if (nRemaining <= -(int32_t) ((1000000 + nHz - 1) / nHz))
		{
			p->deadline = nNow;
			p->remainder = 0;
			p->resync++;
		}
		return 0;
	}

static inline unsigned frame_pacer_finish (FramePacer *p, uint32_t nNow)
	{
		return frame_pacer_finish_hz (p, nNow, FRAME_TARGET_HZ);
	}

#endif
