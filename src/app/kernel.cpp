//
// kernel.cpp
//
// BlueberryMSX - bare-metal MSX emulator for Raspberry Pi (Circle)
//

#include "kernel.h"
#include "msx_task.h"
#include "vdpblit.h"
#include "biosrom.h"
#include "msxdiag_roms.h"
#include "overlay.h"
#include "hid_keydiff.h"
#include "msxconfig.h"
#include "msxbus.h"
#include "cartdump.h"
#include "R800.h"

extern "C" {
#include <msx.h>
#include <msx_disk.h>
#include "tms9918.h"
#include "v9938.h"
}

#include <circle/string.h>
#include <circle/usb/usbhid.h>
#include <circle/machineinfo.h>
#include <circle/gpioclock.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <stdlib.h>

static const char *FromKernel = "kernel";

extern "C" void diag_uart (char c);

// HID usage codes for the keys the overlay menu needs. Arrow keys use the
// USB HID keyboard page values (see circle/usb/usbhid.h).
#define HID_F11		0x44
#define HID_F12		0x45
#define HID_F10		0x43
#define HID_RIGHT	0x4F
#define HID_LEFT	0x50
#define HID_DOWN	0x51
#define HID_UP		0x52
#define HID_ENTER	0x28
#define HID_ESC		0x29

// Keys the open overlay menu owns; they must not reach the emulated keyboard.
static bool IsMenuKey (unsigned char ucCode)
{
	return ucCode == HID_UP || ucCode == HID_DOWN
	    || ucCode == HID_ENTER || ucCode == HID_ESC;
}

// USB HID usage code -> MSX EC code, or -1 when unmapped.
// Usage values follow the USB HID keyboard page (see circle/usb/usbhid.h and
// the Linux evdev mapping); EC codes are the MSX ones from include/msx.h.
static int HidKeyToEC (unsigned char ucKey)
{
	switch (ucKey)
	{
	case 0x04: return MSX_EC_A;
	case 0x05: return MSX_EC_B;
	case 0x06: return MSX_EC_C;
	case 0x07: return MSX_EC_D;
	case 0x08: return MSX_EC_E;
	case 0x09: return MSX_EC_F;
	case 0x0A: return MSX_EC_G;
	case 0x0B: return MSX_EC_H;
	case 0x0C: return MSX_EC_I;
	case 0x0D: return MSX_EC_J;
	case 0x0E: return MSX_EC_K;
	case 0x0F: return MSX_EC_L;
	case 0x10: return MSX_EC_M;
	case 0x11: return MSX_EC_N;
	case 0x12: return MSX_EC_O;
	case 0x13: return MSX_EC_P;
	case 0x14: return MSX_EC_Q;
	case 0x15: return MSX_EC_R;
	case 0x16: return MSX_EC_S;
	case 0x17: return MSX_EC_T;
	case 0x18: return MSX_EC_U;
	case 0x19: return MSX_EC_V;
	case 0x1A: return MSX_EC_W;
	case 0x1B: return MSX_EC_X;
	case 0x1C: return MSX_EC_Y;
	case 0x1D: return MSX_EC_Z;

	case 0x1E: return MSX_EC_1;
	case 0x1F: return MSX_EC_2;
	case 0x20: return MSX_EC_3;
	case 0x21: return MSX_EC_4;
	case 0x22: return MSX_EC_5;
	case 0x23: return MSX_EC_6;
	case 0x24: return MSX_EC_7;
	case 0x25: return MSX_EC_8;
	case 0x26: return MSX_EC_9;
	case 0x27: return MSX_EC_0;

	case 0x28: return MSX_EC_RETURN;
	case 0x29: return MSX_EC_ESC;
	case 0x2A: return MSX_EC_BKSPACE;
	case 0x2B: return MSX_EC_TAB;
	case 0x2C: return MSX_EC_SPACE;
	case 0x2D: return MSX_EC_NEG;
	case 0x2E: return MSX_EC_LBRACK;
	case 0x2F: return MSX_EC_RBRACK;
	case 0x30: return MSX_EC_BKSLASH;
	case 0x31: return MSX_EC_CIRCFLX;	// non-US # / ~
	case 0x32: return MSX_EC_SEMICOL;
	case 0x33: return MSX_EC_AT;
	case 0x34: return MSX_EC_UNDSCRE;	// ` / accent
	case 0x35: return MSX_EC_COMMA;
	case 0x36: return MSX_EC_PERIOD;
	case 0x37: return MSX_EC_DIV;
	case 0x38: return MSX_EC_CAPS;

	case 0x3A: return MSX_EC_F1;
	case 0x3B: return MSX_EC_F2;
	case 0x3C: return MSX_EC_F3;
	case 0x3D: return MSX_EC_F4;
	case 0x3E: return MSX_EC_F5;

	case 0x4F: return MSX_EC_RIGHT;
	case 0x50: return MSX_EC_LEFT;
	case 0x51: return MSX_EC_DOWN;
	case 0x52: return MSX_EC_UP;

	case 0x53: return MSX_EC_JIKKOU;	// Katakana/Hiragana
	case 0x54: return MSX_EC_CODE;
	case 0x55: return MSX_EC_UNDSCRE;	// non-US \ and |
	case 0x56: return MSX_EC_TORIKE;
	case 0x57: return MSX_EC_TORIKE;
	case 0x58: return MSX_EC_JIKKOU;	// Henkan_Mode
	case 0x5A: return MSX_EC_NUMDIV;
	case 0x5B: return MSX_EC_NUMMUL;
	case 0x5C: return MSX_EC_NUMSUB;
	case 0x5D: return MSX_EC_NUMPER;
	case 0x5E: return MSX_EC_NUMADD;
	case 0x5F: return MSX_EC_NUM0;
	case 0x60: return MSX_EC_NUM1;
	case 0x61: return MSX_EC_NUM2;
	case 0x62: return MSX_EC_NUM3;
	case 0x63: return MSX_EC_NUM4;
	case 0x64: return MSX_EC_NUM5;
	case 0x65: return MSX_EC_NUM6;
	case 0x66: return MSX_EC_NUM7;
	case 0x67: return MSX_EC_NUM8;
	case 0x68: return MSX_EC_NUM9;
	}

	return -1;
}

// Load the C-BIOS ROM set for the configured machine from BIOS/ on the SD
// data partition (emmc1-2). The images used to be linked into msx.img in C
// code; they now ship on the card (cbios_main_msx1.rom etc.). A missing BIOS
// is fatal: the machine cannot boot without one.
boolean CKernel::LoadBios (void)
{
	char sErr[64];
	TMsxMachine machine = (TMsxMachine) m_Config.nMachine;
	CFATFileSystem *pFs = m_bFsMounted ? &m_FileSystem : 0;

	if (!Bios_Load (m_pMachine, pFs, machine, sErr, sizeof sErr))
	{
		char sBuf[128];
		snprintf (sBuf, sizeof sBuf, "FATAL: BIOS load failed: %s", sErr);
		LogLine (sBuf);

		// The MSX task (which normally owns the screen) has not started and
		// the file log is RAM-only, so without this the failure is a silent
		// blank screen. Draw the reason straight into the framebuffer.
		const char *pHint = pFs == 0
			? "Mount the SD data partition (emmc1-2)"
			: "Copy the C-BIOS ROMs into BIOS/ on the SD card";
		Overlay_ShowError ("BIOS LOAD FAILED", sErr, pHint);
		return FALSE;
	}

	WriteLog ("App", "Stage 10: C-BIOS loaded from SD BIOS/");
	LogLine ("C-BIOS loaded from SD (BIOS/)");
	return TRUE;
}

// Circle's FAT writer creates 8.3 directory entries. A long leaf name is
// still readable, but writing it back would rename it, so such images are
// mounted read-only instead. Directory components may keep their long names.
static boolean DiskLeafIs83 (const char *pPath)
{
	const char *pLeaf = strrchr (pPath, '/');
	pLeaf = pLeaf != 0 ? pLeaf + 1 : pPath;
	const char *pDot = strrchr (pLeaf, '.');
	if (pDot == 0)
	{
		size_t n = strlen (pLeaf);
		return n > 0 && n <= 8;
	}
	if (pDot == pLeaf || pDot[1] == '\0' || strchr (pLeaf, '.') != pDot)
	{
		return FALSE;
	}
	return (size_t) (pDot - pLeaf) <= 8 && strlen (pDot + 1) <= 3;
}

// Read a whole disk image into memory. The caller owns the returned buffer.
static unsigned char *ReadDiskImage (CFATFileSystem &rFs, const char *pPath,
				     unsigned *pSize, int *pOpened)
{
	*pSize = 0;
	*pOpened = 0;
	if (pPath == 0 || pPath[0] == '\0')
	{
		return 0;
	}

	unsigned hFile = rFs.FileOpen (pPath);
	if (hFile == 0)
	{
		return 0;
	}
	*pOpened = 1;

	unsigned nCap = 64 * 1024;
	unsigned char *pImage = (unsigned char *) malloc (nCap);
	if (pImage == 0)
	{
		rFs.FileClose (hFile);
		return 0;
	}
	for (;;)
	{
		if (*pSize == nCap)
		{
			if (nCap >= 2 * 1024 * 1024)
			{
				break;
			}
			unsigned nNew = nCap * 2;
			unsigned char *pNew = (unsigned char *) malloc (nNew);
			if (pNew == 0)
			{
				break;
			}
			memcpy (pNew, pImage, *pSize);
			free (pImage);
			pImage = pNew;
			nCap = nNew;
		}
		unsigned n = rFs.FileRead (hFile, pImage + *pSize, nCap - *pSize);
		if (n == 0 || n == 0xFFFFFFFF)
		{
			break;
		}
		*pSize += n;
	}
	rFs.FileClose (hFile);
	return pImage;
}

// Attach the National/WD2793 disk interface to the C-BIOS disk-ROM subslot.
// With no configured media the controller still responds, reporting an empty
// drive; this keeps C-BIOS from waiting forever on a floating register window.
boolean CKernel::LoadDisk (void)
{
	m_bUsbFloppyActive = FALSE;
	if (m_pMachine == 0 ||
	    (m_pMachine->machineType != MSX_MACHINE_MSX1 &&
	     m_pMachine->machineType != MSX_MACHINE_MSX2))
	{
		return TRUE;
	}

	m_sActiveDiskPath[0] = '\0';
	m_sActiveDiskPathB[0] = '\0';
	unsigned nSize = 0;
	int bOpened = 0;
	unsigned char *pImage = m_bFsMounted
		? ReadDiskImage (m_FileSystem, m_Config.sDiskA, &nSize, &bOpened) : 0;
	if (m_bFsMounted && m_Config.sDiskA[0] != '\0' && !bOpened)
	{
		char sBuf[192];
		snprintf (sBuf, sizeof sBuf, "DISK: cannot open %s (empty drive A)",
			 m_Config.sDiskA);
		LogLine (sBuf);
	}

	// MSX1/MSX2 C-BIOS disk ROMs live in slot 3-1. MSX2+ would use 3-3 with
	// music in 3-1, but that machine profile remains gated.
	boolean bWritable = m_Config.bDiskWrite;
	if (bWritable && nSize != 0 && !DiskLeafIs83 (m_Config.sDiskA))
	{
		LogLine ("DISK: long image name; mounting read-only (use an 8.3 leaf name for writeback)");
		bWritable = FALSE;
	}
	int nSubSlot = 1;
	if (!msx_disk_attach (m_pMachine, 3, nSubSlot, pImage, nSize, bWritable))
	{
		free (pImage);
		LogLine ("DISK: failed to attach WD2793");
		return FALSE;
	}
	free (pImage);
	if (nSize != 0)
	{
		strncpy (m_sActiveDiskPath, m_Config.sDiskA,
			 sizeof (m_sActiveDiskPath) - 1);
		m_sActiveDiskPath[sizeof (m_sActiveDiskPath) - 1] = '\0';
	}

	unsigned nSizeB = 0;
	int bOpenedB = 0;
	unsigned char *pImageB = m_bFsMounted
		? ReadDiskImage (m_FileSystem, m_Config.sDiskB, &nSizeB, &bOpenedB) : 0;
	if (m_bFsMounted && m_Config.sDiskB[0] != '\0' && !bOpenedB)
	{
		char sBuf[192];
		snprintf (sBuf, sizeof sBuf, "DISK: cannot open %s (empty drive B)",
			 m_Config.sDiskB);
		LogLine (sBuf);
	}
	boolean bWritableB = m_Config.bDiskWrite;
	if (bWritableB && nSizeB != 0 && !DiskLeafIs83 (m_Config.sDiskB))
	{
		LogLine ("DISK: long drive B image name; mounting read-only (use an 8.3 leaf name for writeback)");
		bWritableB = FALSE;
	}
	if (!msx_disk_attach_drive (m_pMachine, 1, 3, nSubSlot,
				    pImageB, nSizeB, bWritableB))
	{
		free (pImageB);
		LogLine ("DISK: failed to attach drive B");
		return FALSE;
	}
	free (pImageB);
	if (nSizeB != 0)
	{
		strncpy (m_sActiveDiskPathB, m_Config.sDiskB,
			 sizeof (m_sActiveDiskPathB) - 1);
		m_sActiveDiskPathB[sizeof (m_sActiveDiskPathB) - 1] = '\0';
		char sBuf[160];
		snprintf (sBuf, sizeof sBuf, "DISK: drive B = %s (%u bytes, %s)",
			 m_Config.sDiskB, nSizeB, bWritableB ? "writable" : "read-only");
		LogLine (sBuf);
	}

	if (nSize != 0)
	{
		char sBuf[160];
		snprintf (sBuf, sizeof sBuf, "DISK: drive A = %s (%u bytes, %s)",
			 m_Config.sDiskA, nSize, bWritable ? "writable" : "read-only");
		LogLine (sBuf);
	}
	else
	{
		LogLine ("DISK: drive A empty");
	}
	return TRUE;
}

boolean CKernel::LoadUsbFloppyDisk (void)
{
	if (m_pMachine == 0 || m_pUsbFloppy == 0)
	{
		return FALSE;
	}

	const unsigned nMax = 720u * 1024u;
	unsigned char *pImage = (unsigned char *) malloc (nMax);
	if (pImage == 0)
	{
		LogLine ("USB FLOPPY: image buffer allocation failed");
		return FALSE;
	}

	m_pUsbFloppy->Seek (0);
	unsigned nSize = 0;
	// USB floppy media can take several seconds to become ready after
	// enumeration/media insertion (the Linux host shows a capacity-change
	// window). Give it time before the first read.
	CTimer::Get ()->MsDelay (2000);
	while (nSize < nMax)
	{
		// Match the host's multi-sector READ(10) pattern; 4 KiB divides
		// all standard MSX floppy sizes.
		int n = m_pUsbFloppy->Read (pImage + nSize, 4096);
		if (n != 4096)
		{
			break;
		}
		nSize += 4096;
	}

	if (nSize != 360u * 1024u && nSize != 720u * 1024u)
	{
		free (pImage);
		LogLine ("USB FLOPPY: no readable standard floppy media (drive A empty)");
		return FALSE;
	}
	if (!msx_disk_attach (m_pMachine, 3, 1, pImage, nSize, 1))
	{
		free (pImage);
		LogLine ("USB FLOPPY: failed to attach drive A");
		return FALSE;
	}
	free (pImage);
	m_sActiveDiskPath[0] = '\0';
	m_bUsbFloppyActive = TRUE;
	char sBuf[96];
	snprintf (sBuf, sizeof sBuf, "USB FLOPPY: drive A = %u bytes (writable)", nSize);
	LogLine (sBuf);
	return TRUE;
}

// Persist one dirty floppy image. The whole raw image is rewritten because the
// C-BIOS driver does not expose sector-level writes to the host. This runs on
// core 0 only; the MSX task requests it through the cross-core handoff.
void CKernel::FlushDiskDrive (int nDrive, const char *pPath, boolean bUsb)
{
	if (!bUsb && (pPath == 0 || pPath[0] == '\0'))
	{
		return;
	}
	if (bUsb && m_pUsbFloppy == 0)
	{
		return;
	}

	unsigned nSize = 0;
	int bDirty = 0;
	const unsigned char *pImage = msx_disk_lock_image_drive (m_pMachine, nDrive,
								&nSize, &bDirty);
	if (pImage == 0)
	{
		return;
	}
	if (!bDirty || nSize == 0)
	{
		msx_disk_unlock_image_drive (m_pMachine, nDrive, 0);
		return;
	}

	unsigned nWritten = 0;
	if (bUsb)
	{
		m_pUsbFloppy->Seek (0);
		while (nWritten < nSize)
		{
			unsigned nChunk = nSize - nWritten >= 4096
					? 4096 : nSize - nWritten;
			int n = m_pUsbFloppy->Write (pImage + nWritten, nChunk);
			if (n != (int) nChunk)
			{
				break;
			}
			nWritten += nChunk;
		}
	}
	else
	{
		unsigned hFile = m_FileSystem.FileCreate (pPath);
		if (hFile == 0)
		{
			msx_disk_unlock_image_drive (m_pMachine, nDrive, 0);
			LogLine ("DISK: cannot create image for writeback");
			return;
		}
		while (nWritten < nSize)
		{
			unsigned n = m_FileSystem.FileWrite (hFile, pImage + nWritten,
				nSize - nWritten);
			if (n == 0 || n == 0xFFFFFFFF)
			{
				break;
			}
			nWritten += n;
		}
		m_FileSystem.FileClose (hFile);
	}
	int bOK = nWritten == nSize;
	msx_disk_unlock_image_drive (m_pMachine, nDrive, bOK);

	if (bOK)
	{
		if (!bUsb)
		{
			m_FileSystem.Synchronize ();
		}
		char sBuf[160];
		if (bUsb)
		{
			snprintf (sBuf, sizeof sBuf, "DISK: wrote %u bytes back to USB FLOPPY A:",
				 nWritten);
		}
		else
		{
			snprintf (sBuf, sizeof sBuf, "DISK: wrote %u bytes back to drive %c: %s",
				 nWritten, 'A' + nDrive, pPath);
		}
		LogLine (sBuf);
	}
	else
	{
		LogLine (bUsb ? "DISK: USB floppy writeback failed"
			      : "DISK: image writeback failed (image may be damaged)");
	}
}

