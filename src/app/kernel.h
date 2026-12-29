//
// kernel.h
//
// BlueberryMSX - bare-metal MSX emulator for Raspberry Pi (Circle)
//

#ifndef _msx_kernel_h
#define _msx_kernel_h

#include <circle/koptions.h>
#include <circle/devicenameservice.h>
#include <circle/screen.h>
#include <circle/serial.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/timer.h>
#include <circle/logger.h>
#include <circle/usb/usbhcidevice.h>
#include <circle/usb/usbkeyboard.h>
#include <circle/usb/usbserial.h>
#include <circle/usb/gadget/usbcdcgadget.h>
#include <circle/sched/scheduler.h>
#include <circle/fs/fat/fatfs.h>
#include <circle/memory.h>
#include <circle/multicore.h>
#include <circle/spinlock.h>
#include <circle/synchronize.h>
#include <SDCard/emmc.h>
#include <circle/types.h>
#include <vc4/vchiq/vchiqdevice.h>

extern "C"
{
#include <msx.h>
}

#include "teelog.h"
#include "ui_queue.h"
#include "hid_keydiff.h"
#include "sound.h"
#include "msxconfig.h"
#include "control.h"

enum TShutdownMode
{
	ShutdownNone,
	ShutdownHalt,
	ShutdownReboot
};

// Framebuffer geometry requested from the firmware (kernel.cpp ctor).
// The DSI panel's native mode; pinned so the per-frame blit cost never
// scales with whatever resolution the connected display reports as its
// preferred mode (an external HDMI monitor would otherwise hand us
// 1920x1080 and the emulator crawls - see the ctor comment).
#define MSX_FB_WIDTH	800
#define MSX_FB_HEIGHT	480

// Boot media the overlay menu can select. A disk selection is a pseudo-cart:
// it mounts the chosen image in drive A and boots with no cartridge.
enum TCartId
{
	CartMsxDiag = 0,	// MSX Diagnostics ("AB" 32K cartridge)
	CartSlots = 1,		// live msxbus: the physical RPMC cartridges
	CartRomFile = 2,	// ROM loaded from SD file
	CartDiskFile = 3,	// DSK image mounted in drive A, no cartridge
	TCartIdCount
};

// Keys the USB IRQ handler hands to the task context (never to the emulated
// MSX keyboard). Values are small integers so they fit the queue byte.
enum TUiKey
{
	UiKeyNone = 0,
	UiKeyF10,		// ALT+F10: capture frame and VDP state
	UiKeyF11,		// ALT+F11: toggle the ROM menu
	UiKeyF12,		// ALT+F12: reboot the machine
	UiKeyUp,
	UiKeyDown,
	UiKeyEnter,
	UiKeyEsc
};

	// Number of keys tracked by the auto-repeat filter: UiKeyF10..UiKeyEsc.
#define UI_KEY_COUNT 7

// Task-level USB plug-and-play pass interval. 250 ms is fast enough for hot
// plug and cheap enough to leave the console and the MSX task alone.
#define USB_POLL_INTERVAL_US 250000

class CKernel;
class CMsxTask;

// Multi-core partition (Circle has no scheduler-SMP: the cooperative
// scheduler and ALL peripheral IRQs - VCHIQ doorbell, USB, mailbox - are
// architecturally pinned to core 0). Therefore the heavy side moves to
// core 1: the emulator frame loop plus PSG synthesis run in Run(1),
// while core 0 keeps the Circle scheduler (VCHIQ service threads), the
// IRQs, USB plug-and-play and the newlib heap. This is what isolates
// the HDMI audio path: its VCHIQ/IRQ servicing no longer lands inside
// emulator frame windows.
#ifdef ARM_ALLOW_MULTI_CORE
class CMSXMultiCore : public CMultiCoreSupport
{
public:
	CMSXMultiCore (CKernel *pKernel)
	:	CMultiCoreSupport (CMemorySystem::Get ()),
		m_pKernel (pKernel)
	{
	}

	void Run (unsigned nCore);

private:
	CKernel *m_pKernel;
};
#endif

class CKernel
{
public:
	CKernel (void);
	~CKernel (void);

	boolean Initialize (void);
	TShutdownMode Run (void);

	MSX_Machine *GetMachine (void) const { return m_pMachine; }

	void SetPaused (boolean bPaused)   { m_bPaused = bPaused; }
	boolean IsPaused (void)           { return m_bPaused; }

