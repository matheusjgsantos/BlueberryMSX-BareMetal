#ifndef V9938_H
#define V9938_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define V9938_COMMAND_HISTORY_CAPACITY 1024
#define V9938_STATUS_HISTORY_CAPACITY 1024
#define V9938_VRAM_ACCESS_HISTORY_CAPACITY 2048
#define V9938_TRANSFER_HISTORY_CAPACITY 16384

/* NTSC V9938 frame height in raster lines. */
#define V9938_FRAME_LINES 262
/* PAL frame height (R#9 bit 1 selects PAL timing). */
#define V9938_PAL_LINES 313
/* Largest frame height; the per-raster-line state is sized for this. */
#define V9938_MAX_FRAME_LINES 313
/* Maximum active display rows produced by v9938_render(). Callers must size
 * output buffers for this many rows; the function reports the actual height. */
#define V9938_MAX_DISPLAY_LINES 212
/* Maximum active display width. SCREEN 6/7 scan out 512 dots; the 256-dot
 * modes (and the still-downsampled TEXT2 path) use the left half. */
#define V9938_MAX_DISPLAY_WIDTH 512

/* Display registers latched per raster line. A program may rewrite the
 * display address while the frame is being scanned (a raster split, e.g. a
 * fixed HUD followed by a scrolled playfield); the renderer must draw each
 * line with the values that were in effect while that line was scanned. */
typedef struct {
    uint8_t r0;  /* R#0 mode bits (M3/M4/M5 + TEXT2) */
    uint8_t r1;  /* R#1 display enable / mode / sprite size and magnification */
    uint8_t r2;  /* R#2 display page / name table base */
    uint8_t r3;  /* R#3 colour / blink table base */
    uint8_t r4;  /* R#4 pattern table base */
    uint8_t r5;  /* R#5 sprite attribute and colour table */
    uint8_t r6;  /* R#6 sprite pattern table */
    uint8_t r7;  /* R#7 backdrop (colour 0) */
    uint8_t r8;  /* R#8 sprite disable / colour-0 opacity */
    uint8_t r9;  /* R#9 192/212-line selection */
    uint8_t r10; /* R#10 colour table high bits */
    uint8_t r11; /* R#11 sprite attribute table high bits */
    uint8_t r12; /* R#12 TEXT2 blink colours */
    uint8_t r18; /* R#18 vertical/horizontal set-adjust */
    uint8_t r19; /* R#19 line interrupt */
    uint8_t r23; /* R#23 vertical scroll */
    uint8_t r25; /* R#25 horizontal scroll high + page select */
    uint8_t r26; /* R#26 horizontal scroll high bits */
    uint8_t r27; /* R#27 horizontal scroll low bits */
    /* Palette in force on this line. A palette write replaces the snapshot for
     * the current and later lines, just like a display-register write. */
    uint8_t palette[16][3];
} V9938_LineState;

typedef struct {
    uint32_t sequence;
    uint32_t cpuTime;
    uint16_t cpuPc;
    uint8_t registers[15]; /* R#32 through R#46, inclusive. */
} V9938_CommandEvent;

typedef struct {
    uint32_t sequence;
    uint32_t cpuTime;
    uint16_t cpuPc;
    uint8_t reg;   /* status register selected by R#15 (0-9). */
    uint8_t value;
} V9938_StatusEvent;

typedef struct {
    uint32_t sequence;
    uint32_t address;
    uint8_t data;
    uint8_t write;
} V9938_VramAccessEvent;

typedef struct {
    uint32_t sequence;
    uint32_t commandSequence;
    uint32_t cpuTime;
    uint32_t address;
    uint8_t command;
    uint8_t data;
    uint8_t trReadyBefore;
} V9938_TransferEvent;