void CKernel::FlushDisk (void)
{
	if (m_pMachine == 0 || !m_Config.bDiskWrite)
	{
		return;
	}

	if (m_bUsbFloppyActive)
	{
		FlushDiskDrive (0, 0, TRUE);
	}
	else if (m_bFsMounted)
	{
		FlushDiskDrive (0, m_sActiveDiskPath, FALSE);
	}
	if (m_bFsMounted)
	{
		FlushDiskDrive (1, m_sActiveDiskPathB, FALSE);
	}
}

// Load one of the embedded 32K cartridges into slot 1, subslot 0.
// A 32K MSX1 cart spans both the 4000-7FFF (R1) and 8000-BFFF (R2) regions:
//   file[0x0000-0x3FFF] -> data offset 0x4000 (magic at 0x4000 = "AB")
//   file[0x4000-0x7FFF] -> data offset 0x8000
// C-BIOS search_roms remaps R1/R2 to slot 1 on the fly when it finds the
// "AB" header, so the permanent slot map above stays C-BIOS-owned.
// The slot is cleared first so a previous cartridge cannot leave stale bytes.
static void msx_load_cart (MSX_Machine *machine, int nCart)
{
	const uint8_t *pRom;
	unsigned nRomSize;

	switch (nCart)
	{
	case CartMsxDiag:
		pRom = msxdiag_rom;
		nRomSize = msxdiag_rom_size;
		break;
	default:
		pRom = msxdiag_rom;
		nRomSize = msxdiag_rom_size;
		break;
	}

	if (nRomSize != 32768u)
	{
		return;
	}

	memset (machine->slots[1].subslots[0].data, 0, SLOT_MAX_SIZE);
	msx_load_data (machine, 1, 0, 0x4000, (uint8_t *) pRom, 16384);
	msx_load_data (machine, 1, 0, 0x8000, (uint8_t *) pRom + 16384, 16384);
}

// Load the ROM file selected by the overlay file browser into slot 1,
// subslot 0. MegaROM images (128 KiB and up, or an explicit mapper) are
// handed to the core's mapper engine with the image buffer ownership; plain
// ROMs are copied into the slot's 0x4000/0x8000 windows. Runs on core 0.
boolean CKernel::LoadCartRomFile (MSX_Machine *machine)
{
	if (machine == 0)
	{
		return FALSE;
	}
	if (!m_bFsMounted)
	{
		LogLine ("ROM: no SD filesystem; cannot load");
		return FALSE;
	}
	if (m_sRomPath[0] == '\0')
	{
		LogLine ("ROM: no file selected");
		return FALSE;
	}

	unsigned hFile = m_FileSystem.FileOpen (m_sRomPath);
	if (hFile == 0)
	{
		char sBuf[300];
		snprintf (sBuf, sizeof (sBuf), "ROM: cannot open %s", m_sRomPath);
		LogLine (sBuf);
		return FALSE;
	}

	// Grow-as-needed read (start 512 KiB, cap 16 MiB).
	unsigned nCap = 512 * 1024;
	uint8_t *pImg = (uint8_t *) malloc (nCap);
	if (pImg == 0)
	{
		m_FileSystem.FileClose (hFile);
		LogLine ("ROM: out of memory");
		return FALSE;
	}

	unsigned nRead = 0;
	for (;;)
	{
		if (nRead == nCap)
		{
			if (nCap >= 16 * 1024 * 1024)
			{
				break;
			}
			unsigned nNew = nCap * 2;
			uint8_t *pNew = (uint8_t *) malloc (nNew);
			if (pNew == 0)
			{
				break;
			}
			memcpy (pNew, pImg, nRead);
			free (pImg);
			pImg = pNew;
			nCap = nNew;
		}

		unsigned n = m_FileSystem.FileRead (hFile, pImg + nRead, nCap - nRead);
		if (n == 0 || n == 0xFFFFFFFF)
		{
			break;
		}
		nRead += n;
	}
	m_FileSystem.FileClose (hFile);

	if (nRead == 0)
	{
		free (pImg);
		LogLine ("ROM: empty or unreadable file");
		return FALSE;
	}

	if (machine->machineType == MSX_MACHINE_COLECOVISION)
	{
		unsigned nLoad = nRead > 0x8000 ? 0x8000 : nRead;
		memset (machine->coleco_memory + 0x10000, 0xFF, 0x8000);
		if (nLoad < 0x8000 && (nLoad & (nLoad - 1)) == 0)
		{
			for (unsigned off = 0; off < 0x8000; off += nLoad)
				memcpy (machine->coleco_memory + 0x10000 + off, pImg, nLoad);
		}
		else
			memcpy (machine->coleco_memory + 0x10000, pImg, nLoad);
		free (pImg);
		m_nResolvedMapper = MSX_MAPPER_NONE;
		LogLine ("COLECO: cartridge loaded in flat 32 KiB window");
		return TRUE;
	}

	// Resolve the mapper. AUTO: let the core's bank-select heuristic guess
	// (Konami, Konami-SCC, ASCII8, ...); images under 64KB come back NONE.
	// NOTE: do NOT strip the 16-byte 'AB' header. On MSX that header is the
	// first bytes of bank 0 / the 0x4000 window itself: the cartridge image
	// (and its dump file) starts with 'AB' at offset 0, which C-BIOS needs to
	// see at 0x4000 to recognise the cartridge.
	int nCfg = m_Config.nCartMapper;
	MSX_MapperType eMapper;
	switch (nCfg)
	{
	case MsxMapperAscii8:		eMapper = MSX_MAPPER_ASCII8;	break;
	case MsxMapperKonami:		eMapper = MSX_MAPPER_KONAMI;	break;
	case MsxMapperKonamiScc:	eMapper = MSX_MAPPER_KONAMI_SCC;	break;
	case MsxMapperNone:		eMapper = MSX_MAPPER_NONE;	break;
	default:			eMapper = msx_guess_mapper (pImg, nRead);
					break;
	}
	m_nResolvedMapper = eMapper;

	if (eMapper == MSX_MAPPER_NONE)
	{
		// Plain ROM: block 0 -> 0x4000, block 1 -> 0x8000.
		unsigned nBlk = nRead < 0x4000 ? nRead : 0x4000;
		msx_load_data (machine, 1, 0, 0x4000, pImg, (int) nBlk);
		if (nRead > 0x4000)
		{
			unsigned nBlk2 = nRead - 0x4000;
			if (nBlk2 > 0x4000)
			{
				nBlk2 = 0x4000;
			}
			msx_load_data (machine, 1, 0, 0x8000, pImg + 0x4000,
				       (int) nBlk2);
		}
		free (pImg);
	}
	else
	{
		// MegaROM: hand the image to the core (it owns the buffer now).
		msx_load_rom_image (machine, 1, 0, pImg, nRead, eMapper);
	}

	char sBuf[300];
	snprintf (sBuf, sizeof (sBuf), "ROM: loaded %s (%u bytes, mapper %s)",
		  m_sRomPath, nRead, GetCartMapperName ());
	LogLine (sBuf);
	return TRUE;
}

void CKernel::SetRomPath (const char *pPath)
{
	if (pPath == 0)
	{
		m_sRomPath[0] = '\0';
		return;
	}
	strncpy (m_sRomPath, pPath, sizeof (m_sRomPath) - 1);
	m_sRomPath[sizeof (m_sRomPath) - 1] = '\0';
}

void CKernel::SetDiskPath (const char *pPath)
{
	if (pPath == 0)
	{
		m_Config.sDiskA[0] = '\0';
		return;
	}
	strncpy (m_Config.sDiskA, pPath, sizeof (m_Config.sDiskA) - 1);
	m_Config.sDiskA[sizeof (m_Config.sDiskA) - 1] = '\0';
}

const char *CKernel::GetCartMapperName (void) const
{
	switch (m_Config.nCartMapper)
	{
	case MsxMapperAscii8:		return "ASCII8";
	case MsxMapperKonami:		return "KONAMI";
	case MsxMapperKonamiScc:	return "KONAMI-SCC";
	case MsxMapperNone:		return "NONE";
	default:
		// AUTO: report the mapper the heuristic actually chose.
		switch (m_nResolvedMapper)
		{
		case MSX_MAPPER_ASCII8:		return "AUTO:ASCII8";
		case MSX_MAPPER_KONAMI:		return "AUTO:KONAMI";
		case MSX_MAPPER_KONAMI_SCC:	return "AUTO:KONAMI-SCC";
		default:			return "AUTO:NONE";
		}
	}
}

int CKernel::ListRomDirectory (const char *pDir,
			       char (*pNames)[MSX_ROM_PATH_MAX], int nMax)
{
	return ListMediaDirectory (pDir, pNames, nMax, 0);
}

int CKernel::ListDiskDirectory (const char *pDir,
				char (*pNames)[MSX_ROM_PATH_MAX], int nMax)
{
	return ListMediaDirectory (pDir, pNames, nMax, 1);
}

// List a directory for the file browser. Directories are always included
// (with a trailing '/'); the leaf filter depends on the browser mode.
int CKernel::ListMediaDirectory (const char *pDir,
				 char (*pNames)[MSX_ROM_PATH_MAX], int nMax,
				 int bDisk)
{
	if (!m_bFsMounted || pNames == 0 || nMax <= 0)
	{
		return 0;
	}

	if (pDir == 0)
	{
		pDir = "";
	}

	int nCount = 0;
	for (unsigned nIndex = 0; nCount < nMax; nIndex++)
	{
		char sName[MSX_ROM_PATH_MAX];
		unsigned nSize = 0;
		boolean bDir = FALSE;
		if (!m_FileSystem.ListDir (pDir, nIndex, sName, sizeof (sName),
					   &nSize, &bDir))
		{
			break;
		}

		if (!bDir)
		{
			// Filter to the selected media type (case-insensitive).
			const char *pExt = strrchr (sName, '.');
			if (pExt == 0 || pExt[1] == '\0')
			{
				continue;
			}
			pExt++;
			if (bDisk)
			{
				if (strcasecmp (pExt, "dsk") != 0)
				{
					continue;
				}
			}
			else if (   strcasecmp (pExt, "rom") != 0
				 && strcasecmp (pExt, "bin") != 0
				 && strcasecmp (pExt, "mx1") != 0
				 && strcasecmp (pExt, "mx2") != 0
				 && strcasecmp (pExt, "col") != 0)
			{
				continue;
			}
		}

		char sFull[MSX_ROM_PATH_MAX];
		unsigned nDirLen = strlen (pDir);
		if (nDirLen > 0 && pDir[nDirLen - 1] != '/')
		{
			snprintf (sFull, sizeof (sFull), "%s/%s", pDir, sName);
		}
		else
		{
			snprintf (sFull, sizeof (sFull), "%s%s", pDir, sName);
		}

		if (bDir)
		{
			unsigned nLen = strlen (sFull);
			if (nLen + 2 < sizeof (sFull))
			{
				sFull[nLen] = '/';
				sFull[nLen + 1] = '\0';
			}
		}

		strncpy (pNames[nCount], sFull, MSX_ROM_PATH_MAX - 1);
		pNames[nCount][MSX_ROM_PATH_MAX - 1] = '\0';
		nCount++;
	}

	return nCount;
}

// --- File browser ----------------------------------------------------------

// Core 1: request a listing for pDir and block until core 0 has produced it.
// Filesystem access stays on core 0; navigation is pure memory afterwards.
void CKernel::BrowserSetDir (const char *pDir)
{
	strncpy (m_sBrowserReqDir, pDir != 0 ? pDir : "",
		 sizeof (m_sBrowserReqDir) - 1);
	m_sBrowserReqDir[sizeof (m_sBrowserReqDir) - 1] = '\0';
	m_bBrowserReqDone = FALSE;
	m_nBrowserReq = 1;
	DataMemBarrier ();
	while (!m_bBrowserReqDone)
	{
		// spin: core 0 lists the directory (short)
	}
}

// Core 1: open the browser on the remembered directory (root first time).
void CKernel::BrowserOpen (void)
{
	m_nBrowserMode = 0;
	BrowserSetDir (m_sBrowserDir);
	m_bBrowserOpen = TRUE;
}

void CKernel::BrowserOpenDisk (void)
{
	m_nBrowserMode = 1;
	BrowserSetDir (m_sBrowserDir);
	m_bBrowserOpen = TRUE;
}

void CKernel::BrowserMove (int nDelta)
{
	if (nDelta != 0 && m_nBrowserCount > 0)
	{
		m_nBrowserSel += nDelta;
		if (m_nBrowserSel < 0)
		{
			m_nBrowserSel = 0;
		}
		if (m_nBrowserSel >= m_nBrowserCount)
		{
			m_nBrowserSel = m_nBrowserCount - 1;
		}
	}
}

// Core 0: fill the browser list for m_sBrowserReqDir.
boolean CKernel::ClaimBrowserList (void)
{
	if (m_nBrowserReq != 1)
	{
		return FALSE;
	}
	m_nBrowserReq = 0;

	strncpy (m_sBrowserDir, m_sBrowserReqDir, sizeof (m_sBrowserDir) - 1);
	m_sBrowserDir[sizeof (m_sBrowserDir) - 1] = '\0';

	m_nBrowserCount = 0;
	if (m_sBrowserDir[0] != '\0')
	{
		strncpy (m_aBrowserNames[0], "..", MSX_ROM_PATH_MAX - 1);
		m_aBrowserNames[0][MSX_ROM_PATH_MAX - 1] = '\0';
		m_nBrowserCount = 1;
	}

	int nBase = m_nBrowserCount;
	int n = m_nBrowserMode == 1
		? ListDiskDirectory (m_sBrowserDir,
				    &m_aBrowserNames[nBase],
				    MSX_BROWSE_MAX - nBase)
		: ListRomDirectory (m_sBrowserDir,
				   &m_aBrowserNames[nBase],
				   MSX_BROWSE_MAX - nBase);
	if (n > 0)
	{
		m_nBrowserCount += n;
	}

	// Case-insensitive insertion sort of the real entries (".." stays first).
	for (int i = nBase + 1; i < m_nBrowserCount; i++)
	{
		char sKey[MSX_ROM_PATH_MAX];
		strncpy (sKey, m_aBrowserNames[i], sizeof (sKey) - 1);
		sKey[sizeof (sKey) - 1] = '\0';
		int j = i - 1;
		while (j >= nBase && strcasecmp (m_aBrowserNames[j], sKey) > 0)
		{
			strncpy (m_aBrowserNames[j + 1], m_aBrowserNames[j],
				 MSX_ROM_PATH_MAX - 1);
			j--;
		}
		strncpy (m_aBrowserNames[j + 1], sKey, MSX_ROM_PATH_MAX - 1);
		m_aBrowserNames[j + 1][MSX_ROM_PATH_MAX - 1] = '\0';
	}

	m_nBrowserSel = 0;
	return TRUE;
}

const char *CKernel::BrowserGetDisplay (int nIdx) const
{
	if (nIdx < 0 || nIdx >= m_nBrowserCount)
	{
		return "";
	}
	const char *pFull = m_aBrowserNames[nIdx];
	if (strcmp (pFull, "..") == 0)
	{
		return "..";
	}
	const char *pBase = strrchr (pFull, '/');
	if (pBase != 0 && pBase[1] != '\0')
	{
		return pBase + 1;
	}
	return pFull;
}

// Core 1: act on the highlighted entry.
int CKernel::BrowserEnter (void)
{
	if (m_nBrowserCount <= 0 || m_nBrowserSel < 0 ||
	    m_nBrowserSel >= m_nBrowserCount)
	{
		return 0;
	}

	const char *pName = m_aBrowserNames[m_nBrowserSel];

	char sClean[MSX_ROM_PATH_MAX];
	strncpy (sClean, pName, sizeof (sClean) - 1);
	sClean[sizeof (sClean) - 1] = '\0';

	if (strcmp (sClean, "..") == 0)
	{
		char sDir[MSX_ROM_PATH_MAX];
		strncpy (sDir, m_sBrowserDir, sizeof (sDir) - 1);
		sDir[sizeof (sDir) - 1] = '\0';
		unsigned nLen = strlen (sDir);
		if (nLen > 0 && sDir[nLen - 1] == '/')
		{
			sDir[--nLen] = '\0';
		}
		char *pSlash = strrchr (sDir, '/');
		if (pSlash == 0)
		{
			sDir[0] = '\0';
		}
		else
		{
			*pSlash = '\0';
		}
		BrowserSetDir (sDir);
		return 2;
	}

	unsigned nLen = strlen (sClean);
	if (nLen > 0 && sClean[nLen - 1] == '/')
	{
		sClean[--nLen] = '\0';
		BrowserSetDir (sClean);
		return 2;
	}

	// A file: select it and apply. A disk image is inserted into drive A
	// without rebooting so multi-disk games can continue; ALT+F12 performs
	// the requested reboot. ROM selection keeps its boot-on-select behavior.
	if (m_nBrowserMode == 1)
	{
		SetDiskPath (sClean);
		SetCurrentCart (CartDiskFile);
		m_bBrowserOpen = FALSE;
		m_bOverlayOpen = FALSE;
		return 3;
	}

	SetRomPath (sClean);
	SetCurrentCart (CartRomFile);
	m_bBrowserOpen = FALSE;
	m_bOverlayOpen = FALSE;
	RequestReset ();
	return 1;
}