	void SetInStep (boolean bInStep)   { m_bInStep = bInStep; }
	boolean IsInStep (void)           { return m_bInStep; }

	void RequestReset (void)           { m_bResetRequest = TRUE; }
	boolean TakeResetRequest (void);

	// Insert a disk without rebooting the machine. The core 1 UI performs a
	// synchronous SwapDisk() handoff; the core 0 control channel sets the
	// request flag and lets the frame loop perform the same handoff.
	void SwapDisk (void);
	void RequestDiskSwap (void)        { m_bDiskSwapRequest = TRUE; }
	boolean TakeDiskSwapRequest (void);
	boolean ClaimCore0DiskSwap (void);
	void FinishCore0DiskSwap (void)    { m_bDiskSwapDone = TRUE; }
	boolean IsCore0DiskSwapDone (void) const { return m_bDiskSwapDone; }
	void ClearCore0DiskSwapDone (void) { m_bDiskSwapDone = FALSE; }

	void RequestStep (void)            { m_bStepRequest = TRUE; }
	boolean TakeStepRequest (void);

	void IncFrames (void)              { m_nFrames++; }
	unsigned long long GetFrames (void) const { return m_nFrames; }

	// Recreate and re-initialize the MSX machine with the current cartridge.
	// Runs on core 0 now (the frame loop on core 1 hands resets over via
	// ArmCore0Reset/ClaimCore0Reset) because msx_destroy/msx_create use
	// the newlib heap, which only core 0 may touch.
	void DoReset (void);

	// Core 1 -> core 0 reset handoff. Core 1 arms it at the top of the
	// frame loop and spins on IsCore0ResetDone() until core 0 has
	// rebuilt the machine; each flag has a single writer per phase.
	void ArmCore0Reset (void)         { m_bResetArmed = TRUE; }
	boolean ClaimCore0Reset (void);
	void FinishCore0Reset (void)      { m_bResetDone = TRUE; }
	boolean IsCore0ResetDone (void) const { return m_bResetDone; }
	void ClearCore0ResetDone (void)   { m_bResetDone = FALSE; }
	void ArmCore0Capture (void)       { m_bCaptureArmed = TRUE; }
	boolean ClaimCore0Capture (void);
	void FinishCore0Capture (void)    { m_bCaptureDone = TRUE; }
	boolean IsCore0CaptureDone (void) const { return m_bCaptureDone; }
	void ClearCore0CaptureDone (void) { m_bCaptureDone = FALSE; }
	// TRUE when the last capture actually wrote its files. Core 1 must not
	// claim success just because the core-0 handoff completed.
	boolean IsCaptureWritten (void) const { return m_bCaptureWritten; }

	// Core 1 -> core 0 log flush handoff: the filesystem may only be touched
	// on core 0, so the MSX task asks the scheduler to write boot.log.
	void RequestLogFlush (void)       { m_bLogFlushReq = TRUE; }
	boolean TakeLogFlushRequest (void);
	// Core 1 -> core 0 floppy writeback handoff (filesystem is core 0 only).
	void RequestDiskFlush (void)      { m_bDiskFlushReq = TRUE; }
	boolean TakeDiskFlushRequest (void);

	// Core 1 release: set TRUE by Run() once the machine and the frame
	// loop object exist; CMSXMultiCore::Run(1) spins on it from the end
	// of Initialize() onward.
	boolean IsMsxGo (void) const      { return m_bMsxGo; }
	CMsxTask *GetMsxTask (void) const { return m_pMsxTask; }

	// Cartridge selection. SetCurrentCart() takes effect on the next
	// DoReset(), which is what booting a menu entry triggers.
	int  GetCurrentCart (void) const  { return m_nCurrentCart; }
	void SetCurrentCart (int nCart);
	const char *GetCartName (int nCart) const;
	int  GetMachineType (void) const { return m_Config.nMachine; }
	int  GetMachineOptionCount (void) const;
	const char *GetMachineOptionLabel (int nIndex) const;
	int  GetMachineOptionValue (int nIndex) const;
	int  GetMachineOptionSelected (void) const;
	void SelectMachine (int nMachine);

	// ROM-from-file cartridge (CartRomFile): path on the SD data partition
	// (e.g. "ROMS/GAME.ROM"). Applied on the next reset/load.
	#define MSX_ROM_PATH_MAX 260
	void SetRomPath (const char *pPath);
	const char *GetRomPath (void) const { return m_sRomPath; }
	// Runtime disk-image path used by LoadDisk(). This is intentionally not
	// written back to msx.ini, matching ROM FROM FILE semantics.
	void SetDiskPath (const char *pPath);
	const char *GetDiskPath (void) const { return m_Config.sDiskA; }