/* V9938 MSX2 VDP */
typedef struct {
    uint8_t reg[64];
    uint8_t status[10];
    uint8_t vram[0x20000];
    uint8_t palette[16][3];
    uint16_t address;
    uint8_t readBuffer;
    uint8_t latch;
    uint8_t controlLatch;
    uint8_t controlPending;
    uint8_t statusSelect;
    uint8_t irq;
    uint8_t paletteIndex;
    uint8_t paletteFirst;
    uint8_t palettePending;
    uint8_t transferCommand, transferOp, transferMode;
    uint16_t transferX, transferY;
    uint16_t transferRowX, transferRowN;
    int16_t transferStepX, transferStepY;
    uint16_t transferRemainingX, transferRemainingY;
    uint16_t transferRowWidth;
    uint8_t transferActive;
    uint8_t transferData;
    uint8_t transferColorPending;
    uint8_t commandColor;
    uint8_t commandBusy;
    uint32_t commandBusyUntil;
    /* R#46 readback: LO is the low nibble of the last command, CM the high
     * nibble while it is executing (zero once done/aborted), matching
     * blueMSX vdpCmdPeek. */
    uint8_t commandLo;
    uint8_t commandCm;
    /* Initial NY for a CPU-transfer command, so completion can report the
     * remaining NY register value. */
    uint16_t transferNy;
    /* R#19 line (H-blank) interrupt: latched when the beam reaches the
     * selected line, reported and acknowledged by reading S#1 bit 0. */
    uint8_t hintPending;
    uint32_t commandCounts[256];
    uint32_t commandSequence;
    uint32_t traceCpuTime;
    uint16_t traceCpuPc;
    V9938_CommandEvent commandHistory[V9938_COMMAND_HISTORY_CAPACITY];
    uint16_t commandHistoryNext;
    uint16_t commandHistoryCount;
    uint32_t statusReadSequence;
    V9938_StatusEvent statusReadHistory[V9938_STATUS_HISTORY_CAPACITY];
    uint16_t statusReadHistoryNext;
    uint16_t statusReadHistoryCount;
    uint32_t vramAccessSequence;
    uint32_t vramReadCount;
    uint32_t vramWriteCount;
    uint32_t vramReadsByBank[8];
    uint32_t vramWritesByBank[8];
    V9938_VramAccessEvent vramAccessHistory[V9938_VRAM_ACCESS_HISTORY_CAPACITY];
    uint16_t vramAccessHistoryNext;
    uint16_t vramAccessHistoryCount;
    uint32_t transferDataSequence;
    V9938_TransferEvent transferHistory[V9938_TRANSFER_HISTORY_CAPACITY];
    uint16_t transferHistoryNext;
    uint16_t transferHistoryCount;
    /* Per-raster-line display state for the frame currently being scanned.
     * lineStateValid is cleared until the host announces a frame boundary, so
     * a bare v9938_write/render sequence keeps using one register snapshot. */
    V9938_LineState lineState[V9938_MAX_FRAME_LINES];
    uint8_t lineStateValid;
    uint16_t currentLine;
    /* R#9 bit 1 selects PAL timing (313 lines, 50 Hz). The reference fixes
     * this at frame start (openMSX VDP::frameStart). */
    uint8_t palTiming;
    /* Set when sprite status has been evaluated by the beam-time path for
     * this frame; the renderer then must not mutate S#0/S#3-6. */
    uint8_t spriteStatusEvaluated;
    /* TEXT2 blink. R#13 high/low nibble select the ON/OFF period in units of
     * ten frames and R#12 supplies the alternate colours; the phase toggles on
     * the frame clock (openMSX VDP::frameStart). The undocumented R#1 bit 2
     * "fast blink" mode is not emulated. */
    uint8_t blinkState;
    uint16_t blinkCount;
    /* Incremental command engine (machine-driven timing mode). Direct VDP
     * users keep the immediate semantics used by the device tests; the MSX
     * machine enables timing so commands execute against the emulated beam. */
    uint8_t timingActive;
    uint32_t commandLastElapsed;
    uint32_t commandBudget;
    uint8_t commandIncremental;
    uint8_t commandOp;
    uint8_t commandArg;
    uint8_t commandSourceColor;
    uint32_t commandIndex;
    uint32_t commandTotal;
    uint16_t commandDX, commandDY, commandSX, commandSY;
    uint16_t commandNX, commandNY, commandInitialNY;
    int16_t commandStepX, commandStepY;
    int commandLineASX, commandLineAn;
    int commandLineNX, commandLineNY;
    int commandLineX, commandLineY;
    int commandLineTX, commandLineTY;
    uint8_t commandLineXMajor;
} V9938;

V9938* v9938_create(void);
void v9938_destroy(V9938 *vdp);
uint8_t v9938_read(V9938 *vdp, unsigned addr);
void v9938_write(V9938 *vdp, unsigned addr, uint8_t data);
uint8_t v9938_read_port(V9938 *vdp, unsigned port);
void v9938_write_port(V9938 *vdp, unsigned port, uint8_t data);
void v9938_gen_sync_irq(V9938 *vdp);
int v9938_irq_pending(const V9938 *vdp);
/* R#9 bit 3 interlace enable and S#2 bit 1 even/odd field status. */
int v9938_interlaced(const V9938 *vdp);
int v9938_field_odd(const V9938 *vdp);
/* R#9 bit 1 PAL timing (fixed at frame start) and the resulting frame
 * height in raster lines (262 NTSC / 313 PAL). */
int v9938_pal_timing(const V9938 *vdp);
unsigned v9938_frame_lines(const V9938 *vdp);

/* Announce the start of a scanned frame: the per-raster-line display state is
 * seeded from the current registers and subsequent register writes are
 * latched for the lines that have not been scanned yet. Call once per frame,
 * before the CPU runs, for correct raster-split rendering. */
void v9938_frame_start(V9938 *vdp);

/* Enable machine-driven incremental command execution. Direct device users
 * leave this off and keep immediate command semantics; the MSX machine turns
 * it on so commands advance with the emulated beam. */
void v9938_set_timing_mode(V9938 *vdp, int enabled);

/* Report the CPU's position inside the frame (elapsed/frame in master ticks)
 * so register writes can be attributed to the raster line being scanned.
 * Call before dispatching a VDP port write. */
void v9938_set_frame_time(V9938 *vdp, unsigned elapsed, unsigned frameTicks);
/* Record the CPU's current emulated master-clock time for the next VDP I/O. */
void v9938_set_trace_cpu_time(V9938 *vdp, uint32_t cpuTime);
void v9938_set_trace_cpu_pc(V9938 *vdp, uint16_t cpuPc);

/* Active display width in dots: 512 for SCREEN 6/7, 256 otherwise. */
unsigned v9938_display_width(const V9938 *vdp);

/* Render the current VDP screen as a native-width 32bpp XRGB8888 frame into
 * *out (row pitch of pitch BYTES, at least v9938_display_width() * 4 per row).
 * Returns the active height: 192 lines for legacy/text modes and the 192/212
 * line selection for SCREEN 4-8. The caller must provide space for
 * V9938_MAX_DISPLAY_LINES rows and v9938_display_width() columns. */
unsigned v9938_render(V9938 *vdp, uint32_t *out, int pitch);

/* Get pointer to the VRAM */
uint8_t *v9938_get_vram(V9938 *vdp);

/* Peek register value */
uint8_t v9938_peek_register(const V9938 *vdp, unsigned reg);
uint8_t v9938_peek_status(const V9938 *vdp, unsigned reg);

#ifdef __cplusplus
}
#endif

#endif /* V9938_H */