// Diagnostic bridge: the core logs through this C function pointer, installed
// through msx_set_host_callbacks() with the CKernel as diag_ref. The core
// enforces diag_log_budget, so this is never called after the budget is
// exhausted.
extern "C" void msx_diag_cb (const char *line, void *opaque)
{
	CKernel *k = (CKernel *) opaque;
	if (k == 0) return;
	k->DiagLog (line);
}

CKernel::CKernel (void):
	// Framebuffer size: pin 800x480 (DSI native) unless options.txt says
	// otherwise. With width=0 Circle asks the firmware for the CONNECTED
	// display's preferred mode: the DSI panel reports 800x480 and runs at
	// full speed, but an external HDMI monitor reports its native mode
	// (e.g. 1920x1080); scaling the active source (256x192 or 512x212)
	// into a large framebuffer every frame costs ~5x the pixel work, which is
	// what made everything slow on HDMI while DSI was perfect. The firmware
	// picks a supported timing for sinks that cannot do 800x480 exactly;
	// VDPBlit_Init clamps the target to the granted pitch.
	m_Screen (m_Options.GetWidth () ? m_Options.GetWidth () : MSX_FB_WIDTH,
		  m_Options.GetHeight () ? m_Options.GetHeight () : MSX_FB_HEIGHT),
	m_TeeLog (&m_Serial),
	m_Timer (&m_Interrupt),
	m_VCHIQ (CMemorySystem::Get (), &m_Interrupt),
	m_pUSBController (nullptr),
	m_pKeyboard (nullptr),
	m_pUsbFloppy (nullptr),
	m_bUsbFloppyActive (FALSE),
	m_Logger (m_Options.GetLogLevel (), &m_Timer),
	m_EMMC (&m_Interrupt, &m_Timer, &m_ActLED),
	m_bFsMounted (FALSE),
	m_pMachine (0)
	, m_bPaused (FALSE)
	, m_bInStep (FALSE)
	, m_bResetRequest (FALSE)
	, m_bStepRequest (FALSE)
	, m_bDiskSwapRequest (FALSE)
	, m_nFrames (0)
	, m_bSerialEnabled (TRUE)
	, m_bFileLog (FALSE)
	, m_bMsxbusActive (FALSE)
	, m_nLogFileLen (0)
	, m_nUiEvents (0)
	, m_bOverlayOpen (FALSE)
	, m_nOverlaySel (0)
	, m_nCurrentCart (CartSlots)
	, m_nResolvedMapper (MSX_MAPPER_NONE)
	, m_bBrowserOpen (FALSE)
	, m_nBrowserMode (0)
	, m_nBrowserSel (0)
	, m_nBrowserCount (0)
	, m_nBrowserReq (0)
	, m_bBrowserReqDone (FALSE)
	, m_nAudioDest (MSX_OUTPUT_AUTO)
	, m_nAudioDestReq (-1)
	, m_pSound (0)
#ifdef ARM_ALLOW_MULTI_CORE
	, m_MultiCore (this)
#endif
	, m_pMsxTask (0)
	, m_bMsxGo (FALSE)
	, m_bResetArmed (FALSE)
	, m_bResetDone (FALSE)
	, m_bDiskSwapArmed (FALSE)
	, m_bDiskSwapDone (FALSE)
	, m_bCaptureArmed (FALSE)
	, m_bCaptureDone (FALSE)
	, m_bCaptureWritten (FALSE)
	, m_bLogFlushReq (FALSE)
	, m_bDiskFlushReq (FALSE)
{
	diag_uart ('9');	// all member ctors (incl. m_VCHIQ) completed

#if RASPPI == 4
	// The CM4S has no 3.5 mm jack, and Circle's AUTO audio destination does
	// not drive HDMI on this module. Default to explicit HDMI so audio works
	// without opening the overlay menu.
	if (CMachineInfo::Get ()->GetMachineModel () == MachineModelCM4S)
	{
		m_nAudioDest = MSX_OUTPUT_HDMI;
		m_nAudioDestReq = MSX_OUTPUT_HDMI;
	}
#endif

	m_sRomPath[0] = '\0';
	m_sActiveDiskPath[0] = '\0';
	m_sActiveDiskPathB[0] = '\0';
	m_sBrowserDir[0] = '\0';
	m_sBrowserReqDir[0] = '\0';

	UiQueue_Init (&m_UiQueue);
	UiQueue_Init (&m_RemoteUiQueue);
	ControlParser_Init (&m_CtrlParser);
	m_pUsbGadget = nullptr;
	m_pCtrlSerial = nullptr;
	m_bBoardReboot = FALSE;
	memset (m_aCtrlHolds, 0, sizeof (m_aCtrlHolds));
	m_sCtrlType[0] = '\0';
	m_nCtrlTypeLen = 0;
	m_nCtrlTypePos = 0;
	m_nCtrlTypeNextUs = 0;
	m_nCtrlTypeEc = MSX_EC_NONE;
	m_bCtrlTypeShift = FALSE;
	m_bCtrlTypePressed = FALSE;
	memset (m_aCtrlKeyDown, 0, sizeof (m_aCtrlKeyDown));

	// Key tracking tables: no key is held at boot.
	HidKeyDiff_Init (&m_HidDiff);
	memset (m_aKeyGuest, 0, sizeof (m_aKeyGuest));
	memset (m_aUiDownUs, 0, sizeof (m_aUiDownUs));
	memset (m_aUiUpUs, 0, sizeof (m_aUiUpUs));
	memset (m_aLogFile, 0, sizeof (m_aLogFile));

	diag_uart ('8');	// ctor body completed, about to return
}

CKernel::~CKernel (void)
{
}

boolean CKernel::Initialize (void)
{
	boolean bOK = TRUE;

	diag_uart ('1');

	if (bOK)
	{
		bOK = m_Screen.Initialize ();
	}

	diag_uart ('2');

	if (bOK)
	{
		bOK = m_Serial.Initialize (115200);
	}

	if (bOK)
	{
		bOK = m_Logger.Initialize (&m_TeeLog);
	}

	if (bOK)
	{
		WriteLog ("App", "Stage 1: Hardware Initialized");
	}

	if (bOK)
	{
		bOK = m_Interrupt.Initialize ();
	}

	if (bOK)
	{
		WriteLog ("App", "Stage 2: Interrupts Initialized");
	}

	if (bOK)
	{
		bOK = m_Timer.Initialize ();
	}

	if (bOK)
	{
		WriteLog ("App", "Stage 3: Timer Initialized");
	}

	// VCHIQ: firmware mailbox interface for the audio (and video) service.
	// Required by CVCHIQSoundBaseDevice (sound path to headphone jack + HDMI).
	// A failure is not fatal: sound then falls back to the direct HDMI path.
	if (bOK)
	{
		if (m_VCHIQ.Initialize ())
		{
			WriteLog ("App", "Stage 3b: VCHIQ initialized");
		}
		else
		{
			LogLine ("VCHIQ: init failed, sound falls back to direct HDMI");
		}
	}

	// USB: host controller (keyboard) or device controller (CDC gadget on
	// the SLAVE port). The choice comes from cmdline.txt (usbmode=gadget)
	// because CKernelOptions is parsed before this runs and Circle's USB
	// host and gadget drivers cannot own the single OTG core at once.
	if (bOK)
	{
		const char *pUsbMode = m_Options.GetAppOptionString ("usbmode", "host");
		if (pUsbMode != 0 && strcmp (pUsbMode, "gadget") == 0)
		{
			WriteLog ("App", "Stage 4a: Creating USB CDC gadget");
			// 0x1d6b/0x0104 is the standard Linux Foundation CDC-ACM
			// gadget ID; the host binds cdc_acm and exposes /dev/ttyACM0.
			m_pUsbGadget = new CUSBCDCGadget (&m_Interrupt, 0x1D6B, 0x0104);
			if (m_pUsbGadget != nullptr && m_pUsbGadget->Initialize ())
			{
				WriteLog ("App", "Stage 4: USB CDC gadget initialized (SLAVE)");
			}
			else
			{
				WriteLog ("App", "Stage 4: USB CDC gadget init failed");
			}
		}
		else
		{
			WriteLog ("App", "Stage 4a: Creating USB controller");
			m_pUSBController = new CUSBHCIDevice(&m_Interrupt, &m_Timer, TRUE);
			WriteLog ("App", "Stage 4b: USB controller created");
			if (m_pUSBController != nullptr)
			{
				WriteLog ("App", "Stage 4c: Initializing USB controller");
				// Scan devices disabled: enumeration of the CH340 USB-serial console
				// adapter deadlocks in a blocking transfer (no IRQ for interrupt IN
				// endpoints). Devices are discovered later via UpdatePlugAndPlay().
				if (m_pUSBController->Initialize (FALSE))
				{
					WriteLog ("App", "Stage 4: USB Initialized");
				}
				else
				{
					WriteLog ("App", "Stage 4: USB Initialize failed");
				}
			}
			else
			{
				WriteLog ("App", "Stage 4: USB controller alloc failed");
			}
		}
	}
	else
	{
		WriteLog ("App", "Stage 4: Skipped (previous init failed)");
	}

	WriteLog ("App", "Stage 5: Network not present in this build");

	// SD card DATA partition (2nd VFAT, "emmc1-2") for msx.ini,
	// boot.log, CART*.ROM and frame dumps - non-fatal if unavailable.
	// This MUST NOT be the boot partition (emmc1-1): writing there
	// corrupts the boot files, so the data partition is the only
	// filesystem this build ever opens.
	{
		CDevice *pPartition = m_EMMC.Initialize ()
			? m_DeviceNameService.GetDevice ("emmc1-2", TRUE)
			: 0;

		if (   pPartition != 0
		    && (m_FileSystem.Mount (pPartition) != 0))
		{
			m_bFsMounted = TRUE;
			m_Logger.Write (FromKernel, LogNotice, "SD data partition mounted: emmc1-2");
		}
		else
		{
			m_Logger.Write (FromKernel, LogNotice, "SD data partition not available - no file log/dumps");
		}
	}

	// Multi-core support has to be initialized last (doc/multicore.txt):
	// the secondary cores start here, run CMultiCoreSupport::Run(nCore)
	// and immediately spin on IsMsxGo() until Run() has built the machine.
#ifdef ARM_ALLOW_MULTI_CORE
	if (bOK)
	{
		bOK = m_MultiCore.Initialize ();
		if (bOK)
		{
			WriteLog ("App", "Stage 5b: secondary cores started (ARM_ALLOW_MULTI_CORE)");
		}
	}
#endif

	return bOK;
}

TShutdownMode CKernel::Run (void)
{
	{
		char sBoot[128];
		snprintf (sBoot, sizeof sBoot,
			  "BlueberryMSX boot: RASPPI=%d build %s %s",
			  RASPPI, __DATE__, __TIME__);
		BootStatus (sBoot);
	}

	// msx.ini must be applied before anything else logs or touches the
	// RPMC bus: on a msxbus machine the UART shares GPIO 14/15 with
	// IORQ/MREQ, so logging mode and the bus are the same decision.
	LoadMsxConfig ();

	// Optional boot cartridge-dump test (Milestone A). Bus assumed after
	// this point until the machine is torn down for reboot.
	if (m_Config.nMachine != 3 && (m_Config.bMsxbusEnable || m_Config.bMsxbusDump))
	{
		MsxbusBringUp ();
	}
	if (m_Config.nMachine != 3 && m_Config.bMsxbusDump)
	{
		DumpCartridges ();
	}
	if (m_Config.nMachine != 3 && m_Config.bMfrProbe)
	{
		ProbeMfrMapper ();
	}

	WriteLog (FromKernel, "BlueberryMSX: Circle MSX emulator compiled %s %s", __DATE__, __TIME__);

	WriteLog ("App", "Stage 6: Run started");

	VDPBlit_Init (&m_Screen);
	if (m_Config.bDiagDump)
	{
		// Diagnostic frame capture writes a ~147 KB PPM per capture and
		// stalls the emulator; only when msx.ini asks for it.
		VDPBlit_SetDumpHook (
			[](const unsigned char *pRGB, unsigned nWidth, unsigned nHeight,
			   unsigned nFrame, void *pUser)
			{
				((CKernel *) pUser)->WriteFrame (pRGB, nWidth, nHeight,
				                                 nFrame);
			},
			this);
	}

	WriteLog ("App", "Stage 7: VDP blit initialized");
	BootStatus ("boot: video boot status ready");

	// Early boot.log checkpoint: persist Stages 1-7 before the sound/VCHIQ
	// init below (that init is the suspected hang point on a wrong-arch
	// addon mix), so a boot that stops here still leaves a log on the card.
	FlushFileLog ();

	// PSG sound: CVCHIQSoundBaseDevice routes through the firmware audio
	// service to whichever output is connected (headphone jack or HDMI);
	// it falls back to the direct CHDMISoundBaseDevice (HDMI only) if the
	// VCHIQ path cannot start. If both fail the emulator keeps running,
	// just silently.
	m_pSound = new CMsxSound (&m_VCHIQ, &m_Interrupt);
	if (m_pSound != 0 && m_pSound->Start ())
	{
		WriteLog ("App", "Stage 7b: sound device started (%s, %u Hz)",
			  m_pSound->GetDeviceName (), MSX_SOUND_SAMPLE_RATE);
	}
	else
	{
		LogLine ("SOUND: device unavailable, continuing without audio");
	}

	if (!Overlay_Init ())
	{
		LogLine ("UI: overlay unavailable (no framebuffer target)");
	}
	else
	{
		LogLine ("UI: overlay ready");
	}

	LogLine ("msx_create() starting...");
	WriteLog ("App", "Stage 8: msx_create starting");
	m_pMachine = msx_create_profile (m_Config.nMachine == 0
		? MSX_MACHINE_MSX1 : (m_Config.nMachine == 3
		? MSX_MACHINE_COLECOVISION : MSX_MACHINE_MSX2));
	WriteLog ("App", "Stage 9: msx_create returned");
	if (!m_pMachine)
	{
		LogLine ("FATAL: msx_create() failed");
		return ShutdownHalt;
	}
	InstallHostCallbacks (m_pMachine);
	BootStatus ("boot: machine created");
	{
		char sBuf[96];
		snprintf (sBuf, sizeof(sBuf), "msx_create() succeeded at %p", (void*)m_pMachine);
		LogLine (sBuf);
	}

	if (!LoadBios ())
	{
		return ShutdownHalt;
	}
	BootStatus ("boot: C-BIOS loaded");

	if (!LoadDisk ())
	{
		LogLine ("FATAL: disk initialization failed");
		return ShutdownHalt;
	}

	if (m_pMachine->machineType == MSX_MACHINE_COLECOVISION)
	{
		if (m_nCurrentCart == CartRomFile && !LoadCartRomFile (m_pMachine))
			LogLine ("COLECO: cartridge load failed; booting BIOS only");
		else if (m_nCurrentCart != CartRomFile)
			LogLine ("COLECO: select ROM FROM FILE to load a game");
	}
	else if (m_nCurrentCart == CartSlots && m_Config.bMsxbusEnable)
	{
		// Live mode: the cartridges are the real ones on the RPMC board.
		AttachMsxbus (m_pMachine);
		LogLine ("MSXBUS: live cartridges attached (SLOTS)");
	}
	else if (m_nCurrentCart == CartRomFile)
	{
		if (!LoadCartRomFile (m_pMachine))
		{
			LogLine ("ROM: load failed; booting without a cartridge");
		}
	}
	else if (m_nCurrentCart == CartDiskFile)
	{
		// Disk boot: no cartridge in the emulated slots, drive A holds the
		// selected image. Log the path so the serial log shows the media.
		char sBuf[192];
		snprintf (sBuf, sizeof sBuf, "DISK: booting drive A from %s",
			 m_Config.sDiskA[0] != '\0' ? m_Config.sDiskA : "(none)");
		LogLine (sBuf);
	}
	else if (m_nCurrentCart == CartSlots)
	{
		// The SLOTS entry means physical cartridges only when the RPMC bus
		// is enabled; with msxbus=off it must boot the machine with no cart,
		// not the embedded diagnostic ROM.
		LogLine ("CART: no physical cartridge (msxbus off)");
	}
	else
	{
		msx_load_cart (m_pMachine, m_nCurrentCart);
		char sBuf[96];
		snprintf (sBuf, sizeof(sBuf),
			"Cart %s in slot1s0: [0x4000]=0x%02X [0x4001]=0x%02X init=0x%04X",
			GetCartName (m_nCurrentCart),
			m_pMachine->slots[1].subslots[0].data[0x4000],
			m_pMachine->slots[1].subslots[0].data[0x4001],
			(m_pMachine->slots[1].subslots[0].data[0x4003] << 8) | m_pMachine->slots[1].subslots[0].data[0x4002]);
		LogLine (sBuf);
	}

	WriteLog ("App", "Stage 11: cartridge loaded");
	BootStatus ("boot: cartridge ready");

	{
		char sBuf[96];
		snprintf (sBuf, sizeof(sBuf), "C-BIOS loaded: [0x0000]=0x%02X",
			 m_pMachine->bus.read_mem (m_pMachine->bus.ref, 0x0000));
		LogLine (sBuf);
	}

	WriteLog ("App", "Stage 12: Scanning USB devices");

	// Enumerate the USB device tree *before* the MSX task exists. The DWHCI
	// blocking transfers spin (libusb is built without NO_BUSY_WAIT, which is
	// required because the DWHCI locks are IRQ-context CSpinLocks). Doing the
	// scan here means nothing can be starved by the busy wait, and the HID
	// keyboard is known to the app before the first MSX frame.
	if (m_pUSBController != nullptr)
	{
		for (unsigned nScan = 1; nScan <= 4; nScan++)
		{
			WriteLog ("App", "USB scan %u start", nScan);
			m_pUSBController->UpdatePlugAndPlay ();
			WriteLog ("App", "USB scan %u done", nScan);

			if (UpdateUSB ())
			{
				break;
			}

			m_Timer.MsDelay (100);
		}
	}
	DetectUsbFloppy ();

	if (m_pUsbGadget != 0)
	{
		LogLine ("USB: CDC gadget control channel on SLAVE");
	}
	else
	{
		LogLine (m_pKeyboard != 0 ? "USB keyboard ready" : "USB keyboard not found");
	}

	WriteLog ("App", "Stage 13: Creating MSX task");
	m_pMsxTask = new CMsxTask (this);
	WriteLog ("App", "Stage 14: MSX task created");
	BootStatus ("boot: releasing emulation core");

	// Release core 1 into the frame loop: it has been spinning on this
	// flag since CMultiCoreSupport::Initialize(). The barrier publishes
	// m_pMsxTask and everything built above before the flag is visible.
	DataMemBarrier ();
	m_bMsxGo = TRUE;

	WriteLog ("App", "Stage 15: Entering scheduler loop");

	// Continue USB plug-and-play from task level for hot-plugged devices.
	// Rate limited: the old every-30-yields pass logged two lines each time,
	// which saturated the 115200 baud console and starved the MSX task.
	unsigned nLastUSBPoll = 0;
	for (;;)
	{
		// Resets run on core 0: msx_destroy/msx_create use the newlib
		// heap (syscalls.cpp _sbrk), and the frame loop on core 1 never
		// allocates, so the newlib heap stays single-core by design.
		if (ClaimCore0Reset ())
		{
			DoReset ();
			FinishCore0Reset ();
		}

		// Insert a disk without destroying the running machine. Core 1 is
		// spinning in SwapDisk(), so the old image can be flushed and the
		// new one attached while the CPU/VDP state stays intact.
		if (ClaimCore0DiskSwap ())
		{
			FlushDisk ();
			if (!LoadDisk ())
			{
				LogLine ("DISK: image swap failed");
			}
			else
			{
				LogLine ("DISK: image swapped; ALT+F12 reboots");
			}
			DataMemBarrier ();
			FinishCore0DiskSwap ();
		}

		if (ClaimCore0Capture ())
		{
			CaptureFrameAndVdp ();
			FinishCore0Capture ();
		}

		if (TakeLogFlushRequest ())
		{
			FlushFileLog ();
		}

		if (TakeDiskFlushRequest ())
		{
			FlushDisk ();
		}

		// Remote control channel (USB CDC gadget, or the UART when it is
		// free). Non-blocking; also releases timed key holds and TYPE keys.
		PollControl ();
		if (m_bBoardReboot)
		{
			LogLine ("CTRL: board reboot requested");
			FlushDisk ();
			FlushFileLog ();
			return ShutdownReboot;
		}

		// File-browser listing request from core 1 (overlay). The
		// filesystem must only be touched here, on core 0.
		if (ClaimBrowserList ())
		{
			FinishBrowserList ();
		}

		// Audio output switch armed from the overlay menu (core 1).
		// SetOutput() blocks on the VCHIQ completion event, which needs
		// the scheduler to run the ka thread - only valid here, on the
		// core 0 task.
		int nAudioOutput = TakeAudioDestRequest ();
		if (nAudioOutput >= 0)
		{
			if (m_pSound != 0 && m_pSound->SetOutput (nAudioOutput))
			{
				WriteLog ("App", "Audio output -> %s",
					  nAudioOutput == MSX_OUTPUT_JACK ? "jack"
					  : nAudioOutput == MSX_OUTPUT_HDMI ? "HDMI"
										  : "HDMI+jack");
			}
			else
			{
				WriteLog ("App", "Audio output switch not supported (device=%s)",
					  m_pSound != 0 ? m_pSound->GetDeviceName () : "none");
			}
		}

		unsigned nNow = CTimer::GetClockTicks (); // 1 MHz, may wrap
		if (m_pUSBController != nullptr &&
		    nNow - nLastUSBPoll >= USB_POLL_INTERVAL_US)
		{
			nLastUSBPoll = nNow;
			m_pUSBController->UpdatePlugAndPlay ();

			UpdateUSB ();
		}

		m_Scheduler.Yield ();
	}

	FlushDisk ();
	return ShutdownHalt;
}