	// Choose a mapper for the ROM-from-file cartridge and persist it to
	// msx.ini (MsxMapper enum in msxconfig.h). Applied on next load.
	void SetCartMapper (int nMapper) { m_Config.nCartMapper = nMapper; }
	int  GetCartMapper (void) const  { return m_Config.nCartMapper; }
	const char *GetCartMapperName (void) const;

	// Overlay file browser: list ROMs under a directory on the data
	// partition. Returns the number of entries written (0 on failure).
	// Names are full paths, sorted; directories end with '/'.
	#define MSX_BROWSE_MAX 128
	int ListRomDirectory (const char *pDir, char (*pNames)[MSX_ROM_PATH_MAX], int nMax);
	int ListDiskDirectory (const char *pDir, char (*pNames)[MSX_ROM_PATH_MAX], int nMax);

	// Load m_sRomPath into machine slot 1 subslot 0 (mapper from config).
	boolean LoadCartRomFile (MSX_Machine *machine);

	// Audio output destination (MSX_OUTPUT_*). The menu (core 1) sets it
	// optimistically for the on-screen label and arms a request; the core 0
	// loop consumes it via TakeAudioDestRequest() and calls SetOutput(),
	// because the firmware control message blocks on VCHIQ completion -
	// something core 1 (no scheduler) must never wait on.
	int  GetAudioDest (void) const        { return m_nAudioDest; }
	const char *GetAudioDestLabel (void) const;
	void SetAudioDest (int nOutput);
	int  TakeAudioDestRequest (void);

	// UI event queue: pushed from the USB IRQ, popped from task context.
	void PushUiKey (unsigned nKey);
	int  PopUiKey (void);

	// Total UI events drained by the MSX task (diagnostic).
	unsigned GetUiEvents (void) const { return m_nUiEvents; }

	// Overlay menu state, readable from the USB IRQ so navigation keys can be
	// routed to the menu instead of the emulated keyboard.
	void SetOverlayOpen (boolean bOpen)  { m_bOverlayOpen = bOpen; }
	boolean IsOverlayOpen (void)         { return m_bOverlayOpen; }
	void SetOverlaySelection (int nSel)  { m_nOverlaySel = nSel; }
	int  GetOverlaySelection (void)      { return m_nOverlaySel; }

	// --- File browser (overlay) ---------------------------------------
	// The browser lists directories on the SD data partition and loads a
	// selected ROM. Filesystem access must stay on core 0, so core 1
	// requests a listing and spins on the completion flag (same handshake
	// shape as ArmCore0Reset). Navigation itself is pure memory.
	boolean IsBrowserOpen (void) const   { return m_bBrowserOpen; }
	int GetBrowserMode (void) const      { return m_nBrowserMode; }
	void BrowserClose (void)             { m_bBrowserOpen = FALSE; }
	void BrowserOpen (void);		// list the current/root dir and open for ROMs
	void BrowserOpenDisk (void);	// open the same browser filtered to .dsk
	void BrowserSetDir (const char *pDir);	// core 1: list dir (blocking)
	int  BrowserGetCount (void) const    { return m_nBrowserCount; }
	int  BrowserGetSelection (void) const{ return m_nBrowserSel; }
	void BrowserMove (int nDelta);
	// Selects the highlighted entry. Returns 0 none, 1 file loaded (browser
	// closed, reset requested), 2 descended into a directory.
	int  BrowserEnter (void);
	const char *BrowserGetDisplay (int nIdx) const;
	boolean BrowserAtRoot (void) const   { return m_sBrowserDir[0] == '\0'; }
	const char *BrowserGetDir (void) const { return m_sBrowserDir; }

	// Core 0 side of the listing handshake (called from the kernel loop).
	boolean ClaimBrowserList (void);
	void FinishBrowserList (void)        { m_bBrowserReqDone = TRUE; }

	// Write a preformatted line to the logger (UART + log ring buffer).
	void LogLine (const char *pText);

	// TRUE once the RPMC GPIO bus has been taken over. Disables the
	// serial beacon trick: GPIO 14/15 are IORQ/MREQ on the bus, so
	// nobody may touch the UART after MsxBus_Init().
	boolean IsMsxbusActive (void) const { return m_bMsxbusActive; }

