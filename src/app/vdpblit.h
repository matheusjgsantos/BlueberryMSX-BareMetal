//
// vdpblit.h
//
// BlueberryMSX - bare-metal MSX emulator for Raspberry Pi (Circle)
//

#ifndef _msx_vdpblit_h
#define _msx_vdpblit_h

#include <circle/screen.h>
#include <circle/types.h>

// Initialize the blit target. Call once from the main task after screen init.
void VDPBlit_Init (CScreenDevice *pScreen);

// Framebuffer geometry cached by VDPBlit_Init, so overlays can draw straight
// into the screen buffer. nDepth is 16 (RGB565) or 32 (XRGB8888); nPitch is
// in bytes. Returns FALSE when VDPBlit_Init has not run (or the depth is
// unsupported), in which case pTarget is left untouched.
typedef struct
{
	void *pBuffer;
	int nPitch;
	int nWidth;
	int nHeight;
	int nDepth;
}
VDPBlitTarget;

boolean VDPBlit_GetTarget (VDPBlitTarget *pTarget);

// Re-blit the most recently rendered MSX frame without rendering it again.
// Used to restore the picture after an overlay has drawn over it.
void VDPBlit_Redraw (void);

// Summarize the last rendered source frame without reading VDP status ports.
void VDPBlit_GetDiagnostics (char *pBuffer, unsigned nSize);

// Return render/blit timing since the previous PERF read and reset the
// accumulators. Microseconds, measured with the 1 MHz system timer.
void VDPBlit_GetPerf (char *pBuffer, unsigned nSize);

// Frame-dump hook: pFunc(pRGB, width, height, nFrame, pUser) is called once per
// captured frame, before the blit. pRGB is width*height packed 8bpp RGB (not
// ARGB); the width is 256 or 512 (SCREEN 6/7) and the height is the active
// source height (192 or 212 for V9938 bitmap modes).
typedef void (*VDPBlitDumpFunc) (const unsigned char *pRGB,
                                 unsigned int nWidth,
                                 unsigned int nHeight,
                                 unsigned int nFrame,
                                 void *pUser);
void VDPBlit_SetDumpHook (VDPBlitDumpFunc pFunc, void *pUser);

// Render the current machine to packed RGB888 at its native size (256 or 512
// dots wide, 192 or 212 rows for V9938 bitmap modes). Call only while the
// emulation frame loop is stopped (the ALT+F10 core handoff does this).
// *pnWidth/*pnHeight receive the dimensions; the payload is
// *pnWidth * *pnHeight * 3 bytes.
boolean VDPBlit_CaptureRGB (void *pMachine, unsigned char *pRGB,
			    unsigned int nCapacity, unsigned int *pnWidth,
			    unsigned int *pnHeight);

#endif