// USB HID usages that drive the overlay, in the same order as TUiKey
// values UiKeyF10..UiKeyEsc (see kernel.h).
static const unsigned char s_aUiHid [UI_KEY_COUNT] =
{
	HID_F10, HID_F11, HID_F12, HID_UP, HID_DOWN, HID_ENTER, HID_ESC
};

// Slots of s_aUiHid that are the ALT hotkeys; the rest are menu navigation.
enum { UI_F10_SLOT = 0, UI_F12_SLOT = 2 };

// Auto-repeat filter. A keyboard that repeats on its own (many do when the host
// does not program a repeat rate) sends a fresh press for every repeat; without
// this filter every repeat of ALT+F11 would toggle the menu, which shows up as a
// flickering overlay. The rule is the classic one: a press that arrives shortly
// after the release of a key that had been held for a long time is a repeat.
// A fast human re-press (short hold, or a real gap) still gets through.
#define UI_REPEAT_HOLD_US	400000		// 400 ms held
#define UI_REPEAT_GAP_US	60000		// ...and back within 60 ms

// USB HID raw report handler. Called from the USB interrupt context, so it only
// touches the PPI key matrix (single-byte stores), the UI key queue and the
// timer. Anything that needs the screen, the scheduler or the machine's ROM
// state must be deferred to the MSX task.
//
// Key state is tracked by HID usage code, not by slot index: keyboards repack
// the six-slot key array between reports (the array is packed in scan order),
// so a per-slot diff happily releases a key that is still held and then drops
// the real press of the next one. Diffing by usage is order independent.
void CKernel::KeyStatusHandlerRaw (unsigned char ucModifiers,
	const unsigned char RawKeys[6], void *pArg)
{
	CKernel *pSelf = (CKernel *) pArg;
	MSX_Machine *machine = pSelf->m_pMachine;

	// Usage-based diff of the previous report against this one: at most 12
	// changes per report, and a repacked HID array is invisible.
	CHidKeyDiff *pDiff = &pSelf->m_HidDiff;
	HidKeyDiff_Update (pDiff, RawKeys);
	const unsigned char *aPressed = pDiff->aPressed;
	const unsigned nPressed = pDiff->nPressed;
	const unsigned char *aReleased = pDiff->aReleased;
	const unsigned nReleased = pDiff->nReleased;

	// ---- UI keys --------------------------------------------------------
	// Overlay hotkeys are recognized before the MSX mapping: ALT+F11 toggles
	// the menu, ALT+F12 reboots. F11/F12 have no MSX EC code, so they would
	// otherwise be swallowed below.
	unsigned nNowUs = CTimer::GetClockTicks ();
	for (unsigned i = 0; i < nPressed; i++)
	{
		for (unsigned k = 0; k < UI_KEY_COUNT; k++)
		{
			if (aPressed[i] != s_aUiHid[k])
			{
				continue;
			}

			// A press that follows a long hold by a very short gap is the
			// keyboard repeating itself; each repeat would toggle the menu.
			unsigned nUpUs = pSelf->m_aUiUpUs[k];
			bool bRepeat = nUpUs != 0
				&& nNowUs - nUpUs < UI_REPEAT_GAP_US
				&& nUpUs - pSelf->m_aUiDownUs[k] > UI_REPEAT_HOLD_US;
			if (bRepeat)
			{
				break;
			}

			// s_aUiHid is ordered like TUiKey, so the slot is the event.
			int nUiKey = UiKeyF10 + (int) k;
			if (k <= UI_F12_SLOT)
			{
				// ALT+F10 captures, ALT+F11 toggles menu, ALT+F12 reboots.
				if ((ucModifiers & ALT) != 0)
				{
					pSelf->PushUiKey (nUiKey);
				}
			}
			else if (pSelf->m_bOverlayOpen)
			{
				// UP/DOWN/ENTER/ESC belong to the menu only while it is open.
				pSelf->PushUiKey (nUiKey);
			}

			pSelf->m_aUiDownUs[k] = nNowUs;
			break;
		}
	}

	for (unsigned i = 0; i < nReleased; i++)
	{
		for (unsigned k = 0; k < UI_KEY_COUNT; k++)
		{
			if (aReleased[i] == s_aUiHid[k])
			{
				pSelf->m_aUiUpUs[k] = nNowUs;
				break;
			}
		}
	}

	if (machine == 0)
	{
		return;
	}

	static int PrevModifier = MSX_EC_NONE;

	// The USB HID modifier byte only has one bit for SHIFT and one for CTRL,
	// while the MSX keyboard matrix has a separate bit for right SHIFT. Map
	// the HID report onto a single MSX modifier key, exactly like the real
	// MSX keyboard controller does.
	int Modifier = MSX_EC_NONE;
	if ((ucModifiers & (LWIN | ALTGR)) != 0)
	{
		Modifier = MSX_EC_CODE;
	}
	else if ((ucModifiers & ALT) != 0)
	{
		Modifier = MSX_EC_GRAPH;
	}
	else if ((ucModifiers & LSHIFT) != 0)
	{
		Modifier = (ucModifiers & RCTRL) != 0 ? MSX_EC_RSHIFT : MSX_EC_LSHIFT;
	}
	else if ((ucModifiers & (LCTRL | RCTRL)) != 0)
	{
		Modifier = MSX_EC_CTRL;
	}

	if (Modifier != PrevModifier)
	{
		if (PrevModifier != MSX_EC_NONE)
		{
			msx_ppi_set_ec (machine, PrevModifier, 0);
		}
		if (Modifier != MSX_EC_NONE)
		{
			msx_ppi_set_ec (machine, Modifier, 1);
		}
		PrevModifier = Modifier;
	}

	// Releases before presses, so a chord swap in one report cannot leave the
	// old key stuck in the matrix.
	for (unsigned i = 0; i < nReleased; i++)
	{
		unsigned char ucKey = aReleased[i];
		if (pSelf->m_aKeyGuest[ucKey] != 0)
		{
			pSelf->m_aKeyGuest[ucKey] = 0;
			int ec = HidKeyToEC (ucKey);
			if (ec >= 0)
			{
				msx_ppi_set_ec (machine, ec, 0);
			}
		}
	}

	// The menu owns the navigation keys: a key the guest already held when the
	// menu opened has to be dropped, or it stays stuck for as long as it is held.
	bool bMenuOpen = pSelf->m_bOverlayOpen != FALSE;
	if (bMenuOpen)
	{
		for (unsigned k = UI_F10_SLOT; k < UI_KEY_COUNT; k++)
		{
			unsigned char ucKey = s_aUiHid[k];
			if (pSelf->m_aKeyGuest[ucKey] != 0)
			{
				pSelf->m_aKeyGuest[ucKey] = 0;
				int ec = HidKeyToEC (ucKey);
				if (ec >= 0)
				{
					msx_ppi_set_ec (machine, ec, 0);
				}
			}
		}
	}

	// Presses, skipping the keys the open menu owns.
	for (unsigned i = 0; i < nPressed; i++)
	{
		unsigned char ucKey = aPressed[i];
		if (pSelf->m_aKeyGuest[ucKey] != 0)
		{
			continue;
		}
		if (bMenuOpen && IsMenuKey (ucKey))
		{
			continue;
		}

		int ec = HidKeyToEC (ucKey);
		if (ec >= 0)
		{
			pSelf->m_aKeyGuest[ucKey] = 1;
			msx_ppi_set_ec (machine, ec, 1);
		}
	}
}

boolean CKernel::UpdateUSB (void)
{
	if (m_pKeyboard == 0)
	{
		CDevice *pDevice = m_DeviceNameService.GetDevice ("ukbd1", FALSE);
		if (pDevice == 0)
		{
			return FALSE;
		}

		m_pKeyboard = (CUSBKeyboardDevice *) pDevice;
		WriteLog ("App", "USB keyboard detected, registering handler");
		m_pKeyboard->RegisterKeyStatusHandlerRaw (KeyStatusHandlerRaw, FALSE, this);
	}

	return TRUE;
}

void CKernel::DetectUsbFloppy (void)
{
	if (m_pUSBController == 0 || m_pUsbFloppy != 0)
	{
		return;
	}

	// Floppy/mass-storage devices register as block devices (bBlockDevice
	// TRUE); GetDevice filters on that flag, so query with TRUE.
	CDevice *pDevice = m_DeviceNameService.GetDevice ("ufd1", TRUE);
	const char *pName = "ufd1";
	if (pDevice == 0)
	{
		// Most USB floppy drives present as bulk-only mass storage (BOT),
		// not the CBI transport; Circle registers those as umsd1.
		pDevice = m_DeviceNameService.GetDevice ("umsd1", TRUE);
		pName = "umsd1";
	}
	if (pDevice == 0)
	{
		LogLine ("USB FLOPPY: no ufd1/umsd1 after USB scan");
		return;
	}

	m_pUsbFloppy = pDevice;
	char sDet[64];
	snprintf (sDet, sizeof sDet, "USB FLOPPY: detected %s; probing media", pName);
	LogLine (sDet);
	if (!LoadUsbFloppyDisk ())
	{
		m_pUsbFloppy = 0;
		LogLine ("USB FLOPPY: no media adopted as drive A");
	}
}

boolean CKernel::TakeResetRequest (void)
{
	boolean b = m_bResetRequest;
	m_bResetRequest = FALSE;
	return b;
}

// Core 1: pause the frame loop while core 0 flushes the old drive-A image
// and mounts the newly selected one. The machine itself is not destroyed.
void CKernel::SwapDisk (void)
{
	m_bDiskSwapDone = FALSE;
	m_bDiskSwapArmed = TRUE;
	DataMemBarrier ();
	while (!m_bDiskSwapDone)
	{
		DataMemBarrier ();
	}
	m_bDiskSwapDone = FALSE;
}

boolean CKernel::TakeDiskSwapRequest (void)
{
	boolean b = m_bDiskSwapRequest;
	m_bDiskSwapRequest = FALSE;
	DataMemBarrier ();
	return b;
}

boolean CKernel::TakeStepRequest (void)
{
	boolean b = m_bStepRequest;
	m_bStepRequest = FALSE;
	return b;
}

void CKernel::DoReset (void)
{
	// Persist floppy writes before tearing down the old machine.
	FlushDisk ();
	// Clear the pointer *before* destroying: the USB IRQ handler writes the PPI
	// key matrix through m_pMachine, and a key event arriving between the
	// destroy and the re-create would write into freed memory.
	MSX_Machine *pOld = m_pMachine;
	m_pMachine = 0;
	if (pOld != 0)
	{
		msx_destroy (pOld);
	}

	m_pMachine = msx_create_profile (m_Config.nMachine == 0
		? MSX_MACHINE_MSX1 : (m_Config.nMachine == 3
		? MSX_MACHINE_COLECOVISION : MSX_MACHINE_MSX2));
	if (m_pMachine == 0)
	{
		LogLine ("FATAL: msx_create() failed during reset");
		return;
	}

	InstallHostCallbacks (m_pMachine);

	if (!LoadBios ())
	{
		return;
	}
	if (!LoadDisk ())
	{
		LogLine ("DISK: initialization failed during reset");
		return;
	}
	if (m_pMachine->machineType == MSX_MACHINE_COLECOVISION)
	{
		if (m_nCurrentCart == CartRomFile) LoadCartRomFile (m_pMachine);
	}
	else if (m_nCurrentCart == CartSlots && m_Config.bMsxbusEnable)
	{
		AttachMsxbus (m_pMachine);
	}
	else if (m_nCurrentCart == CartRomFile)
	{
		if (!LoadCartRomFile (m_pMachine))
		{
			LogLine ("ROM: load failed; booting without a cartridge");
		}
	}
	else if (m_nCurrentCart == CartDiskFile)
	{
		// Disk boot: leave cartridge slots empty and boot from drive A.
		LogLine ("DISK: booting from selected image");
	}
	else if (m_nCurrentCart == CartSlots)
	{
		// msxbus off: leave the slot empty rather than loading the embedded
		// diagnostic cart. C-BIOS then starts its normal BASIC/firmware.
		LogLine ("CART: no physical cartridge (msxbus off)");
	}
	else
	{
		msx_load_cart (m_pMachine, m_nCurrentCart);
	}
	m_nFrames = 0;

	char sBuf[96];
	snprintf (sBuf, sizeof(sBuf), "MSX machine reset on cart %s", GetCartName (m_nCurrentCart));
	LogLine (sBuf);
}

void CKernel::SetCurrentCart (int nCart)
{
	if (nCart < 0 || nCart >= TCartIdCount)
	{
		return;
	}

	m_nCurrentCart = nCart;
}

const char *CKernel::GetCartName (int nCart) const
{
	if (nCart < 0 || nCart >= TCartIdCount)
	{
		return "UNKNOWN";
	}

	return Overlay_CartName (nCart);
}

int CKernel::GetMachineOptionCount (void) const
{
	return 3;
}

const char *CKernel::GetMachineOptionLabel (int nIndex) const
{
	switch (nIndex)
	{
	case 0: return "MSX1 / TMS9918";
	case 1: return "MSX2 / V9938";
	case 2: return "ColecoVision";
	default: return "";
	}
}

int CKernel::GetMachineOptionValue (int nIndex) const
{
	return nIndex == 1 ? 1 : (nIndex == 2 ? 3 : 0);
}

int CKernel::GetMachineOptionSelected (void) const
{
	return m_Config.nMachine == 3 ? 2 : (m_Config.nMachine == 0 ? 0 : 1);
}

void CKernel::SelectMachine (int nMachine)
{
	if (nMachine != 0 && nMachine != 1 && nMachine != 3)
	{
		return;
	}
	m_Config.nMachine = nMachine;
}

// Producer side: runs in the USB interrupt context. Only volatile stores, no
// allocation and no locks. A full queue drops the event, which is the right
// trade-off for a menu keypress.
void CKernel::PushUiKey (unsigned nKey)
{
	UiQueue_Push (&m_UiQueue, (unsigned char) nKey);
}