	// TRUE when msx.ini diag=on: per-frame PPM frames and bus-counter (.STA)
	// files are written to the data partition. Off by default because those
	// SD writes stall the emulator (visible as periodic freezes).
	boolean IsDiagDump (void) const { return m_Config.bDiagDump; }

	// One-way serial kill switch: boot diagnostics and the AUD snapshots
	// are emitted first, then the MSX task turns this off for good so the
	// UART and logger cost nothing during play (user request: serial off
	// to save resources).
	void SetSerialEnabled (boolean bEnabled)	{ m_bSerialEnabled = bEnabled; }
	boolean IsSerialEnabled (void) const		{ return m_bSerialEnabled; }

	// printf-style logging with a cross-core spinlock held. CLogger/
	// CSerialDevice are NOT task safe: two writers shred each other's
	// lines and, because CSerialDevice::Write busy-waits on the shared
	// TX FIFO, each writer waits for the other's bytes. The old
	// yield-based lock would also be wrong on core 1 (no scheduler
	// there) and from IRQ context (cannot yield); a CSpinLock covers
	// both, plus serializes the CString heap use inside CLogger.
	void WriteLog (const char *pPrefix, const char *pFmt, ...);

	// Public entry point for C callbacks (e.g. msx_diag_cb in the core).
	void DiagLog (const char *pText);

	// Boot-time msx.ini handling: load the config, apply the log-mode and
	// (optional) cartridge-dump test. See msxconfig.h.
	void LoadMsxConfig (void);
	void FlushFileLog (void);
	// Load the C-BIOS ROM set for the configured machine from BIOS/ on the
	// SD data partition. A missing BIOS is fatal (returns FALSE).
	boolean LoadBios (void);
	// Attach the WD2793 to the disk-ROM subslot and load disk.drivea/driveb
	// (when set). A missing/unreadable image leaves an empty drive, not a
	// wedged FDC.
	boolean LoadDisk (void);
	// If a CBI USB floppy is present, copy its media into drive A. USB
	// enumeration itself must not touch media; the Circle defer patch makes
	// this the first readiness/read operation.
	boolean LoadUsbFloppyDisk (void);
	// Persist a dirty floppy image (core 0 only; called via the handoff).
	void FlushDisk (void);
	void MsxbusBringUp (void);
	void DumpCartridges (void);
	void ProbeMfrMapper (void);
	// Diagnostic: write the RPMC bus counters to an 8.3 file (MB<frame>.STA)
	// on the data partition. The file is padded to 128 KiB so the write takes
	// the proven multi-sector path (a ~1 KiB write hangs this Circle build).
	void DumpMsxbusDiag (unsigned long long nFrame, unsigned nTicks);
	// Route the emulated cartridge slots to the two physical RPMC connectors
	// (live reads/writes and port I/O). Called after msx_create/LoadBios
	// when msxbus=on; replaces the embedded-cart load.
	void AttachMsxbus (MSX_Machine *pMachine);

	// Write one native-height, 256-pixel RGB888 frame as a PPM on the SD card.
	void WriteFrame (const unsigned char *pFrame, unsigned int nWidth,
	                 unsigned int nHeight, unsigned int nFrameNo);
	void CaptureFrameAndVdp (void);
	// Create a capture file in the configured capture.dir, falling back to the
	// data-partition root when that directory cannot be used. Writes the
	// resulting path into pUsed and returns the FAT file handle (0 on failure).
	unsigned CreateCaptureFile (const char *pLeaf, char *pUsed, unsigned nUsedLen);

	// PSG activity since boot, for the serial log (writes, peak sample of the
	// last rendered frame, and frames dropped because the queue was full).
	void GetSoundStats (unsigned *pWrites, unsigned *pPeak, unsigned *pDropped) const;

	// AUD telemetry: total PSG clocks rendered and current device queue
	// level, for the one-shot AUD lines emitted before serial is disabled.
	unsigned long long GetSoundClockTotal (void) const;
	unsigned GetSoundQueueFrames (void) const;
	unsigned GetSoundPushedFrames (void) const;
	unsigned GetSoundPushUsMax (void) const;

	// Delivery health: lowest queue level ever seen at push time, pushes
	// that found an empty queue (firmware padded silence), and the level
	// servo's smoothed queue level (target = 40% of the queue).
	unsigned GetSoundQueueMin (void) const;
	unsigned GetSoundUnderruns (void) const;
	int GetSoundLevelEma (void) const;

	// Push one emulated frame of PSG audio. Called from the MSX task once per
	// emulated frame; never blocks, drops samples if the queue is full.
	void PushSound (MSX_Machine *machine);

