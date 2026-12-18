//
// vdpblit.cpp
//
// BlueberryMSX - bare-metal MSX emulator for Raspberry Pi (Circle)
//

#include "vdpblit.h"
#include "framebuffer_blit.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include <circle/timer.h>

extern "C"
{
#include <msx.h>
#include "tms9918.h"
#include "v9938.h"
}

#define MSX_WIDTH	256
#define MSX_MAX_WIDTH	512
#define MSX_MAX_HEIGHT	212

static void *s_pFrameBuffer = 0;
static int s_nDepth = 0;
static int s_nPitchBytes = 0;
static int s_nWidth = 0;
static int s_nHeight = 0;
static unsigned s_nSourceWidth = 256;
static unsigned s_nSourceHeight = 192;
static uint32_t s_TempFrame [MSX_MAX_WIDTH * MSX_MAX_HEIGHT];

static VDPBlitDumpFunc s_pDumpFunc = 0;
static void *s_pDumpUser = 0;
static unsigned long s_nFrame = 0;
static int s_nLastBlitOk = 0;

// Performance telemetry (microseconds), accumulated between PERF reads.
static unsigned s_nRenderUsTotal = 0;
static unsigned s_nRenderUsMax = 0;
static unsigned s_nBlitUsTotal = 0;
static unsigned s_nBlitUsMax = 0;
static unsigned s_nPerfFrames = 0;

static void RenderMachine (MSX_Machine *pMsx)
{
	if (pMsx->machineType == MSX_MACHINE_MSX2)
	{
		V9938 *pVdp = (V9938 *) pMsx->vdp;
		s_nSourceWidth = v9938_display_width (pVdp);
		s_nSourceHeight = v9938_render (pVdp, s_TempFrame,
		                                MSX_MAX_WIDTH * 4);
	}
	else
	{
		tms9918_render ((TMS9918 *) pMsx->vdp, s_TempFrame,
		                MSX_MAX_WIDTH * 4);
		s_nSourceWidth = MSX_WIDTH;
		s_nSourceHeight = 192;
	}
}

boolean VDPBlit_CaptureRGB (void *pMachine, unsigned char *pRGB,
			    unsigned int nCapacity, unsigned int *pnWidth,
			    unsigned int *pnHeight)
{
	if (pMachine == 0 || pRGB == 0 || pnWidth == 0 || pnHeight == 0)
		return FALSE;
	RenderMachine ((MSX_Machine *) pMachine);
	unsigned long nPixels = s_nSourceWidth * s_nSourceHeight;
	if (nCapacity < nPixels * 3)
		return FALSE;
	msx_pack_rgb888 (pRGB, s_TempFrame, MSX_MAX_WIDTH,
	                 (int) s_nSourceWidth, (int) s_nSourceHeight);
	*pnWidth = s_nSourceWidth;
	*pnHeight = s_nSourceHeight;
	return TRUE;
}

void VDPBlit_Init (CScreenDevice *pScreen)
{
	CBcmFrameBuffer *pFb = pScreen->GetFrameBuffer ();
	if (pFb == 0)
	{
		return;
	}

	s_nDepth = pFb->GetDepth ();
	if (s_nDepth != 16 && s_nDepth != 32) return;
	s_pFrameBuffer = (void *) pFb->GetBuffer ();
	s_nPitchBytes = pFb->GetPitch ();
	s_nWidth = pFb->GetWidth ();
	s_nHeight = pFb->GetHeight ();

	// The firmware may grant a different mode than requested (nearest
	// supported HDMI timing, alignment padding). Never blit wider than
	// the granted pitch: shrink the target instead so a mismatch
	// letterboxes the image instead of running rows into each other.
	int nMaxWidth = s_nPitchBytes / (s_nDepth / 8);
	if (nMaxWidth > 0 && s_nWidth > nMaxWidth)
	{
		s_nWidth = nMaxWidth;
	}
}

void VDPBlit_SetDumpHook (VDPBlitDumpFunc pFunc, void *pUser)
{
	s_pDumpFunc = pFunc;
	s_pDumpUser = pUser;
}

boolean VDPBlit_GetTarget (VDPBlitTarget *pTarget)
{
	if (s_pFrameBuffer == 0)
	{
		return FALSE;
	}

	pTarget->pBuffer = s_pFrameBuffer;
	pTarget->nPitch = s_nPitchBytes;
	pTarget->nWidth = s_nWidth;
	pTarget->nHeight = s_nHeight;
	pTarget->nDepth = s_nDepth;
	return TRUE;
}

void VDPBlit_Redraw (void)
{
	if (s_pFrameBuffer == 0)
	{
		return;
	}

	msx_blit_frame_letterboxed (s_pFrameBuffer, s_nWidth, s_nHeight, s_nPitchBytes,
			s_nDepth, s_TempFrame, MSX_MAX_WIDTH, (int) s_nSourceWidth,
			(int) s_nSourceHeight);
}