// Consumer side: runs in the MSX task. Returns UiKeyNone when both queues
// are empty. The remote queue is fed by the core 0 control parser, so it is
// a separate single-producer queue and cannot race the USB IRQ's queue.
int CKernel::PopUiKey (void)
{
	unsigned char ucKey = 0;
	if (!UiQueue_Pop (&m_UiQueue, &ucKey) &&
	    !UiQueue_Pop (&m_RemoteUiQueue, &ucKey))
	{
		return UiKeyNone;
	}

	m_nUiEvents++;

	return (int) ucKey;
}

void CKernel::PushRemoteUiKey (unsigned nKey)
{
	UiQueue_Push (&m_RemoteUiQueue, (unsigned char) nKey);
}

void CKernel::ControlLineHandler (const char *pLine, void *pArg)
{
	((CKernel *) pArg)->HandleControlLine (pLine);
}

void CKernel::CtrlReply (const char *pText)
{
	if (pText == 0)
	{
		return;
	}

	// Replies are short (<= ~200 bytes); the CDC IN queue is 8 KiB and the
	// write handler enqueues all of it. With no gadget the development
	// channel is the CP2102 UART (only usable when msxbus=off).
	if (m_pCtrlSerial != 0)
	{
		m_pCtrlSerial->Write (pText, strlen (pText));
		m_pCtrlSerial->Write ("\r\n", 2);
	}
	else if (IsUartControlAvailable ())
	{
		// Build the whole reply before taking the log lock so a concurrent
		// logger line cannot be inserted between the text and its newline.
		char sReply[256];
		int nLen = snprintf (sReply, sizeof sReply, "%s\r\n", pText);
		if (nLen < 0) return;
		if ((unsigned) nLen >= sizeof sReply) nLen = sizeof sReply - 1;
		m_LogLock.Acquire ();
		m_Serial.Write (sReply, (unsigned) nLen);
		m_LogLock.Release ();
	}
}

void CKernel::CtrlReleaseKey (int ec)
{
	if (ec == MSX_EC_NONE)
	{
		return;
	}

	if (m_pMachine != 0)
	{
		msx_ppi_set_remote_ec (m_pMachine, ec, 0);
	}
	if (ec >= 0 && ec < (int) sizeof (m_aCtrlKeyDown))
	{
		m_aCtrlKeyDown[ec] = 0;
	}

	for (unsigned i = 0; i < sizeof (m_aCtrlHolds) / sizeof (m_aCtrlHolds[0]); i++)
	{
		if (m_aCtrlHolds[i].ec == ec)
		{
			m_aCtrlHolds[i].ec = MSX_EC_NONE;
		}
	}
}

void CKernel::CtrlStopType (void)
{
	if (m_bCtrlTypePressed)
	{
		CtrlReleaseKey (m_nCtrlTypeEc);
		if (m_bCtrlTypeShift)
		{
			CtrlReleaseKey (MSX_EC_LSHIFT);
		}
	}

	m_bCtrlTypePressed = FALSE;
	m_bCtrlTypeShift = FALSE;
	m_nCtrlTypeEc = MSX_EC_NONE;
	m_nCtrlTypeLen = 0;
	m_nCtrlTypePos = 0;
	m_nCtrlTypeNextUs = 0;
}

static boolean ctrl_streqi (const char *pA, const char *pB)
{
	if (pA == 0 || pB == 0)
	{
		return FALSE;
	}
	return strcasecmp (pA, pB) == 0;
}

// Split "name rest" at the first run of blanks. name is always non-null;
// *pRest is null when there is no second token.
static void ctrl_split (char *pLine, char **ppRest)
{
	*ppRest = 0;
	if (pLine == 0)
	{
		return;
	}
	while (*pLine != '\0' && *pLine != ' ' && *pLine != '\t')
	{
		pLine++;
	}
	if (*pLine == '\0')
	{
		return;
	}
	*pLine++ = '\0';
	while (*pLine == ' ' || *pLine == '\t')
	{
		pLine++;
	}
	*ppRest = pLine;
}

void CKernel::HandleControlLine (const char *pLine)
{
	char sLine[CONTROL_LINE_MAX];
	strncpy (sLine, pLine, sizeof (sLine) - 1);
	sLine[sizeof (sLine) - 1] = '\0';

	char *pCmd = sLine;
	char *pArg = 0;
	ctrl_split (pCmd, &pArg);
	if (*pCmd == '\0')
	{
		return;
	}

	if (ctrl_streqi (pCmd, "PING"))
	{
		CtrlReply ("+PONG blueberrymsx");
	}
	else if (ctrl_streqi (pCmd, "STATUS"))
	{
		char sBuf[192];
		unsigned nPC = m_pMachine != 0 && m_pMachine->cpu != 0
			? (unsigned) msx_cpu_get_pc (m_pMachine->cpu) : 0;
		snprintf (sBuf, sizeof sBuf,
			  "+STATUS frames=%llu paused=%d menu=%d machine=%d cart=%s pc=%04X",
			  m_nFrames, m_bPaused ? 1 : 0, m_bOverlayOpen ? 1 : 0,
			  m_Config.nMachine, GetCartName (m_nCurrentCart), nPC);
		CtrlReply (sBuf);
	}
	else if (ctrl_streqi (pCmd, "KEY"))
	{
		char *pAction = 0;
		ctrl_split (pArg, &pAction);
		int ec = ControlKey_FromName (pArg != 0 ? pArg : "");
		if (ec < 0)
		{
			CtrlReply ("-ERR unknown key");
			return;
		}

		boolean bDown = TRUE;
		boolean bUp = TRUE;
		if (ctrl_streqi (pAction, "down"))
		{
			bUp = FALSE;
		}
		else if (ctrl_streqi (pAction, "up"))
		{
			bDown = FALSE;
		}

		if (bUp && !bDown)
		{
			CtrlReleaseKey (ec);
			CtrlReply ("+OK");
			return;
		}

		if (bDown)
		{
			CtrlReleaseKey (ec);	// cancel an older hold of this key
			if (m_pMachine != 0)
			{
				msx_ppi_set_remote_ec (m_pMachine, ec, 1);
			}
			if (ec >= 0 && ec < (int) sizeof (m_aCtrlKeyDown))
			{
				m_aCtrlKeyDown[ec] = 1;
			}
		}
		if (bUp)
		{
			// tap: hold for 40 ms so the MSX BIOS sees it on a scan.
			unsigned nNow = CTimer::GetClockTicks ();
			boolean bQueued = FALSE;
			for (unsigned i = 0; i < sizeof (m_aCtrlHolds) / sizeof (m_aCtrlHolds[0]); i++)
			{
				if (m_aCtrlHolds[i].ec == MSX_EC_NONE)
				{
					m_aCtrlHolds[i].ec = ec;
					m_aCtrlHolds[i].nReleaseUs = nNow + 40000;
					bQueued = TRUE;
					break;
				}
			}
			if (!bQueued)
			{
				CtrlReleaseKey (ec);
				CtrlReply ("-ERR hold table full");
				return;
			}
		}
		CtrlReply ("+OK");
	}
	else if (ctrl_streqi (pCmd, "HOLD"))
	{
		char *pMs = 0;
		ctrl_split (pArg, &pMs);
		int ec = ControlKey_FromName (pArg != 0 ? pArg : "");
		if (ec < 0 || pMs == 0)
		{
			CtrlReply ("-ERR HOLD <key> <ms>");
			return;
		}
		unsigned nMs = (unsigned) atoi (pMs);
		if (nMs < 1) nMs = 1;
		if (nMs > 60000) nMs = 60000;

		CtrlReleaseKey (ec);
		if (m_pMachine != 0)
		{
			msx_ppi_set_remote_ec (m_pMachine, ec, 1);
		}
		if (ec >= 0 && ec < (int) sizeof (m_aCtrlKeyDown))
		{
			m_aCtrlKeyDown[ec] = 1;
		}

		unsigned nNow = CTimer::GetClockTicks ();
		boolean bQueued = FALSE;
		for (unsigned i = 0; i < sizeof (m_aCtrlHolds) / sizeof (m_aCtrlHolds[0]); i++)
		{
			if (m_aCtrlHolds[i].ec == MSX_EC_NONE)
			{
				m_aCtrlHolds[i].ec = ec;
				m_aCtrlHolds[i].nReleaseUs = nNow + nMs * 1000;
				bQueued = TRUE;
				break;
			}
		}
		CtrlReply (bQueued ? "+OK" : "-ERR hold table full");
	}
	else if (ctrl_streqi (pCmd, "RELEASE"))
	{
		if (ctrl_streqi (pArg, "ALL"))
		{
			for (unsigned ec = 1; ec < sizeof (m_aCtrlKeyDown); ec++)
			{
				if (m_aCtrlKeyDown[ec])
				{
					CtrlReleaseKey ((int) ec);
				}
			}
			CtrlStopType ();
			CtrlReply ("+OK");
		}
		else
		{
			int ec = ControlKey_FromName (pArg != 0 ? pArg : "");
			if (ec < 0)
			{
				CtrlReply ("-ERR unknown key");
				return;
			}
			CtrlReleaseKey (ec);
			CtrlReply ("+OK");
		}
	}
	else if (ctrl_streqi (pCmd, "TYPE"))
	{
		if (pArg == 0)
		{
			CtrlReply ("-ERR TYPE <text>");
			return;
		}
		CtrlStopType ();
		strncpy (m_sCtrlType, pArg, sizeof (m_sCtrlType) - 1);
		m_sCtrlType[sizeof (m_sCtrlType) - 1] = '\0';
		m_nCtrlTypeLen = (unsigned) strlen (m_sCtrlType);
		m_nCtrlTypeNextUs = 0;
		CtrlReply ("+OK");
	}
	else if (ctrl_streqi (pCmd, "ROM"))
	{
		if (pArg == 0 || pArg[0] == '\0')
		{
			CtrlReply ("-ERR ROM <data-partition path>");
			return;
		}
		SetRomPath (pArg);
		SetCurrentCart (CartRomFile);
		RequestReset ();
		CtrlReply ("+OK loading ROM");
	}
	else if (ctrl_streqi (pCmd, "DISK"))
	{
		if (pArg == 0 || pArg[0] == '\0')
		{
			CtrlReply ("-ERR DISK <data-partition path>");
			return;
		}
		if (m_Config.nMachine != 0 && m_Config.nMachine != 1)
		{
			CtrlReply ("-ERR DISK requires MSX1 or MSX2");
			return;
		}
		SetDiskPath (pArg);
		SetCurrentCart (CartDiskFile);
		// Insert without disturbing a running multi-disk game. The user
		// reboots explicitly with ALT+F12 (or the RESET control command).
		RequestDiskSwap ();
		CtrlReply ("+OK disk inserted");
	}
	else if (ctrl_streqi (pCmd, "PERF"))
	{
		char sBuf[160];
		VDPBlit_GetPerf (sBuf, sizeof sBuf);
		CtrlReply (sBuf);
	}
	else if (ctrl_streqi (pCmd, "VDP"))
	{
		if (m_pMachine == 0 || m_pMachine->vdp == 0 ||
		    m_pMachine->machineType != MSX_MACHINE_MSX2)
		{
			CtrlReply ("-ERR no V9938");
			return;
		}
		V9938 *pVdp = (V9938 *) m_pMachine->vdp;
		char sBuf[256];
		snprintf (sBuf, sizeof sBuf,
			  "+VDP r0=%02X r1=%02X r2=%02X r3=%02X r4=%02X r7=%02X "
			  "r8=%02X r9=%02X r19=%02X r23=%02X s0=%02X "
			  "pal1=%u,%u,%u vram=%02X,%02X,%02X ls=%u",
			  v9938_peek_register (pVdp, 0), v9938_peek_register (pVdp, 1),
			  v9938_peek_register (pVdp, 2), v9938_peek_register (pVdp, 3),
			  v9938_peek_register (pVdp, 4), v9938_peek_register (pVdp, 7),
			  v9938_peek_register (pVdp, 8), v9938_peek_register (pVdp, 9),
			  v9938_peek_register (pVdp, 19), v9938_peek_register (pVdp, 23),
			  v9938_peek_status (pVdp, 0),
			  pVdp->palette[1][0], pVdp->palette[1][1], pVdp->palette[1][2],
			  pVdp->vram[0x0000], pVdp->vram[0x1800], pVdp->vram[0x2000],
			  pVdp->lineStateValid);
		CtrlReply (sBuf);
	}
	else if (ctrl_streqi (pCmd, "VIDEO"))
	{
		char sBuf[220];
		VDPBlit_GetDiagnostics (sBuf, sizeof sBuf);
		VDPBlitTarget target;
		if (VDPBlit_GetTarget (&target))
		{
			unsigned long nCenter = (unsigned long) (target.nHeight / 2) *
						(unsigned long) target.nPitch +
						(unsigned long) (target.nWidth / 2) *
						(unsigned long) (target.nDepth / 8);
			unsigned long nFb0 = 0, nFbCenter = 0;
			if (target.nDepth == 16)
			{
				nFb0 = ((const u16 *) target.pBuffer)[0];
				nFbCenter = *(const u16 *) ((const unsigned char *) target.pBuffer + nCenter);
			}
			else
			{
				nFb0 = ((const u32 *) target.pBuffer)[0];
				nFbCenter = *(const u32 *) ((const unsigned char *) target.pBuffer + nCenter);
			}
			char sPixels[96];
			snprintf (sPixels, sizeof sPixels, " fbpx=%08lX/%08lX", nFb0, nFbCenter);
			strncat (sBuf, sPixels, sizeof sBuf - strlen (sBuf) - 1);
		}
		CtrlReply (sBuf);
	}
	else if (ctrl_streqi (pCmd, "PEEK"))
	{
		if (m_pMachine == 0 || pArg == 0)
		{
			CtrlReply ("-ERR PEEK <hex address>");
			return;
		}
		unsigned nAddress = (unsigned) strtoul (pArg, 0, 16);
		unsigned nValue = m_pMachine->bus.read_mem (m_pMachine->bus.ref,
							 (UInt16) nAddress);
		char sBuf[48];
		snprintf (sBuf, sizeof sBuf, "+PEEK %04X=%02X", nAddress & 0xFFFF,
			  nValue & 0xFF);
		CtrlReply (sBuf);
	}
	else if (ctrl_streqi (pCmd, "UI") || ctrl_streqi (pCmd, "SHOT") || ctrl_streqi (pCmd, "MENU"))
	{
		int nKey = -1;
		if (ctrl_streqi (pCmd, "SHOT"))
		{
			nKey = UiKeyF10;
		}
		else if (ctrl_streqi (pCmd, "MENU"))
		{
			nKey = UiKeyF11;
		}
		else if (ctrl_streqi (pArg, "f10")) nKey = UiKeyF10;
		else if (ctrl_streqi (pArg, "f11")) nKey = UiKeyF11;
		else if (ctrl_streqi (pArg, "f12")) nKey = UiKeyF12;
		else if (ctrl_streqi (pArg, "up")) nKey = UiKeyUp;
		else if (ctrl_streqi (pArg, "down")) nKey = UiKeyDown;
		else if (ctrl_streqi (pArg, "enter")) nKey = UiKeyEnter;
		else if (ctrl_streqi (pArg, "esc")) nKey = UiKeyEsc;

		if (nKey < 0)
		{
			CtrlReply ("-ERR UI f10|f11|f12|up|down|enter|esc");
			return;
		}
		PushRemoteUiKey ((unsigned) nKey);
		CtrlReply ("+OK");
	}
	else if (ctrl_streqi (pCmd, "RESET"))
	{
		RequestReset ();
		CtrlReply ("+OK");
	}
	else if (ctrl_streqi (pCmd, "PAUSE"))
	{
		SetPaused (TRUE);
		CtrlReply ("+OK");
	}
	else if (ctrl_streqi (pCmd, "RESUME"))
	{
		SetPaused (FALSE);
		CtrlReply ("+OK");
	}
	else if (ctrl_streqi (pCmd, "REBOOT"))
	{
		CtrlReply ("+OK rebooting");
		m_bBoardReboot = TRUE;
	}
	else if (ctrl_streqi (pCmd, "HELP"))
	{
		CtrlReply ("+PING STATUS VDP PERF VIDEO PEEK KEY HOLD RELEASE TYPE ROM DISK UI SHOT MENU RESET PAUSE RESUME REBOOT HELP");
	}
	else
	{
		CtrlReply ("-ERR unknown command");
	}
}

void CKernel::ServiceControlTimers (void)
{
	unsigned nNow = CTimer::GetClockTicks ();

	for (unsigned i = 0; i < sizeof (m_aCtrlHolds) / sizeof (m_aCtrlHolds[0]); i++)
	{
		if (m_aCtrlHolds[i].ec != MSX_EC_NONE &&
		    (int) (nNow - m_aCtrlHolds[i].nReleaseUs) >= 0)
		{
			CtrlReleaseKey (m_aCtrlHolds[i].ec);
		}
	}

	if (m_nCtrlTypeLen == 0 ||
	    (int) (nNow - m_nCtrlTypeNextUs) < 0)
	{
		return;
	}

	if (m_bCtrlTypePressed)
	{
		CtrlReleaseKey (m_nCtrlTypeEc);
		if (m_bCtrlTypeShift)
		{
			CtrlReleaseKey (MSX_EC_LSHIFT);
			m_bCtrlTypeShift = FALSE;
		}
		m_bCtrlTypePressed = FALSE;
		m_nCtrlTypeNextUs = nNow + 20000;	// inter-key gap
		return;
	}

	// Press the next typable character. Characters with no MSX equivalent
	// are skipped.
	while (m_nCtrlTypePos < m_nCtrlTypeLen)
	{
		unsigned char ch = (unsigned char) m_sCtrlType[m_nCtrlTypePos++];
		int nShift = 0;
		int ec = ControlKey_FromAscii (ch, &nShift);
		if (ec < 0)
		{
			continue;
		}
		if (nShift)
		{
			if (m_pMachine != 0)
			{
				msx_ppi_set_remote_ec (m_pMachine, MSX_EC_LSHIFT, 1);
			}
			m_bCtrlTypeShift = TRUE;
		}
		if (m_pMachine != 0)
		{
			msx_ppi_set_remote_ec (m_pMachine, ec, 1);
		}
		m_nCtrlTypeEc = ec;
		m_bCtrlTypePressed = TRUE;
		m_nCtrlTypeNextUs = nNow + 40000;
		return;
	}

	// Nothing left to press and the last key was already released.
	m_nCtrlTypeLen = 0;
}