	// Service the USB host: run plug-and-play and look for a HID keyboard.
	// Must be called from TASK_LEVEL. Returns TRUE if a keyboard is available.
	boolean UpdateUSB (void);
	void DetectUsbFloppy (void);

	CUSBKeyboardDevice *GetKeyboard (void) const { return m_pKeyboard; }

	// Remote control channel (USB CDC gadget on the SLAVE port, or the UART
	// when it is free). Commands are line-oriented; see control.h.
	boolean IsControlReady (void) const { return m_pCtrlSerial != 0; }
	boolean IsBoardRebootRequested (void) const { return m_bBoardReboot; }
	// The UART can carry the control protocol whenever the physical bus does
	// not own GPIO 14/15, even after the normal log kill switch has run.
	boolean IsUartControlAvailable (void) const
	{
		return !m_bMsxbusActive && !m_Config.bMsxbusEnable &&
		       !m_Config.bMsxbusDump;
	}

private:
	// Line-oriented control protocol: poll the transport from the core 0
	// loop, dispatch complete lines, and release timed key holds here.
	void PollControl (void);
	void ServiceControlTimers (void);
	void HandleControlLine (const char *pLine);
	void CtrlReply (const char *pText);
	void CtrlReleaseKey (int ec);
	void CtrlStopType (void);
	void PushRemoteUiKey (unsigned nKey);
	static void ControlLineHandler (const char *pLine, void *pArg);
	// Install the core host-services table (bus + diagnostics) on a freshly
	// created machine. The bus transport is installed separately, once the
	// physical RPMC bus is up (InstallBusCallbacks).
	void InstallHostCallbacks (MSX_Machine *pMachine);
	void InstallBusCallbacks (MSX_Machine *pMachine);

	// Draw one boot progress line on the framebuffer (overwritten by the
	// first emulated frame). Used to localize a boot stall without a UART.
	void BootStatus (const char *pText);

	static void KeyStatusHandlerRaw (unsigned char ucModifiers,
					const unsigned char RawKeys[6],
					void *pArg);

private:
	// this order must not change
	CKernelOptions	m_Options;
	CDeviceNameService	m_DeviceNameService;
	CScreenDevice	m_Screen;
	CSerialDevice	m_Serial;
	CTeeLogDevice	m_TeeLog;
	CExceptionHandler	m_ExceptionHandler;
	CInterruptSystem	m_Interrupt;
	CTimer		m_Timer;
	CVCHIQDevice	m_VCHIQ;
	CUSBHCIDevice	*m_pUSBController;
	CUSBKeyboardDevice * volatile m_pKeyboard;
	// CBI floppy (ufd1) or bulk-only mass storage (umsd1); both are CDevice
	// block devices with virtual Read/Write/Seek.
	CDevice *m_pUsbFloppy;
	boolean m_bUsbFloppyActive;
	CLogger		m_Logger;
	CScheduler	m_Scheduler;
	CActLED		m_ActLED;
	CEMMCDevice	m_EMMC;
	CFATFileSystem	m_FileSystem;
	boolean m_bFsMounted;

	MSX_Machine *m_pMachine;
	volatile boolean m_bPaused;
	volatile boolean m_bInStep;
	volatile boolean m_bResetRequest;
	volatile boolean m_bStepRequest;
	volatile boolean m_bDiskSwapRequest;  // core 0 -> core 1, control channel
	unsigned long long m_nFrames;

	// Task-level counters (diagnostics).
	volatile boolean m_bSerialEnabled;

	// Shared ROM/DSK directory listing (bDisk selects the extension filter).
	int ListMediaDirectory (const char *pDir,
				char (*pNames)[MSX_ROM_PATH_MAX], int nMax,
				int bDisk);

	// msx.ini settings and the log-mode plumbing they drive.
	MSXConfig m_Config;
	volatile boolean m_bFileLog;		// log=file|net: keep a FAT copy
	volatile boolean m_bMsxbusActive;	// GPIO 14/15 are IORQ/MREQ now
	char m_aLogFile [16384];		// captured WriteLog lines (file mode)
	unsigned m_nLogFileLen;

	unsigned m_nUiEvents;