void VDPBlit_GetDiagnostics (char *pBuffer, unsigned nSize)
{
	unsigned nDifferent = 0;
	uint32_t nHash = 2166136261u;
	for (unsigned y = 0; y < s_nSourceHeight; y++)
	for (unsigned x = 0; x < s_nSourceWidth; x++)
	{
		uint32_t nRGB = s_TempFrame[y * MSX_MAX_WIDTH + x] & 0xFFFFFFu;
		if (nRGB != (s_TempFrame[0] & 0xFFFFFFu)) nDifferent++;
		nHash = (nHash ^ nRGB) * 16777619u;
	}

	unsigned long nFbDifferent = 0;
	unsigned long nFbHash = 2166136261u;
	if (s_pFrameBuffer != 0 && s_nWidth > 0 && s_nHeight > 0)
	{
		uint32_t nFirst = s_nDepth == 16
			? ((const uint16_t *) s_pFrameBuffer)[0]
			: ((const uint32_t *) s_pFrameBuffer)[0];
		for (int y = 0; y < s_nHeight; y++)
		{
			const unsigned char *pRow = (const unsigned char *) s_pFrameBuffer +
						    y * s_nPitchBytes;
			for (int x = 0; x < s_nWidth; x++)
			{
				uint32_t nPixel = s_nDepth == 16
					? ((const uint16_t *) pRow)[x]
					: ((const uint32_t *) pRow)[x];
				if (nPixel != nFirst) nFbDifferent++;
				nFbHash = (nFbHash ^ nPixel) * 16777619u;
			}
		}
	}
	snprintf (pBuffer, nSize,
		"VIDEO: ready=%u rgb0=%06X different=%u hash=%08X fb=%dx%d pitch=%d depth=%d blit=%d fbd=%lu fbh=%08lX",
		(unsigned) (s_pFrameBuffer != 0 && s_nFrame != 0),
		(unsigned) (s_TempFrame[0] & 0xFFFFFFu), nDifferent,
		(unsigned) nHash, s_nWidth, s_nHeight, s_nPitchBytes, s_nDepth,
		s_nLastBlitOk, nFbDifferent, nFbHash);
}

void VDPBlit_GetPerf (char *pBuffer, unsigned nSize)
{
	unsigned nFrames = s_nPerfFrames ? s_nPerfFrames : 1;
	snprintf (pBuffer, nSize,
	         "+PERF: frames=%u render_avg_us=%u render_max_us=%u "
	         "blit_avg_us=%u blit_max_us=%u fb=%dx%d",
	         s_nPerfFrames, s_nRenderUsTotal / nFrames, s_nRenderUsMax,
	         s_nBlitUsTotal / nFrames, s_nBlitUsMax, s_nWidth, s_nHeight);
	s_nRenderUsTotal = s_nRenderUsMax = 0;
	s_nBlitUsTotal = s_nBlitUsMax = 0;
	s_nPerfFrames = 0;
}

// Strong override of the weak hook in msx.c: called once per VDP frame.
extern "C" void msx_frame_render (void *pMachine)
{
	if (s_pFrameBuffer == 0)
	{
		return;
	}

	MSX_Machine *pMsx = (MSX_Machine *) pMachine;
	unsigned nRenderStart = CTimer::GetClockTicks ();
	RenderMachine (pMsx);
	unsigned nRenderEnd = CTimer::GetClockTicks ();
	unsigned nRenderUs = nRenderEnd - nRenderStart;
	s_nRenderUsTotal += nRenderUs;
	if (nRenderUs > s_nRenderUsMax) s_nRenderUsMax = nRenderUs;

	s_nFrame++;

	// Capture a handful of frames across the first ~15s to SD card (PPM).
	if (s_pDumpFunc != 0)
	{
		static const unsigned long s_nCaptureAt[] = {
			1, 30, 60, 90, 150, 300, 600, 900
		};
		for (unsigned i = 0; i < sizeof(s_nCaptureAt) / sizeof(s_nCaptureAt[0]); i++)
		{
			if (s_nFrame == s_nCaptureAt[i])
			{
				unsigned long nPixels = s_nSourceWidth * s_nSourceHeight;
				unsigned char *pRGB = (unsigned char *) malloc (nPixels * 3);
				if (pRGB == 0) break;
				msx_pack_rgb888 (pRGB, s_TempFrame, MSX_MAX_WIDTH,
				                 (int) s_nSourceWidth, (int) s_nSourceHeight);
				s_pDumpFunc (pRGB, (unsigned) s_nSourceWidth,
				             (unsigned) s_nSourceHeight,
				             (unsigned) s_nFrame, s_pDumpUser);
				free (pRGB);
				break;
			}
		}
	}

	unsigned nBlitStart = CTimer::GetClockTicks ();
	s_nLastBlitOk = msx_blit_frame_letterboxed (s_pFrameBuffer, s_nWidth, s_nHeight,
		       s_nPitchBytes, s_nDepth, s_TempFrame, MSX_MAX_WIDTH,
		       (int) s_nSourceWidth, (int) s_nSourceHeight);
	unsigned nBlitUs = CTimer::GetClockTicks () - nBlitStart;
	s_nBlitUsTotal += nBlitUs;
	if (nBlitUs > s_nBlitUsMax) s_nBlitUsMax = nBlitUs;
	s_nPerfFrames++;
}