void CKernel::PollControl (void)
{
	ServiceControlTimers ();

	if (m_pUsbGadget == 0)
	{
		// Development fallback: the CP2102 UART carries the same line
		// protocol when the physical bus does not own GPIO 14/15.
		if (!IsUartControlAvailable ())
		{
			return;
		}
		unsigned char aBuffer[64];
		for (;;)
		{
			int nRead = m_Serial.Read (aBuffer, sizeof aBuffer);
			if (nRead <= 0)
			{
				break;
			}
			ControlParser_Feed (&m_CtrlParser, aBuffer,
					    (unsigned) nRead, ControlLineHandler, this);
		}
		return;
	}

	// The gadget creates the CDC interface when the host configures it, so
	// resolve it through the name service instead of caching a pointer that
	// would dangle after a suspend.
	CDevice *pDevice = m_DeviceNameService.GetDevice ("utty", 1, FALSE);
	m_pCtrlSerial = pDevice != 0 ? (CUSBSerialDevice *) pDevice : 0;
	if (m_pCtrlSerial == 0)
	{
		return;
	}

	unsigned char aBuffer[64];
	for (;;)
	{
		int nRead = m_pCtrlSerial->Read (aBuffer, sizeof aBuffer);
		if (nRead <= 0)
		{
			break;
		}
		ControlParser_Feed (&m_CtrlParser, aBuffer, (unsigned) nRead,
				    ControlLineHandler, this);
	}
}

void CKernel::GetSoundStats (unsigned *pWrites, unsigned *pPeak,
			     unsigned *pDropped) const
{
	if (pWrites) *pWrites = g_psg_writes;
	if (pPeak) *pPeak = m_pSound != 0 ? m_pSound->GetPeakSample () : 0;
	if (pDropped) *pDropped = m_pSound != 0 ? m_pSound->GetDroppedFrames () : 0;
}

unsigned long long CKernel::GetSoundClockTotal (void) const
{
	return m_pSound != 0 ? m_pSound->GetClockTotal () : 0;
}

unsigned CKernel::GetSoundQueueFrames (void) const
{
	return m_pSound != 0 ? m_pSound->GetQueueFrames () : 0;
}

unsigned CKernel::GetSoundPushedFrames (void) const
{
	return m_pSound != 0 ? m_pSound->GetPushedFrames () : 0;
}

unsigned CKernel::GetSoundPushUsMax (void) const
{
	return m_pSound != 0 ? m_pSound->GetPushUsMax () : 0;
}

unsigned CKernel::GetSoundQueueMin (void) const
{
	return m_pSound != 0 ? m_pSound->GetQueueMinFrames () : 0;
}

unsigned CKernel::GetSoundUnderruns (void) const
{
	return m_pSound != 0 ? m_pSound->GetUnderrunPushes () : 0;
}

int CKernel::GetSoundLevelEma (void) const
{
	return m_pSound != 0 ? m_pSound->GetLevelEma () : 0;
}

void CKernel::PushSound (MSX_Machine *machine)
{
	if (m_pSound == 0)
	{
		return;
	}

	m_pSound->PushFrame (machine);
}

void CKernel::LogLine (const char *pText)
{
	WriteLog ("msx", "%s", pText);
}

void CKernel::WriteLog (const char *pPrefix, const char *pFmt, ...)
{
	va_list var;
	char sBuf[256];

	va_start (var, pFmt);
	vsnprintf (sBuf, sizeof (sBuf), pFmt, var);
	va_end (var);

	// Writers are now on three contexts - core 0 task, core 1 frame loop,
	// IRQ handlers - so the yield-based flag lock is replaced by a real
	// SMP spinlock (enabled by CMultiCoreSupport::Initialize()). It also
	// serializes the CString heap use inside CLogger::WriteV.
	m_LogLock.Acquire ();

	// When bootlog is enabled, keep a rolling copy of recent lines in RAM so
	// checkpoints can flush them to the SD data partition, independent of the
	// serial/file mode. When full, drop the oldest half so recent lines survive.
	if (m_Config.bBootLog)
	{
		unsigned nLen = (unsigned) strlen (sBuf);
		if (nLen + 1 > sizeof (m_aLogFile))
		{
			nLen = sizeof (m_aLogFile) - 1;
		}
		if (m_nLogFileLen + nLen + 1 > sizeof (m_aLogFile))
		{
			unsigned nKeep = sizeof (m_aLogFile) / 2;
			if (m_nLogFileLen > nKeep)
			{
				memmove (m_aLogFile, m_aLogFile + m_nLogFileLen - nKeep,
					 nKeep);
				m_nLogFileLen = nKeep;
			}
			else
			{
				m_nLogFileLen = 0;
			}
		}
		if (m_nLogFileLen + nLen + 1 <= sizeof (m_aLogFile))
		{
			memcpy (m_aLogFile + m_nLogFileLen, sBuf, nLen);
			m_nLogFileLen += nLen;
			m_aLogFile[m_nLogFileLen++] = '\n';
		}
	}

	// Serial kill switch (set from msx.ini once the boot diagnostics and
	// AUD lines are out; locked forever when the msxbus owns GPIO 14/15).
	if (m_bSerialEnabled)
	{
		m_Logger.Write (pPrefix, LogNotice, "%s", sBuf);
	}

	m_LogLock.Release ();
}

// Load msx.ini and apply the logging decision. Serial must be off before
// the msxbus takes over GPIO 14/15, and the file-log buffer is the only
// output left then, so a bus machine always keeps a recording copy.
void CKernel::LoadMsxConfig (void)
{
	m_Config = MSXConfig ();

	bool bRead = false;
	if (m_bFsMounted)
	{
		bRead = MsxConfig_Load (&m_Config, &m_FileSystem);
	}

	bool bBus = m_Config.bMsxbusEnable || m_Config.bMsxbusDump;
	if (bBus)
	{
		m_bSerialEnabled = FALSE;	// GPIO 14/15 become IORQ/MREQ
	}

	switch (m_Config.nLogMode)
	{
	case MsxLogOff:
		m_bSerialEnabled = FALSE;
		m_bFileLog = FALSE;
		break;

	case MsxLogFile:
	case MsxLogNet:
		m_bSerialEnabled = FALSE;
		m_bFileLog = TRUE;
		break;

	default:	// MsxLogUart
		m_bFileLog = bBus ? TRUE : FALSE;
		break;
	}

	const char *pDumpMap = "linear";
	switch (m_Config.nDumpMapper)
	{
	case MsxBusDumpKonami:	  pDumpMap = "konami";	  break;
	case MsxBusDumpKonamiScc: pDumpMap = "konamiscc"; break;
	case MsxBusDumpAscii8:	  pDumpMap = "ascii8";	  break;
	default:		  break;
	}

	WriteLog ("kernel", "msx.ini loaded=%d log=%s%s msxbus=%s dump=%s diag=%s bootlog=%s mode=%d size=%u rddelay=%d dumpmapper=%s",
		  bRead ? 1 : 0, MsxLogModeName (m_Config.nLogMode),
		  bBus ? " (UART locked off)" : "",
		  m_Config.bMsxbusEnable ? "on" : "off",
		  m_Config.bMsxbusDump ? "on" : "off",
		  m_Config.bDiagDump ? "on" : "off",
		  m_Config.bBootLog ? "on" : "off",
		  m_Config.nMsxbusMode, m_Config.nDumpBytes, m_Config.nMsxbusReadDelay,
		  pDumpMap);

	// msx.ini is read after the firmware framebuffer exists but before the
	// blitter is initialized, so a resolution override can be applied here
	// without changing the VDP's native output. The physical HDMI timing
	// still comes from config.txt/EDID; see README for matching presets.
	unsigned nVideoW = m_Config.nVideoWidth;
	unsigned nVideoH = m_Config.nVideoHeight;
	if (nVideoW != 0 || nVideoH != 0)
	{
		unsigned nOldW = m_Screen.GetWidth ();
		unsigned nOldH = m_Screen.GetHeight ();
		boolean bValid = nVideoW >= 320 && nVideoW <= 1920
			&& nVideoH >= 200 && nVideoH <= 1200
			&& (nVideoW & 1) == 0 && (nVideoH & 1) == 0;
		if (!bValid)
		{
			char sBuf[96];
			snprintf (sBuf, sizeof sBuf,
				 "VIDEO: invalid msx.ini resolution %ux%u; keeping %ux%u",
				 nVideoW, nVideoH, nOldW, nOldH);
			LogLine (sBuf);
		}
		else if (nVideoW != nOldW || nVideoH != nOldH)
		{
			if (m_Screen.Resize (nVideoW, nVideoH))
			{
				char sBuf[96];
				snprintf (sBuf, sizeof sBuf,
					 "VIDEO: framebuffer %ux%u (msx.ini override)",
					 nVideoW, nVideoH);
				LogLine (sBuf);
			}
			else
			{
				m_Screen.Resize (nOldW, nOldH);
				char sBuf[96];
				snprintf (sBuf, sizeof sBuf,
					 "VIDEO: %ux%u unavailable; restored %ux%u",
					 nVideoW, nVideoH, nOldW, nOldH);
				LogLine (sBuf);
			}
		}
	}
}

// Flush the captured log to boot.log on the SD data partition (best effort).
// Small FAT writes hang this Circle build, but a 128 KiB padded write (the
// same size class as the cartridge dumps and PPM frames) is reliable, so the
// log is flushed as a padded file. Core 0 only: the filesystem is not safe to
// touch from the MSX task or an IRQ.
void CKernel::FlushFileLog (void)
{
	if (!m_Config.bBootLog || !m_bFsMounted || m_nLogFileLen == 0)
	{
		return;
	}

	const unsigned nSize = 0x20000;		// 128 KiB, see DumpMsxbusDiag
	unsigned char *pBuf = (unsigned char *) malloc (nSize);
	if (pBuf == 0)
	{
		return;
	}
	memset (pBuf, 0, nSize);

	// Header line so a reader can tell this is the padded log container.
	static const char sHeader[] = "MSX BOOT LOG (128 KiB padded)\n";
	unsigned nHeader = sizeof sHeader - 1;

	m_LogLock.Acquire ();
	unsigned nCopy = m_nLogFileLen;
	if (nCopy > nSize - nHeader)
	{
		nCopy = nSize - nHeader;
	}
	memcpy (pBuf, sHeader, nHeader);
	memcpy (pBuf + nHeader, m_aLogFile, nCopy);
	m_LogLock.Release ();

	unsigned hFile = m_FileSystem.FileCreate ("boot.log");
	if (hFile != 0)
	{
		m_FileSystem.FileWrite (hFile, pBuf, nSize);
		m_FileSystem.FileClose (hFile);
	}
	free (pBuf);
}

// Core <-> GPIO bus bridges. The MSX core calls these through function
// pointers (see MSX_Machine in msx.h), so the core keeps no link dependency
// on the bare-metal driver and stays host-testable.
static UInt8 MsxbusCoreRead (void *pRef, int nSlot, UInt16 nAddr)
{
	(void) pRef;
	return (UInt8) MsxBus_Read (nSlot, (uint16_t) nAddr);
}

static void MsxbusCoreWrite (void *pRef, int nSlot, UInt16 nAddr, UInt8 nVal)
{
	(void) pRef;
	MsxBus_Write (nSlot, (uint16_t) nAddr, (uint8_t) nVal);
}

static UInt8 MsxbusCoreReadIo (void *pRef, UInt16 nPort)
{
	(void) pRef;
	return (UInt8) MsxBus_ReadIo ((uint16_t) nPort);
}

static void MsxbusCoreWriteIo (void *pRef, UInt16 nPort, UInt8 nVal)
{
	(void) pRef;
	MsxBus_WriteIo ((uint16_t) nPort, (uint8_t) nVal);
}

// Install the core's host services on a freshly created machine. Only the
// diagnostic sink is installed here: unclaimed I/O ports are forwarded to the
// bus callbacks whenever they are set, so the expansion bus must not be hooked
// up before MsxbusBringUp()/AttachMsxbus(). The diagnostic budget matches v1.0
// (200 lines: ~30 CHKRAM tests plus the I/O trace).
void CKernel::InstallHostCallbacks (MSX_Machine *pMachine)
{
	if (pMachine == 0)
	{
		return;
	}

	MSX_HostCallbacks callbacks;
	memset (&callbacks, 0, sizeof callbacks);
	callbacks.ref             = this;
	callbacks.diag_log        = msx_diag_cb;
	callbacks.diag_ref        = this;
	callbacks.diag_log_budget = 200;

	msx_set_host_callbacks (pMachine, &callbacks);
}

// Attach the live RPMC bus transport once the GPIO bus is initialized. Kept
// separate from InstallHostCallbacks(): the bus callbacks receive every
// non-internal I/O port, so installing them earlier would send boot-time port
// accesses to unconfigured GPIO pins.
void CKernel::InstallBusCallbacks (MSX_Machine *pMachine)
{
	if (pMachine == 0)
	{
		return;
	}

	MSX_HostCallbacks callbacks;
	memset (&callbacks, 0, sizeof callbacks);
	callbacks.ref          = this;
	callbacks.bus_read     = MsxbusCoreRead;
	callbacks.bus_write    = MsxbusCoreWrite;
	callbacks.bus_read_io  = MsxbusCoreReadIo;
	callbacks.bus_write_io = MsxbusCoreWriteIo;

	msx_set_bus_callbacks (pMachine, &callbacks);
}

// Long-lived boot progress on the framebuffer, so a boot stall is visible
// without a UART adapter. The emulator's first frame overwrites these lines.
void CKernel::BootStatus (const char *pText)
{
	m_Screen.Write (pText, strlen (pText));
	m_Screen.Write ("\n", 1);
}

// Hook the live RPMC bus into the emulated machine: every access to the
// mapped primary slots is served by the physical cartridges, and any port the
// emulator does not own goes to the board (music modules, SCC, FM...).
void CKernel::AttachMsxbus (MSX_Machine *pMachine)
{
	if (pMachine == 0)
	{
		return;
	}

	// The bus is up by now (MsxbusBringUp ran before the machine was built).
	InstallBusCallbacks (pMachine);

	// Board connector 1 and connector 3 each get one emulated primary slot.
	// Defaults keep slot 3 free for the system RAM (0xC000-0xFFFF).
	msx_slot_set_bus (pMachine, m_Config.nMsxbusSlot1, 0, MsxBusSlot1);
	msx_slot_set_bus (pMachine, m_Config.nMsxbusSlot3, 0, MsxBusSlot3);

	char sBuf[128];
	snprintf (sBuf, sizeof (sBuf),
		"MSXBUS: live - connector1 -> primary slot %d, connector3 -> primary slot %d",
		m_Config.nMsxbusSlot1, m_Config.nMsxbusSlot3);
	WriteLog ("msxbus", "%s", sBuf);
}

// Bring the RPMC bus up (pin map, GPCLK0, reset pulse) and light PWR. Safe to
// call more than once: the second call is a no-op. After this the UART pins
// are IORQ/MREQ, so no serial output is allowed (msx.ini log mode handles it).
void CKernel::MsxbusBringUp (void)
{
	if (m_bMsxbusActive)
	{
		return;
	}

	// Divisor for ~3,579,545 Hz from the runtime oscillator: 19.2 MHz on
	// Pi 3/Zero 2, 54 MHz on Pi 4/400. MASH=1 dithering covers the fraction.
	unsigned nSource = CMachineInfo::Get ()->GetGPIOClockSourceRate (GPIOClockSourceOscillator);
	double dDiv = (double) nSource / 3579545.0;
	unsigned nDivi = (unsigned) dDiv;
	unsigned nDivF = (unsigned) ((dDiv - nDivi) * 4096.0 + 0.5);

	MsxBus_Init (nDivi, nDivF);
	MsxBus_SetReadDelay (m_Config.nMsxbusReadDelay);
	MsxBus_SetCacheMode (m_Config.nMsxbusMode == MsxBusCache);
	m_bMsxbusActive = TRUE;
	DataMemBarrier ();

	MsxBus_Leds (0x80);	// PWR

	char sBuf[160];
	snprintf (sBuf, sizeof (sBuf),
		"MSXBUS: bus up, GPCLK0 div=%u+%u/4096 (src %u Hz), SW1=%s, rddelay=%d mode=%s",
		nDivi, nDivF, nSource, MsxBus_PackPresent () ? "pressed" : "open",
		m_Config.nMsxbusReadDelay,
		m_Config.nMsxbusMode == MsxBusCache ? "cache" : "live");
	WriteLog ("msxbus", "%s", sBuf);
}