	// UI hotkeys: filled by the USB IRQ (producer), drained by the MSX task.
	CUiQueue m_UiQueue;
	// Remote UI actions: single producer (core 0 control parser), same
	// consumer. Kept separate so the USB IRQ and the control channel never
	// touch the same queue indices.
	CUiQueue m_RemoteUiQueue;
	volatile boolean m_bOverlayOpen;
	int m_nOverlaySel;
	int m_nCurrentCart;
	int m_nResolvedMapper;		// mapper actually used for the loaded ROM
	char m_sRomPath[MSX_ROM_PATH_MAX];
	// Path of the image actually mounted in drive A. Kept separate from the
	// configured/pending m_Config.sDiskA so a browser selection cannot make
	// FlushDisk() write the old image over the newly selected file.
	char m_sActiveDiskPath[MSX_ROM_PATH_MAX];
	char m_sActiveDiskPathB[MSX_ROM_PATH_MAX];

	// Write one dirty image back to its file (or USB floppy for drive A).
	void FlushDiskDrive (int nDrive, const char *pPath, boolean bUsb);

	// File browser state (see the API above).
	volatile boolean m_bBrowserOpen;
	// 0 = ROM browser, 1 = disk browser; selects the extension filter and the
	// action taken when a file is chosen.
	int m_nBrowserMode;
	int m_nBrowserSel;
	int m_nBrowserCount;
	char m_sBrowserDir[MSX_ROM_PATH_MAX];
	char m_aBrowserNames[MSX_BROWSE_MAX][MSX_ROM_PATH_MAX];
	volatile int m_nBrowserReq;		// 0 none, 1 list requested
	volatile boolean m_bBrowserReqDone;
	char m_sBrowserReqDir[MSX_ROM_PATH_MAX];
	volatile int m_nAudioDest;	// destination shown in the menu
	volatile int m_nAudioDestReq;	// pending request for the core 0 loop

	// Remote control channel (see PollControl). m_pUsbGadget is null in
	// normal (USB host) builds; m_pCtrlSerial is resolved through the device
	// name service ("utty1") because the gadget creates it on enumeration.
	CDWUSBGadget *m_pUsbGadget;
	CUSBSerialDevice *m_pCtrlSerial;
	CONTROL_PARSER m_CtrlParser;
	volatile boolean m_bBoardReboot;

	// Timed remote key releases and the TYPE stream. Only the core 0 loop
	// touches these, so they need no synchronisation.
	struct TCtrlHold
	{
		int ec;
		unsigned nReleaseUs;
	};
	TCtrlHold m_aCtrlHolds [16];
	char m_sCtrlType [128];
	unsigned m_nCtrlTypeLen;
	unsigned m_nCtrlTypePos;
	unsigned m_nCtrlTypeNextUs;
	int m_nCtrlTypeEc;
	boolean m_bCtrlTypeShift;
	boolean m_bCtrlTypePressed;
	unsigned char m_aCtrlKeyDown [128];	// EC codes currently held remotely

	// USB HID key tracking: usage-based report diff, see hid_keydiff.h.
	CHidKeyDiff m_HidDiff;

	// What is currently asserted in the emulated MSX keyboard matrix, indexed
	// by HID usage code.
	unsigned char m_aKeyGuest [256];

	// Auto-repeat filter for the UI keys only (see KeyStatusHandlerRaw): the two
	// timestamps bracket the previous press, so a self-repeating keyboard cannot
	// toggle the menu once per repeat.
	unsigned m_aUiDownUs [UI_KEY_COUNT];
	unsigned m_aUiUpUs [UI_KEY_COUNT];

	// AY-3-8910 output (CVCHIQSoundBaseDevice with CHDMISoundBaseDevice
	// fallback). NULL when the sound device could not be created or
	// started; the emulator then runs silently.
	CMsxSound *m_pSound;

	// Multi-core partition (see CMSXMultiCore above). m_MultiCore must
	// be constructed last of the non-trivial members: CMultiCoreSupport
	// publishes the singleton used by the secondary cores.
#ifdef ARM_ALLOW_MULTI_CORE
	CMSXMultiCore	m_MultiCore;
#endif
	CMsxTask *m_pMsxTask;
	volatile boolean m_bMsxGo;
	volatile boolean m_bResetArmed;
	volatile boolean m_bResetDone;
	volatile boolean m_bDiskSwapArmed;    // core 1 -> core 0
	volatile boolean m_bDiskSwapDone;     // core 0 -> core 1
	volatile boolean m_bCaptureArmed;
	volatile boolean m_bCaptureDone;
	volatile boolean m_bCaptureWritten;
	volatile boolean m_bLogFlushReq;
	volatile boolean m_bDiskFlushReq;
	CSpinLock m_LogLock;
};

#endif