// Boot cartridge dump: write both connectors to CART1.ROM / CART3.ROM on the
// data partition so a cartridge can be verified on the PC (the expected "AB"
// header at 0x4000 and the md5 against the known ROM). msxbus.dumpmapper picks
// the walk: linear (legacy, <=32 KiB only) or a banked walk that switches each
// 8 KiB bank into the mapper window (correct for any MegaROM, auto-sized).
void CKernel::DumpCartridges (void)
{
	MsxbusBringUp ();

	if (!m_Config.bMsxbusDump)
	{
		return;
	}

	char sBuf[160];
	static const char *s_aNames[MsxBusSlotCount] = { "CART1.ROM", "CART3.ROM" };
	static const unsigned char s_aSlotLed[MsxBusSlotCount] = { 0x20, 0x40 };

	// Banked dump window: (bank register, read base). Linear (0) keeps the
	// legacy 0x4000+i read, which is only correct for <=32 KiB carts.
	uint16_t nBankReg = 0, nBankBase = 0;
	const char *pMapperName = "linear";
	switch (m_Config.nDumpMapper)
	{
	case MsxBusDumpKonami:
		nBankReg = 0x8000; nBankBase = 0x8000; pMapperName = "konami";
		break;
	case MsxBusDumpKonamiScc:
		nBankReg = 0x5000; nBankBase = 0x4000; pMapperName = "konamiscc";
		break;
	case MsxBusDumpAscii8:
		nBankReg = 0x6000; nBankBase = 0x4000; pMapperName = "ascii8";
		break;
	default:
		break;
	}

	for (int nSlot = 0; nSlot < MsxBusSlotCount; nSlot++)
	{
		unsigned nCap = m_Config.nDumpBytes;
		unsigned char *pBuf = new unsigned char[nCap];
		if (pBuf == 0)
		{
			WriteLog ("msxbus", "dump %s: out of memory", s_aNames[nSlot]);
			continue;
		}

		MsxBus_Leds (0x80 | s_aSlotLed[nSlot]);

		unsigned nBytes = nCap;
		if (nBankReg != 0)
		{
			nBytes = CartDump_Banked (MsxBus_Read, MsxBus_Write, nSlot,
						  nBankReg, nBankBase, pBuf, nCap);
		}
		else
		{
			for (unsigned i = 0; i < nBytes; i++)
			{
				pBuf[i] = MsxBus_Read (nSlot, (uint16_t) (0x4000u + i));
			}
		}

		snprintf (sBuf, sizeof (sBuf),
			"MSXBUS: %s %u bytes (%s) [%02X %02X %02X %02X %02X %02X %02X %02X ...]",
			s_aNames[nSlot], nBytes, pMapperName,
			pBuf[0], pBuf[1], pBuf[2], pBuf[3],
			pBuf[4], pBuf[5], pBuf[6], pBuf[7]);
		WriteLog ("msxbus", "%s", sBuf);

		if (m_bFsMounted && nBytes > 0)
		{
			unsigned hFile = m_FileSystem.FileCreate (s_aNames[nSlot]);
			if (hFile != 0)
			{
				unsigned nWritten = m_FileSystem.FileWrite (hFile, pBuf, nBytes);
				m_FileSystem.FileClose (hFile);
				WriteLog ("msxbus", "%s: wrote %u bytes to FAT", s_aNames[nSlot], nWritten);
			}
			else
			{
				WriteLog ("msxbus", "%s: FileCreate failed", s_aNames[nSlot]);
			}
		}
		else if (!m_bFsMounted)
		{
			WriteLog ("msxbus", "%s: SD not mounted, dump kept in RAM only", s_aNames[nSlot]);
		}

		delete[] pBuf;
	}

	MsxBus_Reset ();	// restore the cart's power-on bank mapping
	MsxBus_Leds (0x80);

	MsxBusStats Stats;
	MsxBus_GetStats (&Stats);
	snprintf (sBuf, sizeof (sBuf),
		"MSXBUS: slot1 reads=%lu slot3 reads=%lu WAIT iters=%lu timeouts=%lu slow=%lu",
		Stats.nMemReads[MsxBusSlot1], Stats.nMemReads[MsxBusSlot3],
		Stats.nWaitIters, Stats.nWaitTimeouts, Stats.nSlowOps);
	WriteLog ("msxbus", "%s", sBuf);
}

// Diagnostic probe of the physical MegaFlashROM SCC+ mapper, run once after
// the bus is up and before C-BIOS boots. The MFR powers up with its
// configuration register at 0 (Konami-SCC mode), where the bank registers live
// at 0x5000/0x7000/0x9000/0xB000; the multicart menu instead writes its banks
// to 0x8000/0xA000, which only latch in Konami mode (config bit 5 set). The
// probe records which (mode,address) actually moves which page, then leaves the
// cart in Konami mode with its default bank mapping restored, so the launch can
// be retested. Writes a padded MFRPROBE.TXT to the data partition.
void CKernel::ProbeMfrMapper (void)
{
	if (!m_bFsMounted)
	{
		return;
	}

	const unsigned nSize = 0x20000;		// 128 KiB padded, like the STA dumps
	unsigned char *pBuf = new unsigned char[nSize];
	if (pBuf == 0)
	{
		return;
	}
	memset (pBuf, 0, nSize);

	char *p = (char *) pBuf;
	unsigned nOff = 0;
	unsigned nCap = nSize - 256;
#define APP(...)	do { if (nOff < nCap) nOff += (unsigned) snprintf (p + nOff, 200, __VA_ARGS__); } while (0)

	// Signature of a page: the cart's 8 KiB bank begins "AB" then a 16-bit
	// INIT vector. Reading the four pages reveals which 8 KiB bank is mapped.
	auto sig = [&](uint16_t base) -> unsigned {
		unsigned b2 = MsxBus_Read (MsxBusSlot1, (uint16_t) (base + 2));
		unsigned b3 = MsxBus_Read (MsxBusSlot1, (uint16_t) (base + 3));
		return (b3 << 8) | b2;
	};
	auto line4 = [&](const char *tag) {
		APP ("%s p0=%04X p1=%04X p2=%04X p3=%04X\n",
			tag, sig (0x4000), sig (0x6000), sig (0x8000), sig (0xA000));
	};

	static const struct { const char *name; unsigned char mode; } s_aMode[5] = {
		{ "konami-scc", 0x00 },
		{ "konami",     0x20 },
		{ "64k",        0x40 },
		{ "ascii8",     0x80 },
		{ "ascii16",    0xC0 },
	};
	static const unsigned short s_aReg[8] = { 0x4000, 0x5000, 0x6000, 0x7000, 0x8000, 0x9000, 0xA000, 0xB000 };

	APP ("MFR MAPPER PROBE (connector1)\n");
	line4 ("boot  ");

	for (unsigned m = 0; m < 5; m++)
	{
		MsxBus_Write (MsxBusSlot1, 0x7FFE, s_aMode[m].mode);	// set config register
		line4 (s_aMode[m].name);

		for (unsigned r = 0; r < 8; r++)
		{
			MsxBus_Write (MsxBusSlot1, s_aReg[r], 0x05);
			char tag[24];
			snprintf (tag, sizeof (tag), "  w%04X", s_aReg[r]);
			line4 (tag);
		}
	}

#undef APP

	// Leave a sane launch state: force Konami mode so the menu's
	// 0x8000/0xA000 bank stores latch, then restore the default bank mapping
	// (banks 0..3 = p0..p3). In Konami mode page0 latches at 0x5000-0x57FF,
	// page1 at 0x6000, page2 at 0x8000 and page3 at 0xA000.
	MsxBus_Write (MsxBusSlot1, 0x7FFE, 0x20);
	MsxBus_Write (MsxBusSlot1, 0x5000, 0x00);
	MsxBus_Write (MsxBusSlot1, 0x6000, 0x01);
	MsxBus_Write (MsxBusSlot1, 0x8000, 0x02);
	MsxBus_Write (MsxBusSlot1, 0xA000, 0x03);

	unsigned hFile = m_FileSystem.FileCreate ("MFRPROBE.TXT");
	if (hFile != 0)
	{
		m_FileSystem.FileWrite (hFile, pBuf, nSize);
		m_FileSystem.FileClose (hFile);
	}
	WriteLog ("msxbus", "MFRPROBE.TXT written (mapper probe, Konami mode forced)");

	delete[] pBuf;
}

// Diagnostic: report the RPMC bus counters as a file on the data partition so
// they can be read back on a PC. The log itself is RAM-buffered (log=file) and
// cannot be flushed (a small FAT write hangs this Circle build), so the report
// is padded to 128 KiB - the same size class as the cartridge dumps and PPM
// frames, which write reliably. Called once per heartbeat from the MSX task.
void CKernel::DumpMsxbusDiag (unsigned long long nFrame, unsigned nTicks)
{
	if (!m_bFsMounted)
	{
		return;
	}

	MsxBusStats Stats;
	MsxBus_GetStats (&Stats);

	const unsigned nSize = 0x20000;		// 128 KiB
	unsigned char *pBuf = new unsigned char[nSize];
	if (pBuf == 0)
	{
		return;
	}
	memset (pBuf, 0, nSize);

	snprintf ((char *) pBuf, 256,
		"MSXBUS DIAG\n"
		"frame=%llu ticks=%u\n"
		"reads1=%lu reads3=%lu writes1=%lu writes3=%lu\n"
		"ioreads=%lu iowrites=%lu\n"
		"waititers=%lu waittimeouts=%lu slowops=%lu\n"
		"cachehits=%lu cachemisses=%lu\n",
		nFrame, nTicks,
		Stats.nMemReads[MsxBusSlot1], Stats.nMemReads[MsxBusSlot3],
		Stats.nMemWrites[MsxBusSlot1], Stats.nMemWrites[MsxBusSlot3],
		Stats.nIoReads, Stats.nIoWrites,
		Stats.nWaitIters, Stats.nWaitTimeouts, Stats.nSlowOps,
		Stats.nCacheHits, Stats.nCacheMisses);

	// Machine-side state at this frame: the physical MegaFlashROM menu decides
	// RAM is missing and aborts, so dump exactly what it saw - the current slot
	// register, per-page active slots, the current-slot marker (0xE200) the
	// scan skips, the RAMAD result (0xF341-3) and EXPTBL. Padded file, so it
	// writes reliably (see note above).
	if (m_pMachine != 0)
	{
		UInt8 *pRam = m_pMachine->slots[3].subslots[0].data;
		unsigned nPc = 0;
		if (m_pMachine->z80 != 0)
		{
			nPc = ((R800 *) m_pMachine->z80)->regs.PC.W;
		}

		snprintf ((char *) pBuf + 256, 256,
			"MSX STATE\n"
			"pc=%04X slotReg=%02X active=%d %d %d %d\n"
			"E210=%02X E200=%02X F3E9=%02X RAMAD=%02X %02X %02X\n"
			"EXPTBL=%02X %02X %02X %02X\n"
			"F380=%02X %02X %02X %02X %02X %02X %02X %02X\n",
			nPc, m_pMachine->slotReg,
			m_pMachine->activeSlot[0], m_pMachine->activeSlot[1],
			m_pMachine->activeSlot[2], m_pMachine->activeSlot[3],
			pRam[0xE210], pRam[0xE200], pRam[0xF3E9],
			pRam[0xF341], pRam[0xF342], pRam[0xF343],
			pRam[0xFCC1], pRam[0xFCC2], pRam[0xFCC3], pRam[0xFCC4],
			pRam[0xF380], pRam[0xF381], pRam[0xF382], pRam[0xF383],
			pRam[0xF384], pRam[0xF385], pRam[0xF386], pRam[0xF387]);

		// Slot/MFR event log: page-1 (port 0xA8) transitions and every write
		// to 0xE200/0xE210, each with the store PC. Shows whether the
		// cartridge INIT ran once or more and which page-1 slot each saw.
		{
			char *pEvt = (char *) pBuf + 512;
			unsigned nEvt = msx_slot_event_count ();
			unsigned nOff = (unsigned) snprintf (pEvt, 128,
				"SLOT EVT count=%u\n", nEvt);
			for (unsigned i = 0; i < nEvt; i++)
			{
				unsigned nPcE = 0, nPortE = 0, nValE = 0;
				if (!msx_slot_event_get (i, &nPcE, &nPortE, &nValE))
				{
					break;
				}
				const char *pName = (nPortE == 0) ? "A8" :
				                    (nPortE == 1) ? "E200" : "E210";
				nOff += (unsigned) snprintf (pEvt + nOff, 64,
					"%03u %s=%02X pc=%04X\n", i, pName, nValE, nPcE);
				if (nOff > 9000)
				{
					break;
				}
			}
		}
	}

	// Bank-switch log: the physical cart's memory accesses in 0x4000-0xBFFF.
	// Tells whether the MFR menu's bank-register stores reached the cartridge
	// (WRITES) and, critically, whether the loader's read-back of the entry
	// vectors (first bytes of each 8 KiB bank) changed after the store - i.e.
	// whether the physical bank switch actually took effect.
	{
		char *pLog = (char *) pBuf + 0x4000;
		unsigned nCap = 0x10000;	// 64 KiB region for the log
		unsigned nOff = (unsigned) snprintf (pLog, 128,
			"BUS LOG writes=%d reads=%d\n",
			MsxBus_LogWriteCount (), MsxBus_LogReadCount ());

		int nW = MsxBus_LogWriteCount ();
		nOff += (unsigned) snprintf (pLog + nOff, 64, "-- writes --\n");
		for (int i = 0; i < nW && nOff < nCap - 64; i++)
		{
			uint16_t nA = 0; uint8_t nS = 0, nV = 0;
			if (!MsxBus_LogWriteGet (i, &nA, &nS, &nV)) break;
			nOff += (unsigned) snprintf (pLog + nOff, 32,
				"W%u %04X=%02X\n", nS, nA, nV);
		}

		int nR = MsxBus_LogReadCount ();
		nOff += (unsigned) snprintf (pLog + nOff, 64, "-- reads --\n");
		for (int i = 0; i < nR && nOff < nCap - 64; i++)
		{
			uint16_t nA = 0; uint8_t nV = 0;
			if (!MsxBus_LogReadGet (i, &nA, &nV)) break;
			nOff += (unsigned) snprintf (pLog + nOff, 32,
				"R %04X=%02X\n", nA, nV);
		}
	}

	char sName[16];
	snprintf (sName, sizeof (sName), "MB%06X.STA", (unsigned) (nFrame & 0xFFFFFFu));

	unsigned hFile = m_FileSystem.FileCreate (sName);
	if (hFile != 0)
	{
		m_FileSystem.FileWrite (hFile, pBuf, nSize);
		m_FileSystem.FileClose (hFile);
	}

	delete[] pBuf;
}

boolean CKernel::ClaimCore0Reset (void)
{
	if (!m_bResetArmed)
	{
		return FALSE;
	}

	m_bResetArmed = FALSE;
	DataMemBarrier ();
	return TRUE;
}

boolean CKernel::ClaimCore0DiskSwap (void)
{
	if (!m_bDiskSwapArmed)
	{
		return FALSE;
	}

	m_bDiskSwapArmed = FALSE;
	DataMemBarrier ();
	return TRUE;
}

boolean CKernel::ClaimCore0Capture (void)
{
	if (!m_bCaptureArmed)
	{
		return FALSE;
	}

	m_bCaptureArmed = FALSE;
	DataMemBarrier ();
	return TRUE;
}

boolean CKernel::TakeLogFlushRequest (void)
{
	if (!m_bLogFlushReq)
	{
		return FALSE;
	}

	m_bLogFlushReq = FALSE;
	DataMemBarrier ();
	return TRUE;
}

boolean CKernel::TakeDiskFlushRequest (void)
{
	if (!m_bDiskFlushReq)
	{
		return FALSE;
	}

	m_bDiskFlushReq = FALSE;
	DataMemBarrier ();
	return TRUE;
}

const char *CKernel::GetAudioDestLabel (void) const
{
	switch (m_nAudioDest)
	{
	case MSX_OUTPUT_JACK:	return "JACK";
	case MSX_OUTPUT_HDMI:	return "HDMI";
	default:		return "HDMI+JACK";	// MSX_OUTPUT_AUTO: both sinks
	}
}

// Core 1 -> core 0 handoff: publish the destination for the menu label,
// then arm the request the Run() loop consumes. The barrier between the
// two writes keeps the label visible before the request can fire.
void CKernel::SetAudioDest (int nOutput)
{
	m_nAudioDest = nOutput;
	DataMemBarrier ();
	m_nAudioDestReq = nOutput;
}

int CKernel::TakeAudioDestRequest (void)
{
	DataMemBarrier ();
	int nOutput = m_nAudioDestReq;
	if (nOutput < 0)
	{
		return -1;
	}
	m_nAudioDestReq = -1;
	return nOutput;
}

#ifdef ARM_ALLOW_MULTI_CORE
// Core 1 entry of the multi-core partition: spin until Run() has created
// the machine and the frame-loop object, then run the emulator loop
// (never returns). Cores 2 and 3 are unused; EntrySecondary halts them
// after Run() returns.
void CMSXMultiCore::Run (unsigned nCore)
{
	if (nCore != 1)
	{
		return;
	}

	// The emulator core never takes interrupts: pacing polls the CLO,
	// reset/audio handshakes are polled flags, and the sound queue write
	// is a spinlock ring push. Circle enables IRQs on secondaries
	// (EntrySecondary), but the Pi's legacy interrupt controller presents
	// the GPU IRQ sources to every core - a VCHIQ/USB interrupt landing
	// here steals time straight from the frame loop (HDMI audio raises
	// that rate). Core 0 services all of them; mask them here.
	DisableIRQs ();

	while (!m_pKernel->IsMsxGo ())
	{
		// spin: core 0 is still building the machine
	}
	DataMemBarrier ();

	m_pKernel->GetMsxTask ()->Run ();
}
#endif

void CKernel::DiagLog (const char *pText)
{
	LogLine (pText);
}

// Write one captured RGB frame as a PPM (P6) file at its native size: 256 or
// 512 dots wide (SCREEN 6/7) and 192 or 212 rows for V9938 bitmap modes.
void CKernel::WriteFrame (const unsigned char *pFrame, unsigned int nWidth,
                          unsigned int nHeight, unsigned int nFrameNo)
{
	if (!m_bFsMounted)
	{
		return;
	}

	char sName[16];
	snprintf (sName, sizeof(sName), "msxf%u.ppm", nFrameNo);

	unsigned hFile = m_FileSystem.FileCreate (sName);
	if (hFile == 0)
	{
		LogLine ("frame dump: FileCreate failed");
		return;
	}

	unsigned nBytes = nWidth * nHeight * 3u;
	unsigned char sHeader[64];
	unsigned nHeaderLen = snprintf ((char *) sHeader, sizeof(sHeader),
		"P6\n%u %u\n255\n", nWidth, nHeight);

	if (   m_FileSystem.FileWrite (hFile, sHeader, nHeaderLen) != nHeaderLen
	    || m_FileSystem.FileWrite (hFile, pFrame, nBytes) != nBytes)
	{
		m_FileSystem.FileClose (hFile);
		LogLine ("frame dump: FileWrite failed");
		return;
	}

	m_FileSystem.FileClose (hFile);
	LogLine (sName);
}

// Create a capture output file. The configured capture.dir is tried first; if
// that directory cannot be used (missing, or an older FAT build without path
// create support) the same file name is written at the data-partition root,
// which always exists (boot.log lives there). Returns the FAT handle and the
// path that was actually used.
unsigned CKernel::CreateCaptureFile (const char *pLeaf, char *pUsed, unsigned nUsedLen)
{
	if (pUsed != 0 && nUsedLen > 0)
	{
		pUsed[0] = '\0';
	}
	if (pLeaf == 0 || pLeaf[0] == '\0')
	{
		return 0;
	}

	if (m_Config.sCaptureDir[0] != '\0')
	{
		char sName[160];
		snprintf (sName, sizeof sName, "%s/%s", m_Config.sCaptureDir, pLeaf);

		unsigned hFile = m_FileSystem.FileCreate (sName);
		if (hFile != 0)
		{
			if (pUsed != 0)
			{
				snprintf (pUsed, nUsedLen, "%s", sName);
			}
			return hFile;
		}

		hFile = m_FileSystem.FileCreate (pLeaf);
		if (hFile != 0)
		{
			char sDiag[160];
			snprintf (sDiag, sizeof sDiag,
				  "capture: cannot use dir '%s', wrote %s at the partition root",
				  m_Config.sCaptureDir, pLeaf);
			LogLine (sDiag);
			if (pUsed != 0)
			{
				snprintf (pUsed, nUsedLen, "%s", pLeaf);
			}
			return hFile;
		}

		return 0;
	}

	unsigned hFile = m_FileSystem.FileCreate (pLeaf);
	if (hFile != 0 && pUsed != 0)
	{
		snprintf (pUsed, nUsedLen, "%s", pLeaf);
	}
	return hFile;
}

void CKernel::CaptureFrameAndVdp (void)
{
	m_bCaptureWritten = FALSE;

	char sDiag[160];
	snprintf (sDiag, sizeof sDiag, "capture: enter (fs=%d machine=%p dir=%s)",
		  (int) m_bFsMounted, (void *) m_pMachine, m_Config.sCaptureDir);
	LogLine (sDiag);

	// Save the RAM log to boot.log first, so the ALT+F10 request and this
	// entry line are on the card even if the capture path fails below.
	FlushFileLog ();

	if (!m_bFsMounted || m_pMachine == 0)
	{
		LogLine ("capture: SD data partition or machine unavailable");
		FlushFileLog ();	// best effort: only writes when mounted
		return;
	}

	unsigned nFrame = (unsigned) (m_nFrames & 0x0FFFFFFF);

	char sLeaf[64];
	char sUsed[160];
	snprintf (sLeaf, sizeof sLeaf, "F%07X.VDS", nFrame);
	unsigned hFile = CreateCaptureFile (sLeaf, sUsed, sizeof sUsed);
	if (hFile == 0)
	{
		snprintf (sDiag, sizeof sDiag, "capture: cannot create VDP state: %s/%s",
			  m_Config.sCaptureDir, sLeaf);
		LogLine (sDiag);
		FlushFileLog ();
		return;
	}

	static const char sMagic[8] = {'M','S','X','V','D','P','S','1'};
	uint32_t aInfo[4];
	uint8_t aStatus[4] = {0,0,0,0};
	uint8_t aEmptyPalette[16 * 3] = {0};
	const uint8_t *pRegisters;
	const uint8_t *pPalette = aEmptyPalette;
	const uint8_t *pVRAM;
	unsigned nVRAM;
	const V9938 *pV9938 = 0;
	if (m_pMachine->machineType == MSX_MACHINE_MSX2)
	{
		pV9938 = (const V9938 *) m_pMachine->vdp;
		pRegisters = pV9938->reg;
		memcpy (aStatus, pV9938->status, sizeof aStatus);
		pPalette = &pV9938->palette[0][0];
		pVRAM = pV9938->vram;
		nVRAM = sizeof pV9938->vram;
	}
	else
	{
		const TMS9918 *pVdp = (const TMS9918 *) m_pMachine->vdp;
		pRegisters = pVdp->reg;
		aStatus[0] = (uint8_t) pVdp->status;
		aStatus[1] = (uint8_t) (pVdp->irq != 0);
		pVRAM = pVdp->vram;
		nVRAM = pVdp->vram_size;
	}
	aInfo[0] = 1; /* capture format version */
	aInfo[1] = (uint32_t) m_pMachine->machineType;
	aInfo[2] = nFrame;
	aInfo[3] = nVRAM;
	boolean bOK =
		m_FileSystem.FileWrite (hFile, (void *) sMagic, sizeof sMagic) == sizeof sMagic
		&& m_FileSystem.FileWrite (hFile, aInfo, sizeof aInfo) == sizeof aInfo
		&& m_FileSystem.FileWrite (hFile, (void *) pRegisters, 64) == 64
		&& m_FileSystem.FileWrite (hFile, aStatus, sizeof aStatus) == sizeof aStatus
		&& m_FileSystem.FileWrite (hFile, (void *) pPalette, 48) == 48
		&& m_FileSystem.FileWrite (hFile, (void *) pVRAM, nVRAM) == nVRAM;
	m_FileSystem.FileClose (hFile);
	if (bOK)
	{
		m_bCaptureWritten = TRUE;
		snprintf (sDiag, sizeof sDiag, "capture: VDP state saved: %s", sUsed);
		LogLine (sDiag);
	}
	else
	{
		LogLine ("capture: VDP state write failed");
	}
	if (bOK && pV9938 != 0)
	{
		const unsigned nCommandLogSize = 1048576;
		char *pCommandLog = (char *) malloc (nCommandLogSize);
		if (pCommandLog == 0)
		{
			LogLine ("capture: cannot allocate VDP command log buffer");
		}
		else
		{
			unsigned nUsed = 0;
			int n = snprintf (pCommandLog, nCommandLogSize,
				"MSXVDPCMD1\ntotal_launches=%u\nretained=%u\n",
				(unsigned) pV9938->commandSequence,
				(unsigned) pV9938->commandHistoryCount);
			if (n > 0 && (unsigned)n < nCommandLogSize)
				nUsed = (unsigned)n;
			for (unsigned i = 0; i < 256 && nUsed < nCommandLogSize; i++)
			{
				if (!pV9938->commandCounts[i]) continue;
				n = snprintf (pCommandLog + nUsed, nCommandLogSize - nUsed,
					     "count %02X %u\n", i,
					     (unsigned) pV9938->commandCounts[i]);
				if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
				{
					nUsed = nCommandLogSize;
					break;
				}
				nUsed += (unsigned)n;
			}
			unsigned oldest = (pV9938->commandHistoryNext +
					   V9938_COMMAND_HISTORY_CAPACITY -
					   pV9938->commandHistoryCount) %
					  V9938_COMMAND_HISTORY_CAPACITY;
			for (unsigned i = 0; i < pV9938->commandHistoryCount &&
			     nUsed < nCommandLogSize; i++)
			{
				const V9938_CommandEvent *event = &pV9938->commandHistory[
					(oldest + i) % V9938_COMMAND_HISTORY_CAPACITY];
				const uint8_t *r = event->registers;
				unsigned sx = r[0] | ((unsigned)(r[1] & 1) << 8);
				unsigned sy = r[2] | ((unsigned)(r[3] & 3) << 8);
				unsigned dx = r[4] | ((unsigned)(r[5] & 1) << 8);
				unsigned dy = r[6] | ((unsigned)(r[7] & 3) << 8);
				unsigned nx = r[8] | ((unsigned)(r[9] & 3) << 8);
				unsigned ny = r[10] | ((unsigned)(r[11] & 3) << 8);
				n = snprintf (pCommandLog + nUsed, nCommandLogSize - nUsed,
					     "%u time=%u pc=%04X cmd=%02X arg=%02X sx=%03X sy=%03X "
					     "dx=%03X dy=%03X nx=%03X ny=%03X col=%02X\n",
					     (unsigned) event->sequence,
					     (unsigned) event->cpuTime, (unsigned) event->cpuPc,
					     r[14], r[13], sx, sy, dx, dy, nx,
					     ny, r[12]);
				if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
				{
					nUsed = nCommandLogSize;
					break;
				}
				nUsed += (unsigned)n;
			}
			if (nUsed < nCommandLogSize)
			{
				n = snprintf (pCommandLog + nUsed, nCommandLogSize - nUsed,
					     "vram_reads=%u vram_writes=%u\n",
					     (unsigned) pV9938->vramReadCount,
					     (unsigned) pV9938->vramWriteCount);
				if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
					nUsed = nCommandLogSize;
				else
					nUsed += (unsigned)n;
			}
			for (unsigned i = 0; i < 8 && nUsed < nCommandLogSize; i++)
			{
				n = snprintf (pCommandLog + nUsed, nCommandLogSize - nUsed,
					     "bank %u reads=%u writes=%u\n", i,
					     (unsigned) pV9938->vramReadsByBank[i],
					     (unsigned) pV9938->vramWritesByBank[i]);
				if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
				{
					nUsed = nCommandLogSize;
					break;
				}
				nUsed += (unsigned)n;
			}
			unsigned oldestAccess = (pV9938->vramAccessHistoryNext +
						 V9938_VRAM_ACCESS_HISTORY_CAPACITY -
						 pV9938->vramAccessHistoryCount) %
						V9938_VRAM_ACCESS_HISTORY_CAPACITY;
			for (unsigned i = 0; i < pV9938->vramAccessHistoryCount &&
			     nUsed < nCommandLogSize; i++)
			{
				const V9938_VramAccessEvent *event =
					&pV9938->vramAccessHistory[(oldestAccess + i) %
								   V9938_VRAM_ACCESS_HISTORY_CAPACITY];
				n = snprintf (pCommandLog + nUsed, nCommandLogSize - nUsed,
					     "vram %u %c %05X %02X\n", (unsigned) event->sequence,
					     event->write ? 'W' : 'R', (unsigned) event->address,
					     event->data);
				if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
				{
					nUsed = nCommandLogSize;
					break;
				}
				nUsed += (unsigned)n;
			}
			unsigned oldestTransfer = (pV9938->transferHistoryNext +
						   V9938_TRANSFER_HISTORY_CAPACITY -
						   pV9938->transferHistoryCount) %
						  V9938_TRANSFER_HISTORY_CAPACITY;
			for (unsigned i = 0; i < pV9938->transferHistoryCount &&
			     nUsed < nCommandLogSize; i++)
			{
				const V9938_TransferEvent *event = &pV9938->transferHistory[
					(oldestTransfer + i) % V9938_TRANSFER_HISTORY_CAPACITY];
				n = snprintf (pCommandLog + nUsed, nCommandLogSize - nUsed,
						     "data %u %u %u TR=%u %05X %02X\n",
						     (unsigned) event->sequence,
						     (unsigned) event->commandSequence,
						     (unsigned) event->cpuTime,
						     (unsigned) event->trReadyBefore,
						     (unsigned) event->address, event->data);
				if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
				{
					nUsed = nCommandLogSize;
					break;
				}
				nUsed += (unsigned)n;
			}
			unsigned oldestStatus = (pV9938->statusReadHistoryNext +
					  V9938_STATUS_HISTORY_CAPACITY -
					  pV9938->statusReadHistoryCount) %
					 V9938_STATUS_HISTORY_CAPACITY;
			for (unsigned i = 0; i < pV9938->statusReadHistoryCount &&
			     nUsed < nCommandLogSize; i++)
			{
				const V9938_StatusEvent *event = &pV9938->statusReadHistory[
					(oldestStatus + i) % V9938_STATUS_HISTORY_CAPACITY];
				n = snprintf (pCommandLog + nUsed, nCommandLogSize - nUsed,
					     "status %u time=%u pc=%04X reg=%u value=%02X\n",
					     (unsigned) event->sequence,
					     (unsigned) event->cpuTime, (unsigned) event->cpuPc,
					     (unsigned) event->reg, (unsigned) event->value);
				if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
				{
					nUsed = nCommandLogSize;
					break;
				}
				nUsed += (unsigned)n;
			}
			/* Record the line-latched display state transitions as well as the
			 * final register snapshot. This distinguishes a missing raster split
			 * from one placed outside the visible rows. */
			unsigned nRasterTransitions = 0;
			if (pV9938->lineStateValid)
			{
				nRasterTransitions = 1;
				for (unsigned i = 1; i < v9938_frame_lines(pV9938); i++)
				{
					if (memcmp (&pV9938->lineState[i - 1],
						    &pV9938->lineState[i],
						    sizeof pV9938->lineState[i]) != 0)
						nRasterTransitions++;
				}
			}
			n = snprintf (pCommandLog + nUsed, nCommandLogSize - nUsed,
				     "raster_trace valid=%u transitions=%u\n",
				     pV9938->lineStateValid, nRasterTransitions);
			if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
				nUsed = nCommandLogSize;
			else
				nUsed += (unsigned)n;
			if (pV9938->lineStateValid && nUsed < nCommandLogSize)
			{
				for (unsigned i = 0; i < v9938_frame_lines(pV9938) &&
				     nUsed < nCommandLogSize; i++)
				{
					if (i != 0 && memcmp (&pV9938->lineState[i - 1],
							      &pV9938->lineState[i],
							      sizeof pV9938->lineState[i]) == 0)
						continue;
					const V9938_LineState *line = &pV9938->lineState[i];
					n = snprintf (pCommandLog + nUsed,
						     nCommandLogSize - nUsed,
						     "raster %03u R2=%02X R7=%02X R23=%02X "
						     "R25=%02X R26=%02X R27=%02X "
						     "R1=%02X R5=%02X R6=%02X R8=%02X R11=%02X\n", i,
						     line->r2, line->r7, line->r23, line->r25,
						     line->r26, line->r27, line->r1, line->r5,
						     line->r6, line->r8, line->r11);
					if (n < 0 || (unsigned)n >= nCommandLogSize - nUsed)
					{
						nUsed = nCommandLogSize;
						break;
					}
					nUsed += (unsigned)n;
				}
			}
			char sCommandLeaf[64];
			char sCommandUsed[160];
			snprintf (sCommandLeaf, sizeof sCommandLeaf, "F%07X.CMD", nFrame);
			hFile = CreateCaptureFile (sCommandLeaf, sCommandUsed,
						   sizeof sCommandUsed);
			if (hFile == 0)
			{
				LogLine ("capture: cannot create VDP command log");
			}
			else
			{
				boolean bCommandOK = nUsed < nCommandLogSize &&
					m_FileSystem.FileWrite (hFile, pCommandLog, nUsed) == nUsed;
				m_FileSystem.FileClose (hFile);
				if (bCommandOK)
				{
					snprintf (sDiag, sizeof sDiag,
						  "capture: VDP command log saved: %s",
						  sCommandUsed);
					LogLine (sDiag);
				}
				else
				{
					LogLine ("capture: VDP command log write failed");
				}
			}
			free (pCommandLog);
		}
	}
	unsigned nImageWidth = 0;
	unsigned nImageHeight = 0;
	// This buffer is needed only for ALT+F10. Keeping it in BSS would push
	// Circle's kernel past KERNEL_MAX_SIZE and halt before the screen starts.
	const unsigned nRGBCapacity = V9938_MAX_DISPLAY_WIDTH *
		V9938_MAX_DISPLAY_LINES * 3u;
	unsigned char *pCaptureRGB = (unsigned char *) malloc (nRGBCapacity);
	if (pCaptureRGB != 0 &&
	    VDPBlit_CaptureRGB (m_pMachine, pCaptureRGB, nRGBCapacity,
	                        &nImageWidth, &nImageHeight))
	{
		char sImageLeaf[64];
		char sImageUsed[160];
		snprintf (sImageLeaf, sizeof sImageLeaf, "F%07X.PPM", nFrame);
		hFile = CreateCaptureFile (sImageLeaf, sImageUsed, sizeof sImageUsed);
		if (hFile == 0)
		{
			LogLine ("capture: cannot create PPM image");
		}
		else
		{
			char sPpmHeader[64];
			unsigned nHeaderBytes = snprintf (sPpmHeader, sizeof sPpmHeader,
			                                  "P6\n%u %u\n255\n",
			                                  nImageWidth, nImageHeight);
			unsigned nImageBytes = nImageWidth * nImageHeight * 3u;
			boolean bImageOK =
				m_FileSystem.FileWrite (hFile, (void *) sPpmHeader,
					nHeaderBytes) == nHeaderBytes
				&& m_FileSystem.FileWrite (hFile, pCaptureRGB,
					nImageBytes) == nImageBytes;
			m_FileSystem.FileClose (hFile);
			if (bImageOK)
			{
				snprintf (sDiag, sizeof sDiag,
					  "capture: PPM image saved: %s", sImageUsed);
				LogLine (sDiag);
			}
			else
			{
				LogLine ("capture: PPM image write failed");
			}
		}
	}
	else
		LogLine (pCaptureRGB ? "capture: framebuffer unavailable" :
			 "capture: RGB allocation failed");
	free (pCaptureRGB);

	// Flush again so the outcome of this capture attempt is on the card.
	FlushFileLog ();
}
