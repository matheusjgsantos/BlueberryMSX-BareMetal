#include "v9938.h"
#include "tms9918.h"
#include <string.h>
#include <stdlib.h>

static void sync_d0_command_busy(V9938 *v);
static void command_advance(V9938 *v, uint32_t elapsed_ticks);
static void evaluate_sprite_status_line(V9938 *v, const V9938_LineState *ls,
                                        unsigned m, unsigned y);

#define MAX(a, b) ((a) > (b) ? (a) : (b))

#ifdef V9938_TRACE
/* Diagnostic counters for host-test/vdp_usage_probe.c (compiled out of the
 * target build). */
unsigned v9938_trace_cmd[256];
unsigned v9938_trace_indirect[64];
unsigned v9938_trace_r44_stream;
unsigned v9938_trace_port9b;
unsigned v9938_trace_r44_total;
unsigned v9938_trace_complete;
unsigned v9938_trace_launches;
struct V9938TraceLaunch {
	uint8_t cmd, lo, arg;
	uint16_t dx, dy, sx, sy, nx, ny;
	unsigned r44;
} v9938_trace_launch[32];
#endif

/* TEXT2 is the 80-column text mode: M1 (R#1 bit 4) with R#0 bit 2 set. */
static int is_text2(const V9938 *v)
{
	return (v->reg[1] & 0x10) && (v->reg[0] & 0x04);
}

static unsigned bitmap_mode_regs(uint8_t r0, uint8_t r1)
{
    unsigned m = ((r0 & 0x0E) << 1) |
                 ((r1 & 0x08) >> 2) | ((r1 & 0x10) >> 4);
    return (m == 0x08 || m == 0x0C || m == 0x10 ||
            m == 0x14 || m == 0x1C) ? m : 0;
}

static unsigned bitmap_mode(const V9938 *v)
{
    return bitmap_mode_regs(v->reg[0], v->reg[1]);
}

static void record_command(V9938 *v, uint8_t command)
{
	V9938_CommandEvent *event = &v->commandHistory[v->commandHistoryNext];
	event->sequence = ++v->commandSequence;
	event->cpuTime = v->traceCpuTime;
	event->cpuPc = v->traceCpuPc;
	memcpy(event->registers, &v->reg[32], sizeof event->registers);
	v->commandCounts[command]++;
	v->commandHistoryNext = (uint16_t)((v->commandHistoryNext + 1) %
					    V9938_COMMAND_HISTORY_CAPACITY);
	if (v->commandHistoryCount < V9938_COMMAND_HISTORY_CAPACITY)
		v->commandHistoryCount++;
}

static void record_status_read(V9938 *v, unsigned reg, uint8_t value)
{
	V9938_StatusEvent *event =
		&v->statusReadHistory[v->statusReadHistoryNext];
	event->sequence = ++v->statusReadSequence;
	event->cpuTime = v->traceCpuTime;
	event->cpuPc = v->traceCpuPc;
	event->reg = (uint8_t)reg;
	event->value = value;
	v->statusReadHistoryNext = (uint16_t)((v->statusReadHistoryNext + 1) %
						 V9938_STATUS_HISTORY_CAPACITY);
	if (v->statusReadHistoryCount < V9938_STATUS_HISTORY_CAPACITY)
		v->statusReadHistoryCount++;
}

static void record_vram_access(V9938 *v, unsigned address, uint8_t data,
				int isWrite)
{
	V9938_VramAccessEvent *event =
		&v->vramAccessHistory[v->vramAccessHistoryNext];
	event->sequence = ++v->vramAccessSequence;
	event->address = address & 0x1FFFF;
	event->data = data;
	event->write = (uint8_t)(isWrite != 0);
	if (isWrite)
	{
		v->vramWriteCount++;
		v->vramWritesByBank[event->address >> 14]++;
	}
	else
	{
		v->vramReadCount++;
		v->vramReadsByBank[event->address >> 14]++;
	}
	v->vramAccessHistoryNext = (uint16_t)((v->vramAccessHistoryNext + 1) %
					       V9938_VRAM_ACCESS_HISTORY_CAPACITY);
	if (v->vramAccessHistoryCount < V9938_VRAM_ACCESS_HISTORY_CAPACITY)
		v->vramAccessHistoryCount++;
}

static void record_transfer_data(V9938 *v, unsigned command,
				 unsigned address, uint8_t data, uint8_t trReadyBefore)
{
	V9938_TransferEvent *event = &v->transferHistory[v->transferHistoryNext];
	event->sequence = ++v->transferDataSequence;
	event->commandSequence = v->commandSequence;
	event->cpuTime = v->traceCpuTime;
	event->address = address & 0x1FFFFu;
	event->command = (uint8_t)command;
	event->data = data;
	event->trReadyBefore = trReadyBefore;
	v->transferHistoryNext = (uint16_t)((v->transferHistoryNext + 1) %
					    V9938_TRANSFER_HISTORY_CAPACITY);
	if (v->transferHistoryCount < V9938_TRANSFER_HISTORY_CAPACITY)
		v->transferHistoryCount++;
}

static unsigned mode_width(unsigned m) { return (m == 0x10 || m == 0x14) ? 512 : 256; }
static unsigned mode_mask(unsigned m) { return m == 0x10 ? 3 : (m == 0x1C ? 255 : 15); }

static unsigned pixel_addr(unsigned m, unsigned x, unsigned y)
{
    switch (m) {
    case 0x0C: return ((y & 1023) << 7) | ((x & 255) >> 1);
    case 0x10: return ((y & 1023) << 7) | ((x & 511) >> 2);
    case 0x14: return (((y & 511) << 7) | ((x & 511) >> 2) | ((x & 2) << 15)) & 0x1FFFF;
    default:   return (((y & 511) << 7) | ((x & 255) >> 1) | ((x & 1) << 16)) & 0x1FFFF;
    }
}

static unsigned pixel_shift(unsigned m, unsigned x)
{
    return m == 0x10 ? (((~x) & 3) << 1) : (m == 0x1C ? 0 : (((~x) & 1) << 2));
}

static uint8_t pixel_get(const V9938 *v, unsigned m, unsigned x, unsigned y)
{
    unsigned s = pixel_shift(m, x);
    /* MXS is a V9958 feature; a V9938 always addresses all 128 KiB. */
    unsigned address = pixel_addr(m, x, y) & 0x1FFFF;
    return (uint8_t)((v->vram[address] >> s) & mode_mask(m));
}

/* Raster origin of the display area. Mirrors the reference VDP
 * scheduleDisplayStart: 3 vsync + 13 top erase + top border (9 NTSC, 36 PAL)
 * lines, ten lines less in 212-line mode (212-line mode starts the active
 * area ten lines earlier), plus the R#18 vertical set-adjust. */
static unsigned display_line_zero(const V9938 *v)
{
    return 3u + 13u + (v->palTiming ? 36u : 9u) +
           ((v->reg[9] & 0x80) ? 0u : 10u) +
           (((v->reg[18] >> 4) ^ 0x07) & 0x0Fu);
}

/* Horizontal set-adjust from R#18's low nibble. openMSX stores
 * (R#18 & 0x0F) ^ 0x07 and uses (value - 7) VDP dots; blueMSX computes
 * -sign_extend(R#18 low nibble). The value is the content displacement in
 * output dots: positive moves the active picture right, negative left. */
static int horizontal_adjust(const V9938_LineState *ls)
{
    return (int)((ls->r18 & 0x0Fu) ^ 0x07u) - 7;
}

unsigned v9938_frame_lines(const V9938 *v)
{
    return v && v->palTiming ? V9938_PAL_LINES : V9938_FRAME_LINES;
}

int v9938_pal_timing(const V9938 *v)
{
    return v && v->palTiming;
}

/* Raster line where the R#19 line (H-blank) interrupt is pulsed. R#19 counts
 * visible lines from the top of the display area, so the R#23 vertical scroll
 * shifts it, exactly as the reference VDP does in scheduleHint().
 *
 * The line counter restarts at the top border (openMSX scheduleHScan's
 * lineCountResetTicks = 8 + vertical adjust). A match that falls in the next
 * frame beyond that restart point never occurs; return an out-of-range
 * sentinel for it. */
static unsigned hint_line(const V9938 *v)
{
    unsigned frameLines = v9938_frame_lines(v);
    unsigned raw = display_line_zero(v) +
                   ((v->reg[19] - v->reg[23]) & 0xFFu);
    if (raw >= frameLines) {
        raw -= frameLines;
        unsigned resetLine = 8u + (((v->reg[18] >> 4) ^ 0x07) & 0x0Fu);
        if (raw >= resetLine) return frameLines;
    }
    return raw;
}

static void line_state_current(const V9938 *v, V9938_LineState *ls)
{
    ls->r0 = v->reg[0];
    ls->r1 = v->reg[1];
    ls->r2 = v->reg[2];
    ls->r3 = v->reg[3];
    ls->r4 = v->reg[4];
    ls->r5 = v->reg[5];
    ls->r6 = v->reg[6];
    ls->r7 = v->reg[7];
    ls->r8 = v->reg[8];
    ls->r9 = v->reg[9];
    ls->r10 = v->reg[10];
    ls->r11 = v->reg[11];
    ls->r12 = v->reg[12];
    ls->r18 = v->reg[18];
    ls->r19 = v->reg[19];
    ls->r23 = v->reg[23];
    ls->r25 = v->reg[25];
    ls->r26 = v->reg[26];
    ls->r27 = v->reg[27];
    memcpy(ls->palette, v->palette, sizeof ls->palette);
}

/* A display register changed while the current raster line is being scanned:
 * the new value applies to this line and every line after it in the frame.
 * Frame time zero is the END of the active display. A write in the following
 * vertical-blanking interval applies to the top of the next active display,
 * which follows the raster wrap in this same CPU frame: those writes populate
 * the active-line state that is about to be scanned. This is what lets a
 * VBlank handler select a HUD page before the next line interrupt selects the
 * playfield page. */
static void line_state_record(V9938 *v)
{
    V9938_LineState ls;
    unsigned first;
    if (!v->lineStateValid) return;
    line_state_current(v, &ls);
    unsigned frameLines = v9938_frame_lines(v);
    first = v->currentLine < frameLines ? v->currentLine : 0;

    unsigned activeEnd = display_line_zero(v) +
                         ((v->reg[9] & 0x80) ? 212u : 192u);
    if (v->currentLine >= activeEnd)
        first = 0;
    for (unsigned i = first; i < frameLines; i++)
        v->lineState[i] = ls;
}

/* Raster line whose display state applies to native framebuffer row y.
 * Both 192- and 212-line output start at active display line zero. */
static unsigned frame_line_for_row(const V9938 *v, unsigned y)
{
    unsigned line = display_line_zero(v) + y;
    unsigned frameLines = v9938_frame_lines(v);
    return line < frameLines ? line : frameLines - 1;
}

static const V9938_LineState *line_state_for_row(const V9938 *v, unsigned y,
                                                 V9938_LineState *fallback)
{
    if (!v->lineStateValid) {
        line_state_current(v, fallback);
        return fallback;
    }
    return &v->lineState[frame_line_for_row(v, y)];
}

void v9938_frame_start(V9938 *v)
{
    V9938_LineState ls;
    if (!v) return;
    /* S#2 bit 1 (EO) is the even/odd field flag. It toggles at every frame
     * start (openMSX VDP::frameStart / blueMSX vdpStatus[2] ^= 0x02), so
     * software can use it to detect the field and interlace page. */
    v->status[2] ^= 0x02;
    /* R#9 bit 1 selects PAL timing; the reference fixes it at frame start
     * (openMSX VDP::frameStart). */
    v->palTiming = (v->reg[9] & 0x02) != 0;
    v->spriteStatusEvaluated = 0;
    unsigned frameLines = v9938_frame_lines(v);
    line_state_current(v, &ls);
    for (unsigned i = 0; i < frameLines; i++) v->lineState[i] = ls;
    v->currentLine = (uint16_t)((display_line_zero(v) +
                      ((v->reg[9] & 0x80) ? 212u : 192u)) %
                      frameLines);
    v->lineStateValid = 1;
    /* The machine advances the command clock to the actual CPU time at the
     * frame boundary (including overshoot), then starts a new frame here. */
    v->commandLastElapsed = 0;

    /* TEXT2 blink runs on the frame clock: R#13's high nibble is the ON period
     * in ten-frame units and the low nibble the OFF period. */
    if (v->blinkCount)
    {
        if (--v->blinkCount == 0)
        {
            v->blinkState ^= 1;
            v->blinkCount = (uint16_t)((v->blinkState ? (v->reg[13] >> 4)
                                                      : (v->reg[13] & 0x0F)) * 10);
        }
    }
}

void v9938_set_frame_time(V9938 *v, unsigned elapsed, unsigned frameTicks)
{
    unsigned base, offset, previous;
    if (!v || !frameTicks) return;
    unsigned frameLines = v9938_frame_lines(v);
    unsigned displayStart = display_line_zero(v);
    unsigned displayHeight = (v->reg[9] & 0x80) ? 212u : 192u;
    /* The vertical (frame) interrupt is raised when the display area ends, so
     * frame time zero is the bottom of the active area. */
    base = displayStart + displayHeight;
    /* frame_ticks is one frame (NTSC 357954 or PAL 429545 master ticks), so
     * the product stays within 32 bits and this can be called at CPU
     * instruction cadence. */
    unsigned scaled = elapsed * frameLines;
    offset = scaled / frameTicks;
    previous = v->currentLine;
    v->currentLine = (uint16_t)((base + offset) % frameLines);
    /* Line (H-blank) interrupt: latch when the beam reaches the line selected
     * by R#19, but only while R#0 bit 4 (IE1) enables it - the reference only
     * raises INT_IE1 from onHint() in that case. The flag is reported and
     * acknowledged by reading S#1 bit 0; with IE1 disabled S#1 bit 0 is the
     * live H-blank pulse instead of a latched request. */
    if ((v->reg[0] & 0x10) && v->currentLine != previous &&
        v->currentLine == hint_line(v)) {
        v->hintPending = 1;
        v->irq = 1;
    }
    /* Sprite overflow/collision status is evaluated as the beam crosses
     * each active display line, not when a frame happens to be rendered.
     * The renderer then leaves S#0/S#3-6 alone, so a capture cannot mutate
     * machine state. */
    if (v->lineStateValid) {
        unsigned start = display_line_zero(v);
        unsigned height = (v->reg[9] & 0x80) ? 212u : 192u;
        unsigned line = previous;
        while (line != v->currentLine) {
            line = (line + 1) % frameLines;
            if (line < start || line >= start + height) continue;
            unsigned row = line - start;
            V9938_LineState fallback;
            const V9938_LineState *ls = line_state_for_row(v, row, &fallback);
            unsigned m = bitmap_mode_regs(ls->r0, ls->r1);
            evaluate_sprite_status_line(v, ls, m, row);
            v->spriteStatusEvaluated = 1;
        }
    }
    /* S#2 bit 6 (VR): vertical retrace. openMSX VDP::getStatusReg2 reports
     * VR outside the active display, including the line before it starts. */
    if ((v->currentLine + 1u < displayStart) ||
        (v->currentLine >= displayStart + displayHeight))
        v->status[2] |= 0x40;
    else
        v->status[2] &= (uint8_t)~0x40;
    /* openMSX VDP::getHR(): in graphics modes HR is high for 312 of the 1368
     * master clocks in each line. Frame time zero is VSCAN, aligned with the
     * display-start horizontal phase (HSYNC + left erase = 202 clocks). */
    unsigned remainder = scaled % frameTicks;
    unsigned horizontal = 202u + remainder * 1368u / frameTicks;
    horizontal %= 1368u;
    if ((horizontal + 1368u - 59u) % 1368u < 312u)
        v->status[2] |= 0x20;
    else
        v->status[2] &= (uint8_t)~0x20;

    if (v->timingActive) {
        uint32_t last = v->commandLastElapsed;
        uint32_t dt = elapsed >= last ? elapsed - last
                                      : elapsed + frameTicks - last;
        v->commandLastElapsed = elapsed;
        command_advance(v, dt);
    }
}

void v9938_set_timing_mode(V9938 *v, int enabled)
{
    if (!v) return;
    v->timingActive = enabled ? 1 : 0;
    v->commandLastElapsed = 0;
    v->commandBudget = 0;
}

void v9938_set_trace_cpu_time(V9938 *v, uint32_t cpuTime)
{
	if (v)
	{
		v->traceCpuTime = cpuTime;
		sync_d0_command_busy(v);
	}
}

void v9938_set_trace_cpu_pc(V9938 *v, uint16_t cpuPc)
{
	if (v) v->traceCpuPc = cpuPc;
}

static unsigned display_line_at(const V9938 *v, const V9938_LineState *ls,
                                unsigned y)
{
    (void)v;
    /* Native output starts at active display line zero, without cropping.
     * Bitmap scanout wraps display Y at 256 lines; R#23 is a scroll
     * offset, not part of the command engine's 10-bit VRAM Y. */
    return (y + ls->r23) & 0xFF;
}

static unsigned display_scroll_x_at(const V9938 *v, const V9938_LineState *ls,
                                    unsigned m)
{
    int scroll = ((int)(ls->r26 & 0x3F) << 3) - (int)(ls->r27 & 7);
    unsigned wide = (ls->r25 & ((ls->r2 >> 5) & 1)) != 0;
    unsigned width = mode_width(m);
    (void)v;
    if (!wide) scroll &= 0xFF;
    return (unsigned)scroll & (width - 1);
}

static uint8_t logical_op(uint8_t d, uint8_t s, uint8_t keep, unsigned op)
{
    switch (op & 15) {
    case 0: return (uint8_t)((d & keep) | s);
    case 1: return (uint8_t)(d & (s | keep));
    case 2: return (uint8_t)(d | s);
    case 3: return (uint8_t)(d ^ s);
    case 4: return (uint8_t)((d & keep) | (~s & ~keep));
    case 8: return s ? (uint8_t)((d & keep) | s) : d;
    case 9: return s ? (uint8_t)(d & (s | keep)) : d;
    case 10:return s ? (uint8_t)(d | s) : d;
    case 11:return s ? (uint8_t)(d ^ s) : d;
    case 12:return s ? (uint8_t)((d & keep) | (~s & ~keep)) : d;
    default:return d;
    }
}

/* SCREEN 5 high-speed commands work on packed VRAM bytes, not individual
 * pixels: one command X step addresses two horizontal pixels. */
static unsigned command_x(const V9938 *v, unsigned low, unsigned high)
{
	return v->reg[low] | ((unsigned)(v->reg[high] & 1) << 8);
}

static unsigned command_y(const V9938 *v, unsigned low, unsigned high)
{
	return v->reg[low] | ((unsigned)(v->reg[high] & 3) << 8);
}

static unsigned command_pixels_per_byte(unsigned mode)
{
	switch (mode) {
	case 0x10: return 4; /* SCREEN 6: four 2-bit dots per byte. */
	case 0x14: return 2; /* SCREEN 7: two dots per byte, alternating pages. */
	case 0x1C: return 1; /* SCREEN 8: one 8-bit dot per byte. */
	default:   return 2; /* SCREEN 5. */
	}
}

static unsigned command_byte_width(const V9938 *v, unsigned mode)
{
	unsigned ppb = command_pixels_per_byte(mode);
	unsigned lineWidth = mode_width(mode);
	unsigned widthPixels = v->reg[40] | ((unsigned)(v->reg[41] & 3) << 8);
	unsigned width = widthPixels / ppb;
	unsigned dx = command_x(v, 36, 37);
	unsigned sx = command_x(v, 32, 33);
	unsigned lineBytes = lineWidth / ppb;
	unsigned xbyte = dx / ppb;
	unsigned sxbyte = sx / ppb;
	/* NX is in pixels; blueMSX/openMSX divide it by the number of pixels
	 * per byte and treat a zero result as a full line of bytes. */
	if (!width) width = lineBytes;
	if ((v->reg[46] & 0xF0) == 0xD0)
	{
		unsigned edge;
		if (xbyte >= lineBytes || sxbyte >= lineBytes) return 1;
		edge = (v->reg[45] & 0x04)
			? (xbyte < sxbyte ? xbyte : sxbyte) + 1
			: lineBytes - (xbyte > sxbyte ? xbyte : sxbyte);
		return width < edge ? width : edge;
	}
	if (xbyte >= lineBytes) return 1;
	if (v->reg[45] & 0x04)
		return width < xbyte + 1 ? width : xbyte + 1;
	return width < lineBytes - xbyte ? width : lineBytes - xbyte;
}

static unsigned command_y_width(const V9938 *v, unsigned dx, unsigned mode)
{
	unsigned ppb = command_pixels_per_byte(mode);
	unsigned xbyte = dx / ppb;
	unsigned lineBytes = mode_width(mode) / ppb;
	if (xbyte >= lineBytes) return 1;
	return (v->reg[45] & 0x04) ? xbyte + 1 : lineBytes - xbyte;
}

static unsigned command_height(const V9938 *v, unsigned dy, unsigned sy,
			      unsigned op)
{
	unsigned height = v->reg[42] | ((unsigned)(v->reg[43] & 3) << 8);
	if (!height) height = 1024;
	if (v->reg[45] & 0x08)
	{
		unsigned limit = (op == 0xD0 || op == 0xE0)
			? (dy < sy ? dy : sy) + 1 : dy + 1;
		if (height > limit) height = limit;
	}
	return height;
}

static unsigned command_read_mask(const V9938 *v)
{
	/* MXS/MXD page selection only exists on the V9958 (extended VRAM).
	 * On a V9938 both command windows always cover the full 128 KiB. */
	(void)v;
	return 0x1FFFFu;
}

static unsigned command_write_mask(const V9938 *v)
{
	(void)v;
	return 0x1FFFFu;
}

static unsigned command_pixel_width(const V9938 *v, unsigned dx,
				   unsigned sx, unsigned op)
{
	unsigned limit = mode_width(bitmap_mode(v));
	if (dx >= limit || (op == 0x90 && sx >= limit)) return 1;
	unsigned width = v->reg[40] | ((unsigned)(v->reg[41] & 3) << 8);
	if (!width) width = limit;
	unsigned reverse = (v->reg[45] & 0x04) != 0;
	unsigned edge = reverse ? dx + 1 : limit - dx;
	if (op == 0x90)
	{
		unsigned sourceEdge = reverse ? sx + 1 : limit - sx;
		if (edge > sourceEdge) edge = sourceEdge;
	}
	if (edge > limit) edge = 1;
	return width < edge ? width : edge;
}

static unsigned command_pixel_height(const V9938 *v, unsigned dy,
				    unsigned sy, unsigned op)
{
	unsigned height = v->reg[42] | ((unsigned)(v->reg[43] & 3) << 8);
	if (!height) height = 1024;
	if (v->reg[45] & 0x08)
	{
		unsigned edge = (op == 0x90 ? (dy < sy ? dy : sy) : dy) + 1;
		if (height > edge) height = edge;
	}
	return height;
}

static void command_logical_pixel(V9938 *v, unsigned mode,
				  unsigned x, unsigned y,
				  uint8_t source, unsigned op)
{
	unsigned raw = pixel_addr(mode, x, y) & 0x1FFFFu;
	unsigned readMask = command_read_mask(v);
	if (raw & ~readMask) return;
	unsigned shift = pixel_shift(mode, x);
	unsigned colorMask = mode_mask(mode);
	uint8_t mask = (uint8_t)(colorMask << shift);
	unsigned destination = raw & command_write_mask(v);
	uint8_t dest = (uint8_t)((v->vram[raw & readMask] >> shift) & colorMask);
	uint8_t result = logical_op(dest, source & colorMask, 0, op);
	v->vram[destination] = (uint8_t)((v->vram[destination] & ~mask) |
					  ((result & colorMask) << shift));
}

static unsigned command_initial_ny(const V9938 *v)
{
	unsigned ny = v->reg[42] | ((unsigned)(v->reg[43] & 3) << 8);
	return ny ? ny : 1024;
}

static void command_update_sy(V9938 *v, unsigned sy)
{
	v->reg[34] = (uint8_t)sy;
	v->reg[35] = (uint8_t)((sy >> 8) & 3);
}

static void command_update_dy(V9938 *v, unsigned dy)
{
	v->reg[38] = (uint8_t)dy;
	v->reg[39] = (uint8_t)((dy >> 8) & 3);
}

static void command_update_ny(V9938 *v, unsigned ny)
{
	v->reg[42] = (uint8_t)ny;
	v->reg[43] = (uint8_t)((ny >> 8) & 3);
}

/* The CPU-visible command registers are updated as the command advances
 * (blueMSX vdpCmd->DY/SY/NY, openMSX VDPCmdEngine). NX and SX/DX keep their
 * programmed values. */
static void transfer_update_registers(V9938 *v)
{
	unsigned rows = v->transferRowN;
	unsigned ny = (v->transferNy - rows) & 0x3FF;
	unsigned y = v->transferY + rows * v->transferStepY;
	if (v->transferCommand == 0xA0)
		command_update_sy(v, y);
	else
		command_update_dy(v, y);
	command_update_ny(v, ny);
}

static void command_finish(V9938 *v)
{
#ifdef V9938_TRACE
	if (v->transferActive) v9938_trace_complete++;
#endif
	v->transferActive = 0;
	v->commandIncremental = 0;
	v->commandBusy = 0;
	v->commandCm = 0;
	v->commandBudget = 0;
	/* S#2 CE (command executing). TR is left set: the reference clears it
	 * only on an S#7 colour read, not when the command completes. */
	v->status[2] &= (uint8_t)~0x01;
}

/* blueMSX vdpCmdPeek: R#46 reads LO plus the command high nibble while it is
 * executing; completion/abort leaves CM=0 (openMSX reports CMD=0). */
static uint8_t command_reg46_read(const V9938 *v)
{
	return (uint8_t)((v->commandCm << 4) | v->commandLo);
}

static void sync_d0_command_busy(V9938 *v)
{
#ifdef V9938_DIAGNOSTIC_TIMED_D0_CE
	if (v && v->commandBusy &&
	    (int32_t)(v->traceCpuTime - v->commandBusyUntil) >= 0)
		command_finish(v);
#else
	(void)v;
#endif
}

/* Approximate VDP command throughput from the reference timing table. The
 * index is the R#8 sprite-disable bit (0x02) plus 1 while the display is
 * active, so sprite/display contention changes each command unit's cost. */
static unsigned command_timing_index(const V9938 *v)
{
	unsigned frameLines = v9938_frame_lines(v);
	unsigned mode = v->reg[8] & 0x02;
	unsigned displayHeight = (v->reg[9] & 0x80) ? 212u : 192u;
	unsigned displayStart = display_line_zero(v);
	unsigned line = (v->currentLine + frameLines - displayStart) %
			frameLines;
	if ((v->reg[1] & 0x40) && line < displayHeight)
		mode |= 1;
	return mode;
}

static unsigned hmmm_timing_per_byte(const V9938 *v)
{
	static const uint8_t timing[4] = { 92, 136, 92, 97 };
	return timing[command_timing_index(v)];
}

/* HMMC/HMMV use the reference hmmv_timing table, which is faster than HMMM. */
static unsigned hmmv_timing_per_byte(const V9938 *v)
{
	static const uint8_t timing[4] = { 49, 65, 49, 62 };
	return timing[command_timing_index(v)];
}

/* Master ticks per command unit. Byte commands move one packed byte; pixel
 * commands move one dot. A byte is 4/2/1 dots depending on the mode. */
static unsigned command_unit_ticks(V9938 *v, int byte_unit)
{
	unsigned ticks = hmmm_timing_per_byte(v) * 4u;
	if (!byte_unit) {
		unsigned ppb = command_pixels_per_byte(v->transferMode);
		ticks = (ticks + ppb - 1) / ppb;
	}
	return ticks ? ticks : 1;
}

#ifdef V9938_TRACE
static void trace_launch(const V9938 *v, unsigned op, unsigned dx,
			 unsigned dy, unsigned sx, unsigned sy,
			 unsigned nx, unsigned ny)
{
	if (v9938_trace_launches < 32)
	{
		struct V9938TraceLaunch *l =
			&v9938_trace_launch[v9938_trace_launches];
		l->cmd = (uint8_t)op;
		l->lo = (uint8_t)(v->reg[46] & 0x0F);
		l->arg = v->reg[45];
		l->dx = (uint16_t)dx; l->dy = (uint16_t)dy;
		l->sx = (uint16_t)sx; l->sy = (uint16_t)sy;
		l->nx = (uint16_t)nx; l->ny = (uint16_t)ny;
		l->r44 = v9938_trace_r44_total;
	}
	v9938_trace_launches++;
}
#endif

/* LMMC (logical move CPU -> VRAM) and HMMC (high-speed move CPU -> VRAM)
 * take their data from writes to R#44 (COL): the colour register doubles as
 * the CPU data port. Every write to R#44 transfers one pixel (LMMC) or one
 * packed byte (HMMC). This follows openMSX VDPCmdEngine::executeLmmc /
 * executeHmmc and the blueMSX V9938 command engine; port 0x9B itself is
 * always an indirect register write and never a raw data port. */
static void command_color_write(V9938 *v, uint8_t data)
{
	if (!v->transferActive)
		return;
	/* In machine-timed mode the CPU must wait for TR before handing over
	 * the next datum; a write while TR is clear is not consumed. */
	if (v->timingActive && !(v->status[2] & 0x80))
		return;
	uint8_t trReadyBefore = (uint8_t)((v->status[2] >> 7) & 1);
	int finished = 0;
	if (v->transferCommand == 0xB0)
	{
		unsigned mode = v->transferMode;
		unsigned x = (v->transferX +
			      (int)v->transferRowX * v->transferStepX) &
			     (mode_width(mode) - 1);
		unsigned y = (v->transferY +
			      (int)v->transferRowN * v->transferStepY) & 0x3FF;
		command_logical_pixel(v, mode, x, y, data,
				      v->transferOp);
	}
	else if (v->transferCommand == 0xF0)
	{
		unsigned mode = v->transferMode;
		unsigned x = (v->transferX +
			      (int)v->transferRowX * v->transferStepX) &
			     (mode_width(mode) - 1);
		unsigned y = (v->transferY +
			      (int)v->transferRowN * v->transferStepY) & 0x3FF;
		unsigned raw = pixel_addr(mode, x, y) & 0x1FFFFu;
		if (!(raw & ~command_read_mask(v)))
		{
			v->vram[raw & command_write_mask(v)] = data;
			record_transfer_data(v, v->transferCommand, raw, data,
					     trReadyBefore);
		}
	}
	else
	{
		return;
	}

	v->transferRemainingX--;
	v->transferRowX++;
	if (!v->transferRemainingX)
	{
		if (++v->transferRowN >= v->transferRemainingY)
		{
			transfer_update_registers(v);
			command_finish(v);
			finished = 1;
		}
		else
		{
			v->transferRemainingX = v->transferRowWidth;
			v->transferRowX = 0;
		}
	}
	if (finished)
		v->status[2] |= 0x80; /* final datum leaves TR set */
	else if (v->timingActive)
	{
		v->status[2] &= (uint8_t)~0x80;
		v->commandBudget = 0;
	}
	else
		v->status[2] |= 0x80; /* TR: ready for the next data byte. */
}

/* LMCM (logical move VRAM -> CPU) hands one pixel to the CPU per read of R#44
 * through the indirect port 0x9B. The fetch raises TR; the CPU read clears TR
 * and makes the next pixel available (reference blueMSX LmcmEngine / openMSX
 * executeLmcm). */
static void lmcm_fetch(V9938 *v)
{
	unsigned mode = v->transferMode;
	unsigned x = (v->transferX +
		      (int)v->transferRowX * v->transferStepX) &
		     (mode_width(mode) - 1);
	unsigned y = (v->transferY +
		      (int)v->transferRowN * v->transferStepY) & 0x3FF;
	unsigned raw = pixel_addr(mode, x, y) & 0x1FFFFu;
	uint8_t value = 0xFF;
	if (!(raw & ~command_read_mask(v)))
		value = (uint8_t)((v->vram[raw] >>
				   pixel_shift(mode, x)) & mode_mask(mode));
	v->reg[44] = value;
	v->status[2] |= 0x80; /* TR: a pixel is ready for the CPU. */
}

static void lmcm_consume(V9938 *v)
{
	v->status[2] &= (uint8_t)~0x80;
	v->transferRemainingX--;
	v->transferRowX++;
	if (!v->transferRemainingX)
	{
		if (++v->transferRowN >= v->transferRemainingY)
		{
			transfer_update_registers(v);
			command_finish(v);
			return;
		}
		v->transferRemainingX = v->transferRowWidth;
		v->transferRowX = 0;
	}
	if (v->timingActive)
		v->commandBudget = 0;
	else
		lmcm_fetch(v);
}

static void command_start_timed(V9938 *v, uint8_t command, uint8_t colorPending)
{
	unsigned op = command & 0xF0;
	unsigned mode = bitmap_mode(v);
	if ((op != 0x40 && op != 0x50 && op != 0x60 && op != 0x70 &&
	     op != 0x80 && op != 0x90 && op != 0xA0 && op != 0xB0 &&
	     op != 0xC0 && op != 0xD0 && op != 0xE0 && op != 0xF0) ||
	    (mode != 0x0C && mode != 0x10 && mode != 0x14 && mode != 0x1C))
		return;

	unsigned dx = command_x(v, 36, 37);
	unsigned dy = command_y(v, 38, 39);
	unsigned sx = command_x(v, 32, 33);
	unsigned sy = command_y(v, 34, 35);
	unsigned pixelWidth = mode_width(mode);
	unsigned ppb = command_pixels_per_byte(mode);

	v->commandOp = (uint8_t)op;
	v->commandArg = command & 0x0F;
	v->commandCm = (uint8_t)(op >> 4);
	v->transferMode = (uint8_t)mode;
	v->commandBusy = 1;
	v->commandIncremental = 0;
	v->commandIndex = 0;
	v->commandTotal = 0;
	v->commandBudget = 0;
	v->status[2] |= 0x01; /* CE */

	if (op == 0xB0 || op == 0xF0) /* CPU -> VDP transfers */
	{
		unsigned nx = op == 0xB0
			? command_pixel_width(v, dx, sx, op)
			: command_byte_width(v, mode);
		unsigned ny = op == 0xB0
			? command_pixel_height(v, dy, sy, op)
			: command_height(v, dy, sy, op);
		v->transferNy = (uint16_t)command_initial_ny(v);
		v->transferCommand = (uint8_t)op;
		v->transferOp = command & 0x0F;
		v->transferMode = (uint8_t)mode;
		v->transferX = (uint16_t)dx;
		v->transferY = (uint16_t)dy;
		v->transferRowWidth = (uint16_t)nx;
		v->transferRemainingX = (uint16_t)nx;
		v->transferRemainingY = (uint16_t)ny;
		v->transferRowX = 0;
		v->transferRowN = 0;
		v->transferStepX = op == 0xB0
			? ((v->reg[45] & 0x04) ? -1 : 1)
			: ((v->reg[45] & 0x04) ? -(int16_t)ppb : (int16_t)ppb);
		v->transferStepY = (v->reg[45] & 0x08) ? -1 : 1;
		v->transferActive = 1;
		v->transferColorPending = colorPending;
		v->status[2] &= (uint8_t)~0x80; /* wait for TR timing */
		return;
	}
	if (op == 0xA0) /* LMCM: VRAM -> CPU */
	{
		unsigned nx = command_pixel_width(v, sx, sx, op);
		unsigned ny = command_pixel_height(v, sy, sy, op);
		v->transferNy = (uint16_t)command_initial_ny(v);
		v->transferCommand = (uint8_t)op;
		v->transferOp = command & 0x0F;
		v->transferMode = (uint8_t)mode;
		v->transferX = (uint16_t)sx;
		v->transferY = (uint16_t)sy;
		v->transferRowWidth = (uint16_t)nx;
		v->transferRemainingX = (uint16_t)nx;
		v->transferRemainingY = (uint16_t)ny;
		v->transferRowX = 0;
		v->transferRowN = 0;
		v->transferStepX = (v->reg[45] & 0x04) ? -1 : 1;
		v->transferStepY = (v->reg[45] & 0x08) ? -1 : 1;
		v->transferActive = 1;
		v->status[2] &= (uint8_t)~0x80;
		return;
	}

	v->commandIncremental = 1;
	v->commandSourceColor = v->reg[44];
	switch (op)
	{
	case 0x40: /* POINT */
		v->commandSX = (uint16_t)sx;
		v->commandSY = (uint16_t)sy;
		v->commandTotal = 1;
		break;
	case 0x50: /* PSET */
		v->commandDX = (uint16_t)dx;
		v->commandDY = (uint16_t)dy;
		v->commandTotal = 1;
		break;
	case 0x60: /* SRCH */
		v->commandSX = (uint16_t)sx;
		v->commandSY = (uint16_t)sy;
		v->commandStepX = (v->reg[45] & 0x04) ? -1 : 1;
		v->commandSourceColor = v->reg[44] & (uint8_t)mode_mask(mode);
		v->commandArg = (v->reg[45] & 0x02) != 0;
		v->commandTotal = pixelWidth;
		break;
	case 0x70: /* LINE */
		v->commandLineNX = v->reg[40] | ((unsigned)(v->reg[41] & 3) << 8);
		v->commandLineNY = v->reg[42] | ((unsigned)(v->reg[43] & 3) << 8);
		v->commandLineTX = (v->reg[45] & 0x04) ? -1 : 1;
		v->commandLineTY = (v->reg[45] & 0x08) ? -1 : 1;
		v->commandLineXMajor = (v->reg[45] & 0x01) == 0;
		v->commandLineX = (int)dx;
		v->commandLineY = (int)dy;
		v->commandLineASX = (v->commandLineNX - 1) >> 1;
		v->commandLineAn = 0;
		break;
	case 0x80: /* LMMV */
	case 0x90: /* LMMM */
	{
		unsigned nx = command_pixel_width(v, dx, sx, op);
		unsigned ny = command_pixel_height(v, dy, sy, op);
		v->commandDX = (uint16_t)dx;
		v->commandDY = (uint16_t)dy;
		v->commandSX = (uint16_t)sx;
		v->commandSY = (uint16_t)sy;
		v->commandNX = (uint16_t)nx;
		v->commandNY = (uint16_t)ny;
		v->commandInitialNY = (uint16_t)command_initial_ny(v);
		v->commandStepX = (v->reg[45] & 0x04) ? -1 : 1;
		v->commandStepY = (v->reg[45] & 0x08) ? -1 : 1;
		v->commandTotal = nx * ny;
		break;
	}
	case 0xC0: /* HMMV */
	case 0xD0: /* HMMM */
	case 0xE0: /* YMMM */
	{
		unsigned nx = op == 0xE0
			? command_y_width(v, dx, mode)
			: command_byte_width(v, mode);
		unsigned ny = command_height(v, dy, sy, op);
		v->commandDX = (uint16_t)dx;
		v->commandDY = (uint16_t)dy;
		v->commandSX = (uint16_t)sx;
		v->commandSY = (uint16_t)sy;
		v->commandNX = (uint16_t)nx;
		v->commandNY = (uint16_t)ny;
		v->commandInitialNY = (uint16_t)command_initial_ny(v);
		v->commandStepX = (v->reg[45] & 0x04) ? -(int16_t)ppb : (int16_t)ppb;
		v->commandStepY = (v->reg[45] & 0x08) ? -1 : 1;
		v->commandTotal = nx * ny;
		break;
	}
	default:
		v->commandIncremental = 0;
		v->commandBusy = 0;
		v->commandCm = 0;
		v->status[2] &= (uint8_t)~0x01;
		break;
	}
}

static void command_step(V9938 *v)
{
	unsigned op = v->commandOp;
	unsigned mode = v->transferMode;
	if (op == 0x40) /* POINT */
	{
		v->status[7] = pixel_get(v, mode, v->commandSX, v->commandSY);
		v->reg[44] = v->status[7];
		command_finish(v);
		return;
	}
	if (op == 0x50) /* PSET */
	{
		command_logical_pixel(v, mode, v->commandDX, v->commandDY,
				      v->reg[44], v->commandArg);
		command_finish(v);
		return;
	}
	if (op == 0x60) /* SRCH */
	{
		unsigned x = v->commandSX;
		uint8_t pixel = pixel_get(v, mode, x, v->commandSY);
		int found = ((pixel == v->commandSourceColor) != v->commandArg);
		if (found)
			v->status[2] |= 0x10;
		else
			v->status[2] &= (uint8_t)~0x10;
		if (found || ++v->commandIndex > v->commandTotal ||
		    ((unsigned)(x + v->commandStepX) & mode_width(mode)))
		{
			unsigned borderX;
			if (!found)
				x += v->commandStepX;
			borderX = (unsigned)x & 0x1FF;
			v->status[8] = (uint8_t)borderX;
			v->status[9] = (uint8_t)(0xFE | ((borderX >> 8) & 1));
			command_finish(v);
			return;
		}
		v->commandSX = (uint16_t)(x + v->commandStepX);
		return;
	}
	if (op == 0x70) /* LINE */
	{
		int x = v->commandLineX;
		int y = v->commandLineY;
		int nx = v->commandLineNX;
		int ny = v->commandLineNY;
		int tx = v->commandLineTX;
		int ty = v->commandLineTY;
		int xMajor = v->commandLineXMajor;
		int asx = v->commandLineASX;
		int an = v->commandLineAn;
		int done = 0;

		command_logical_pixel(v, mode, (unsigned)x & (mode_width(mode) - 1),
				      (unsigned)y & 0x3FF,
				      v->commandSourceColor, v->commandArg);
		if (xMajor)
		{
			x += tx;
			if (an++ == nx || ((unsigned)x & mode_width(mode)))
				done = 1;
			else if (asx < ny)
			{
				asx += nx;
				y += ty;
				if (ty < 0 && y < 0)
					done = 1;
			}
			asx = (asx - ny) & 1023;
		}
		else
		{
			y += ty;
			if (ty < 0 && y < 0)
				done = 1;
			else
			{
				if (asx < ny)
				{
					asx += nx;
					x += tx;
				}
				asx = (asx - ny) & 1023;
				if (an++ == nx || ((unsigned)x & mode_width(mode)))
					done = 1;
			}
		}
		v->commandLineASX = asx;
		v->commandLineAn = an;
		v->commandLineX = x;
		v->commandLineY = y;
		if (done)
		{
			command_update_dy(v, (unsigned)y);
			command_finish(v);
		}
		return;
	}
	if (op == 0x80 || op == 0x90) /* LMMV / LMMM */
	{
		unsigned nx = v->commandNX ? v->commandNX : 1;
		unsigned idx = v->commandIndex++;
		unsigned col = idx % nx;
		unsigned row = idx / nx;
		unsigned tx = (v->commandDX + (int)col * v->commandStepX) &
			      (mode_width(mode) - 1);
		unsigned ty = (v->commandDY + (int)row * v->commandStepY) & 0x3FF;
		uint8_t source = op == 0x80
			? (v->reg[44] & (uint8_t)mode_mask(mode))
			: v->commandSourceColor;
		if (op == 0x90)
		{
			unsigned sx = (v->commandSX + (int)col * v->commandStepX) &
				      (mode_width(mode) - 1);
			unsigned sy = (v->commandSY + (int)row * v->commandStepY) & 0x3FF;
			source = pixel_get(v, mode, sx, sy);
		}
		command_logical_pixel(v, mode, tx, ty, source, v->commandArg);
		if (v->commandIndex >= v->commandTotal)
		{
			command_update_dy(v, v->commandDY +
					  v->commandNY * v->commandStepY);
			if (op == 0x90)
				command_update_sy(v, v->commandSY +
						  v->commandNY * v->commandStepY);
			command_update_ny(v, v->commandInitialNY - v->commandNY);
			command_finish(v);
		}
		return;
	}
	if (op == 0xC0 || op == 0xD0 || op == 0xE0) /* byte commands */
	{
		unsigned nx = v->commandNX ? v->commandNX : 1;
		unsigned idx = v->commandIndex++;
		unsigned col = idx % nx;
		unsigned row = idx / nx;
		unsigned tx = (v->commandDX + (int)col * v->commandStepX) &
			      (mode_width(mode) - 1);
		unsigned ty = (v->commandDY + (int)row * v->commandStepY) & 0x3FF;
		unsigned raw = pixel_addr(mode, tx, ty) & 0x1FFFFu;
		if (!(raw & ~command_read_mask(v)))
		{
			unsigned dst = raw & command_write_mask(v);
			if (op == 0xC0)
				v->vram[dst] = v->reg[44];
			else
			{
				unsigned sourceX = op == 0xD0
					? (v->commandSX + (int)col * v->commandStepX) & (mode_width(mode) - 1)
					: tx;
				unsigned sourceY = (v->commandSY + (int)row * v->commandStepY) & 0x3FF;
				unsigned src = pixel_addr(mode, sourceX, sourceY) & 0x1FFFFu;
				if (!(src & ~command_read_mask(v)))
					v->vram[dst] = v->vram[src & command_read_mask(v)];
			}
		}
		if (v->commandIndex >= v->commandTotal)
		{
			if (op == 0xC0)
			{
				command_update_dy(v, v->commandDY +
						  v->commandNY * v->commandStepY);
				command_update_ny(v, v->commandInitialNY - v->commandNY);
			}
			else
			{
				command_update_sy(v, v->commandSY +
						  v->commandNY * v->commandStepY);
				command_update_dy(v, v->commandDY +
						  v->commandNY * v->commandStepY);
				command_update_ny(v, v->commandInitialNY - v->commandNY);
			}
			command_finish(v);
		}
		return;
	}
}

static void command_advance(V9938 *v, uint32_t elapsed_ticks)
{
	if (!v->timingActive)
		return;
	if (!v->commandIncremental && !v->transferActive)
	{
		v->commandBudget = 0;
		return;
	}
	v->commandBudget += elapsed_ticks;
	if (v->transferActive)
	{
		/* CPU transfer commands wait for the beam, then raise TR. HMMC
		 * uses the faster hmmv timing from the reference engine; using the
		 * HMMM table here makes C-BIOS's streamed logo lose bytes. */
		if (v->status[2] & 0x80)
			return;
		unsigned byteUnit = v->transferCommand == 0xF0;
		unsigned ticks = byteUnit
			? hmmv_timing_per_byte(v)
			: command_unit_ticks(v, 0);
		if (v->commandBudget < ticks)
			return;
		v->commandBudget -= ticks;
		if (v->transferCommand == 0xA0)
			lmcm_fetch(v);
		else
		{
			v->status[2] |= 0x80;
			if (v->transferColorPending)
			{
				v->transferColorPending = 0;
				command_color_write(v, v->reg[44]);
			}
		}
		return;
	}
	while (v->commandIncremental)
	{
		int byteUnit = v->commandOp == 0xC0 || v->commandOp == 0xD0 ||
			       v->commandOp == 0xE0;
		unsigned ticks = command_unit_ticks(v, byteUnit);
		if (v->commandBudget < ticks)
			break;
		v->commandBudget -= ticks;
		command_step(v);
	}
}

static void command_start(V9938 *v, uint8_t command)
{
	unsigned op = command & 0xF0;
	/* A write to COL before CMD is latched as the first CPU->VDP transfer
	 * datum. Preserve that event across the R#46 command start. */
	uint8_t colorPending = v->transferColorPending;
	v->transferColorPending = 0;
	/* Any command write ends the previous one; CMD=0 is ABRT/STOP. */
	command_finish(v);
	if (v->timingActive)
	{
		command_start_timed(v, command, colorPending);
		return;
	}
	unsigned mode = bitmap_mode(v);
	if ((op != 0x40 && op != 0x50 && op != 0x60 && op != 0x70 && op != 0x80 && op != 0x90 && op != 0xA0 && op != 0xB0 &&
	     op != 0xC0 && op != 0xD0 && op != 0xE0 && op != 0xF0) ||
	    (mode != 0x0C && mode != 0x10 && mode != 0x14 && mode != 0x1C))
		return;

	unsigned dx = command_x(v, 36, 37);
	unsigned dy = command_y(v, 38, 39);
	unsigned sx = command_x(v, 32, 33);
	unsigned sy = command_y(v, 34, 35);
	unsigned pixelWidth = mode_width(mode);
	unsigned pixelMask = pixelWidth - 1;
	if (op == 0x40) /* POINT: result is returned in status register S#7. */
	{
		v->status[2] |= 0x01;
		v->status[7] = pixel_get(v, mode, sx, sy);
		/* The colour read is also visible through CL (R#44), matching
		 * blueMSX vdpCmdSetCommand and openMSX executePoint. */
		v->reg[44] = v->status[7];
		command_finish(v);
		return;
	}
	if (op == 0x50) /* PSET */
	{
		v->status[2] |= 0x01;
		command_logical_pixel(v, mode, dx, dy, v->reg[44], command & 0x0F);
		command_finish(v);
		return;
	}
	if (op == 0x60) /* SRCH */
	{
		/* Reference blueMSX SrchEngine / openMSX executeSrch: stop on
		 * (pixel == CL) XOR ARG.EQ, so with ARG.EQ set the command stops
		 * on the first pixel that differs from CL. The X result is exposed
		 * through S#8/S#9, not through R#32/R#33. S#2 bit 4 (BD) is set on
		 * a match and cleared when the line boundary ends the search;
		 * reading S#9 resets it. */
		v->status[2] |= 0x01;
		int direction = (v->reg[45] & 0x04) ? -1 : 1;
		int findDiffering = (v->reg[45] & 0x02) != 0;
		unsigned border = v->reg[44] & (uint8_t)mode_mask(mode);
		int x = (int)sx;
		int found = 0;
		for (unsigned n = 0; n <= pixelWidth; n++)
		{
			uint8_t pixel = pixel_get(v, mode,
						  (unsigned)x & pixelMask, sy);
			if ((pixel == border) != findDiffering)
			{
				found = 1;
				break;
			}
			x += direction;
			if ((unsigned)x & pixelWidth) break;
		}
		if (found) v->status[2] |= 0x10;
		else v->status[2] &= (uint8_t)~0x10;
		unsigned borderX = (unsigned)x & 0x1FF;
		v->status[8] = (uint8_t)borderX;
		v->status[9] = (uint8_t)(0xFE | ((borderX >> 8) & 1));
		command_finish(v);
		return;
	}
	if (op == 0x70) /* LINE */
	{
		/* Reference blueMSX LineEngine / openMSX executeLine. NX/NY hold
		 * length minus one, so the loop draws NX+1 dots. ARG bit 0 selects
		 * the major axis and bits 2/3 the X/Y direction; the minor-axis
		 * accumulator starts at (NX-1)/2. */
		int nx = (int)(v->reg[40] |
			       ((unsigned)(v->reg[41] & 3) << 8));
		int ny = (int)(v->reg[42] |
			       ((unsigned)(v->reg[43] & 3) << 8));
		int tx = (v->reg[45] & 0x04) ? -1 : 1;
		int ty = (v->reg[45] & 0x08) ? -1 : 1;
		int xMajor = (v->reg[45] & 0x01) == 0;
		int x = (int)dx;
		int y = (int)dy;
		int asx = (nx - 1) >> 1;
		int an = 0;
		uint8_t source = v->reg[44] & (uint8_t)mode_mask(mode);
		v->status[2] |= 0x01;
		for (;;)
		{
			command_logical_pixel(v, mode, (unsigned)x & pixelMask,
					      (unsigned)y & 0x3FF, source,
					      command & 0x0F);
			if (xMajor)
			{
				x += tx;
				if (an++ == nx || ((unsigned)x & pixelWidth))
					break;
				if (asx < ny)
				{
					asx += nx;
					y += ty;
					/* Moving above the top edge stops the
					 * command; the bottom edge wraps. */
					if (ty < 0 && y < 0) break;
				}
				asx = (asx - ny) & 1023;
			}
			else
			{
				y += ty;
				if (ty < 0 && y < 0) break;
				if (asx < ny)
				{
					asx += nx;
					x += tx;
				}
				asx = (asx - ny) & 1023;
				if (an++ == nx || ((unsigned)x & pixelWidth))
					break;
			}
		}
		command_update_dy(v, (unsigned)y);
		command_finish(v);
		return;
	}
	if (op == 0x80 || op == 0x90)
	{
		unsigned nx = command_pixel_width(v, dx, sx, op);
		unsigned ny = command_pixel_height(v, dy, sy, op);
		unsigned initialNy = command_initial_ny(v);
		int stepX = (v->reg[45] & 0x04) ? -1 : 1;
		int stepY = (v->reg[45] & 0x08) ? -1 : 1;
#ifdef V9938_TRACE
		trace_launch(v, op, dx, dy, sx, sy, nx, ny);
#endif
		for (unsigned y = 0; y < ny; y++)
		{
			for (unsigned x = 0; x < nx; x++)
			{
				unsigned tx = (dx + (int)x * stepX) & pixelMask;
				unsigned ty = (dy + (int)y * stepY) & 0x3FF;
				uint8_t source = v->reg[44] & (uint8_t)mode_mask(mode);
				if (op == 0x90)
			{
				unsigned fromX = (sx + (int)x * stepX) & pixelMask;
				unsigned fromY = (sy + (int)y * stepY) & 0x3FF;
					source = pixel_get(v, mode, fromX, fromY);
			}
			/* LO occupies R#46's low nibble; R#45 is ARG (DIX/DIY/MXS/MXD). */
				command_logical_pixel(v, mode, tx, ty, source,
					      command & 0x0F);
			}
		}
		command_update_dy(v, dy + ny * stepY);
		if (op == 0x90)
			command_update_sy(v, sy + ny * stepY);
		command_update_ny(v, initialNy - ny);
		return;
	}
	if (op == 0xB0)
	{
		unsigned nx = command_pixel_width(v, dx, sx, op);
		unsigned ny = command_pixel_height(v, dy, sy, op);
		v->transferNy = (uint16_t)command_initial_ny(v);
		v->transferCommand = (uint8_t)op;
		v->transferOp = (uint8_t)(command & 0x0F);
		v->transferMode = (uint8_t)mode;
		v->transferX = (uint16_t)dx;
		v->transferY = (uint16_t)dy;
		v->transferRowWidth = (uint16_t)nx;
		v->transferRemainingX = (uint16_t)nx;
		v->transferRemainingY = (uint16_t)ny;
		v->transferRowX = 0;
		v->transferRowN = 0;
		v->transferStepX = (v->reg[45] & 0x04) ? -1 : 1;
		v->transferStepY = (v->reg[45] & 0x08) ? -1 : 1;
		v->transferActive = 1;
		v->status[2] = (uint8_t)((v->status[2] & (uint8_t)~0x81) | 0x81);
#ifdef V9938_TRACE
		trace_launch(v, op, dx, dy, sx, sy, nx, ny);
#endif
		if (colorPending)
			command_color_write(v, v->reg[44]);
		return;
	}
	if (op == 0xE0)
	{
		/* YMMM copies vertically at a fixed X. Unlike HMMM, NX is ignored;
		 * the command spans from DX to the horizontal edge in DIX direction. */
		unsigned nx = command_y_width(v, dx, mode);
		unsigned ny = command_height(v, dy, sy, op);
		unsigned initialNy = command_initial_ny(v);
		unsigned ppb = command_pixels_per_byte(mode);
		int stepX = (v->reg[45] & 0x04) ? -(int)ppb : (int)ppb;
		int stepY = (v->reg[45] & 0x08) ? -1 : 1;
		for (unsigned y = 0; y < ny; y++)
		{
			unsigned fromY = (sy + (int)y * stepY) & 0x3FF;
			unsigned toY = (dy + (int)y * stepY) & 0x3FF;
			for (unsigned x = 0; x < nx; x++)
			{
				unsigned xPixel = (dx + (int)x * stepX) & pixelMask;
				unsigned src = pixel_addr(mode, xPixel, fromY) & 0x1FFFFu;
				unsigned dst = pixel_addr(mode, xPixel, toY) & 0x1FFFFu;
				if (!(src & ~command_read_mask(v)))
					v->vram[dst & command_write_mask(v)] =
						v->vram[src & command_read_mask(v)];
			}
		}
		command_update_sy(v, sy + ny * stepY);
		command_update_dy(v, dy + ny * stepY);
		command_update_ny(v, initialNy - ny);
		command_finish(v);
		return;
	}

	if (op == 0xA0) /* LMCM: VRAM -> CPU, one pixel per R#44 read */
	{
		unsigned nx = command_pixel_width(v, sx, sx, op);
		unsigned ny = command_pixel_height(v, sy, sy, op);
		v->transferNy = (uint16_t)command_initial_ny(v);
		v->transferCommand = (uint8_t)op;
		v->transferOp = (uint8_t)(command & 0x0F);
		v->transferMode = (uint8_t)mode;
		v->transferX = (uint16_t)sx;
		v->transferY = (uint16_t)sy;
		v->transferRowWidth = (uint16_t)nx;
		v->transferRemainingX = (uint16_t)nx;
		v->transferRemainingY = (uint16_t)ny;
		v->transferRowX = 0;
		v->transferRowN = 0;
		v->transferStepX = (v->reg[45] & 0x04) ? -1 : 1;
		v->transferStepY = (v->reg[45] & 0x08) ? -1 : 1;
		v->transferActive = 1;
		v->status[2] = (uint8_t)((v->status[2] & 0x7E) | 0x01);
#ifdef V9938_TRACE
		trace_launch(v, op, dx, dy, sx, sy, nx, ny);
#endif
		lmcm_fetch(v);
		return;
	}

	unsigned ppb = command_pixels_per_byte(mode);
	unsigned nx = command_byte_width(v, mode);
	unsigned ny = command_height(v, dy, sy, op);
	unsigned initialNy = command_initial_ny(v);
	v->transferNy = (uint16_t)initialNy;
	v->transferCommand = (uint8_t)op;
	v->transferOp = command & 0x0F;
	v->transferMode = (uint8_t)mode;
	v->transferX = (uint16_t)dx;
	v->transferY = (uint16_t)dy;
	v->transferRowWidth = (uint16_t)nx;
	v->transferRemainingX = (uint16_t)nx;
	v->transferRemainingY = (uint16_t)ny;
	v->transferRowX = 0;
	v->transferRowN = 0;
	v->transferStepX = (v->reg[45] & 0x04) ? -(int16_t)ppb : (int16_t)ppb;
	v->transferStepY = (v->reg[45] & 0x08) ? -1 : 1;
	v->transferActive = 1;
	v->status[2] = (uint8_t)((v->status[2] & (uint8_t)~0x81) | 0x01);
	if (op == 0xF0)
	{
		v->status[2] |= 0x80; /* TR: transfer-ready. */
#ifdef V9938_TRACE
		trace_launch(v, op, dx, dy, sx, sy, nx, ny);
#endif
		if (colorPending)
			command_color_write(v, v->reg[44]);
		return;
	}

	for (unsigned y = 0; y < ny; y++)
	{
		for (unsigned x = 0; x < nx; x++)
		{
			unsigned tx = (dx + (int)x * v->transferStepX) & pixelMask;
			unsigned ty = (dy + (int)y * v->transferStepY) & 0x3FF;
			unsigned raw = pixel_addr(mode, tx, ty) & 0x1FFFFu;
			if (raw & ~command_read_mask(v)) continue;
			unsigned dst = raw & command_write_mask(v);
			if (op == 0xD0)
			{
				unsigned fromX = (sx + (int)x * v->transferStepX) & pixelMask;
				unsigned fromY = (sy + (int)y * v->transferStepY) & 0x3FF;
				unsigned src = pixel_addr(mode, fromX, fromY) & command_read_mask(v);
				v->vram[dst] = v->vram[src];
			}
			else
			{
				v->vram[dst] = v->reg[44];
			}
		}
	}
	if (op == 0xC0)
	{
		command_update_dy(v, dy + ny * v->transferStepY);
		command_update_ny(v, initialNy - ny);
	}
	else if (op == 0xD0)
	{
		command_update_sy(v, sy + ny * v->transferStepY);
		command_update_dy(v, dy + ny * v->transferStepY);
		command_update_ny(v, initialNy - ny);
	}
#ifdef V9938_DIAGNOSTIC_TIMED_D0_CE
	if (op == 0xD0 && nx && ny)
	{
		uint32_t duration = nx * ny * hmmm_timing_per_byte(v);
		v->commandBusyUntil = v->traceCpuTime + duration;
		v->commandBusy = 1;
		v->status[2] |= 0x01;
		return;
	}
#endif
	command_finish(v);
}

static uint32_t color(const uint8_t palette[16][3], uint8_t index);
static uint32_t backdrop_color(const uint8_t palette[16][3], unsigned m,
                               uint8_t r7, unsigned x);
static uint32_t display_color(const uint8_t palette[16][3], uint8_t index,
                              uint8_t r7, uint8_t r8, unsigned m,
                              unsigned x);

/* TEXT1 has 40 six-dot columns between eight background dots on each side.
 * blueMSX RefreshLine0 masks the name-table address with R#2 (including its
 * low page bits); the forced 0xC00 bits let each character select its row.
 * R#23 scrolls the whole text plane. Unlike TEXT2, TEXT1 has no blink table
 * (blueMSX RefreshLine0 and openMSX renderText1 both use R#7 throughout). */
static void render_text1_line(V9938 *v, const V9938_LineState *ls,
                              unsigned y, uint32_t *out, int pitch)
{
	unsigned nameMask = (((unsigned)ls->r2 << 10) | 0x3FF) & 0x1FFFF;
	unsigned patternBase = ((unsigned)ls->r4 & 0x3F) << 11;
	uint32_t fg = color(ls->palette, ls->r7 >> 4);
	uint32_t bg = color(ls->palette, ls->r7 & 0x0F);
	uint32_t *line = out + y * pitch;
	unsigned textLine = (y + ls->r23) & 0xFF;
	if (!(ls->r1 & 0x40)) {
		for (unsigned x = 0; x < 256; x++) line[x] = bg;
		return;
	}
	fg = display_color(ls->palette, ls->r7 >> 4, ls->r7, ls->r8, 0, 0);

	for (unsigned x = 0; x < 8; x++) line[x] = line[248 + x] = bg;
	for (unsigned col = 0; col < 40; col++)
	{
		unsigned name = 0xC00 + (textLine >> 3) * 40 + col;
		unsigned address = nameMask & (~0xFFFu | name);
		unsigned ch = v->vram[address & 0x1FFFF];
		uint8_t pattern = v->vram[(patternBase + ch * 8 +
					   (textLine & 7)) & 0x1FFFF];
		for (unsigned px = 0; px < 6; px++)
			line[8 + col * 6 + px] =
				(pattern & (0x80u >> px)) ? fg : bg;
	}
}

/* TEXT2 (SCREEN 0 width 80) is a 512-dot mode: 80 columns of 6-dot glyphs
 * from the VRAM pattern generator (480 dots) with 8 dots of background colour
 * on each side. Reference blueMSX `RefreshLineTx80` (no sprites in the text
 * modes) and openMSX `CharacterConverter::renderText2` for the table masks.
 *
 *   name table   R#2 << 10, 4 KiB aligned, 80 bytes per character row
 *   pattern      R#4 << 11, 2 KiB aligned, 8 bytes per character
 *   blink table  R#3 << 6,  512-byte aligned, one bit per character, ten bytes
 *                per character row (80 characters / 8)
 *
 * R#23 scrolls the text plane in dot lines, so both the character row and the
 * pattern row follow it (blueMSX). openMSX only rotates the pattern row; the
 * two disagree once the fraction crosses a cell boundary and blueMSX is the
 * primary reference. */
static void render_text2_line(V9938 *v, const V9938_LineState *ls,
                              unsigned y, uint32_t *out, int pitch)
{
	unsigned nameBase = ((unsigned)ls->r2 << 10) & 0x1F000;
	unsigned patternBase = ((unsigned)ls->r4 & 0x3F) << 11;
	unsigned blinkBase = ((unsigned)ls->r3 << 6) & 0x1FE00;
	unsigned blinkFg = (unsigned)(ls->r12 >> 4);
	unsigned blinkBg = (unsigned)(ls->r12 & 0x0F);
	unsigned fg = (unsigned)(ls->r7 >> 4);
	unsigned bg = (unsigned)(ls->r7 & 0x0F);
	uint32_t bgPixel = color(ls->palette, (uint8_t)bg);
	uint32_t *line = out + y * pitch;
	unsigned textLine = (y + ls->r23) & 0xFF;
	unsigned row = textLine >> 3;
	unsigned rowInChar = textLine & 7;
	if (!(ls->r1 & 0x40)) {
		for (unsigned x = 0; x < 512; x++) line[x] = bgPixel;
		return;
	}

	/* Border dots carry the background colour (8 dots each side). */
	for (unsigned i = 0; i < 8; i++) line[i] = bgPixel;
	for (unsigned i = 488; i < 512; i++) line[i] = bgPixel;

	for (unsigned col = 0; col < 80; col++)
	{
		unsigned name = nameBase + ((row * 80 + col) & 0x0FFF);
		unsigned character = v->vram[name & 0x1FFFF];
		uint8_t pattern = v->vram[(patternBase + character * 8 +
					   rowInChar) & 0x1FFFF];
		unsigned blinkByte = v->vram[(blinkBase + row * 10 +
					      (col >> 3)) & 0x1FFFF];
		unsigned blink = (blinkByte >> (7 - (col & 7))) & 1;
		unsigned useBlink = v->blinkState && blink;
		uint32_t fgPixel = display_color(ls->palette, (uint8_t)
			(useBlink ? blinkFg : fg), ls->r7, ls->r8, 0, 0);
		uint32_t charBg = display_color(ls->palette, (uint8_t)
			(useBlink ? blinkBg : bg), ls->r7, ls->r8, 0, 0);
		uint32_t *pixel = line + 8 + col * 6;
		for (unsigned px = 0; px < 6; px++)
			pixel[px] = (pattern & (0x80u >> px))
				? fgPixel : charBg;
	}
}

static void render_graphic3_line(V9938 *v, const V9938_LineState *ls,
                                 unsigned y, uint32_t *out, int pitch)
{
	unsigned mask = sizeof v->vram - 1;
	unsigned nameBase = ((unsigned)ls->r2 << 10) &
			    ~((unsigned)(ls->r25 & 1) << 15);
	unsigned colorBase = ((unsigned)ls->r10 << 14) |
			     ((unsigned)ls->r3 << 6) | 0x3F;
	unsigned patternBase = ((unsigned)ls->r4 << 11) | 0x7FF;

	/* Graphic 3 (MSX SCREEN 4) uses the Graphic 2 character tables, but
	 * without the three-screen color/pattern split: each table is 8 KiB.
	 * R#23 scrolls the whole tile plane (blueMSX RefreshLine4). */
	unsigned sy = (y + ls->r23) & 0xFF;
	unsigned tileRow = sy >> 3;
	unsigned rowInTile = sy & 7;
	uint32_t *line = out + y * pitch;
	if (!(ls->r1 & 0x40)) {
		uint32_t bg = backdrop_color(ls->palette, 0x08, ls->r7, 0);
		for (unsigned x = 0; x < 256; x++) line[x] = bg;
		return;
	}
		for (unsigned col = 0; col < 32; col++)
		{
			unsigned nameAddress = (nameBase + ((tileRow * 32 + col) & 0x3FF)) & mask;
			unsigned character = v->vram[nameAddress];
			unsigned offset = ((tileRow >> 3) << 11) + character * 8 + rowInTile;
			unsigned patternAddress = ((patternBase & 0x1E000) |
						    (patternBase & offset)) & mask;
			unsigned colorAddress = ((colorBase & 0x1E000) |
					       (colorBase & offset)) & mask;
			uint8_t pattern = v->vram[patternAddress];
			uint8_t colors = v->vram[colorAddress];
			unsigned foreground = colors >> 4;
			unsigned background = colors & 0x0F;
			for (unsigned px = 0; px < 8; px++)
			{
				unsigned index = (pattern & (0x80u >> px))
					? foreground : background;
				line[col * 8 + px] = display_color(ls->palette, (uint8_t)index,
							ls->r7, ls->r8, 0x08, col * 8 + px);
			}
		}
}

static uint32_t color(const uint8_t palette[16][3], uint8_t index)
{
    return ((uint32_t)(palette[index][0] * 255 / 7) << 16) |
           ((uint32_t)(palette[index][1] * 255 / 7) << 8) |
           (uint32_t)(palette[index][2] * 255 / 7);
}

/* SCREEN 8 stores direct 3:3:2 RGB pixels; unlike SCREEN 5-7 it does not
 * index the 16-entry V9938 palette, and color zero is opaque black. */
static uint32_t color_screen8(uint8_t pixel)
{
    unsigned red = (pixel >> 2) & 7;
    unsigned green = (pixel >> 5) & 7;
    unsigned blue = pixel & 3;
    blue = blue == 3 ? 7 : blue * 2;
    return ((uint32_t)(red * 255 / 7) << 16) |
           ((uint32_t)(green * 255 / 7) << 8) |
           (uint32_t)(blue * 255 / 7);
}

/* The captured frame contains only the VDP's internal RGB output; external
 * superimposition is not modelled. In GRAPHIC5 (SCREEN 6) R#7 supplies a
 * separate two-bit background colour for even and odd dots. GRAPHIC7
 * (SCREEN 8) uses the full direct-colour R#7 backdrop instead of palette 0. */
static uint32_t backdrop_color(const uint8_t palette[16][3], unsigned m,
                               uint8_t r7, unsigned x)
{
    if (m == 0x1C) return color_screen8(r7);
    if (m == 0x10) return color(palette, (uint8_t)((x & 1) ? (r7 & 3) : (r7 >> 2)));
    return color(palette, r7 & 15);
}

static uint32_t display_color(const uint8_t palette[16][3], uint8_t index,
                              uint8_t r7, uint8_t r8, unsigned m,
                              unsigned x)
{
    if (!index && !(r8 & 0x20))
        return backdrop_color(palette, m, r7, x);
    return color(palette, index);
}

static void legacy_adapter_init(V9938 *v, const V9938_LineState *ls,
                               TMS9918 *legacy)
{
    memset(legacy, 0, sizeof *legacy);
    legacy->vram = v->vram;
    legacy->vram_size = sizeof v->vram;
    legacy->extended_vram = 1;
    legacy->reg[0] = ls->r0;
    legacy->reg[1] = ls->r1;
    legacy->reg[2] = ls->r2;
    legacy->reg[3] = ls->r3;
    legacy->reg[4] = ls->r4;
    legacy->reg[5] = ls->r5;
    legacy->reg[6] = ls->r6;
    legacy->reg[7] = ls->r7;
    legacy->reg[8] = ls->r8;
    legacy->reg[10] = ls->r10;
    legacy->reg[11] = ls->r11;
    legacy->reg[18] = ls->r18;
    legacy->reg[23] = ls->r23;
    legacy->reg[25] = ls->r25;
    legacy->status = (UInt8)(v->status[0] & 0x7F);
    legacy->irq = (v->status[0] & 0x80) ? 1 : 0;
    legacy->render_y0 = 0;
    legacy->render_y1 = (ls->r9 & 0x80) ? 212 : 192;
}

/* Legacy SCREEN 1-3 tile modes use the V9938's programmable palette and
 * per-raster registers. The TMS renderer supplies the tile/sprite logic; the
 * V9938 adapter supplies its line state and 128 KiB VRAM map. */
static void render_legacy_line(V9938 *v, const V9938_LineState *ls,
                               unsigned y, uint32_t *out, int pitch)
{
    TMS9918 legacy;
    uint32_t palette[16];
    for (unsigned i = 0; i < 16; i++)
        palette[i] = color(ls->palette, (uint8_t)i);
    legacy_adapter_init(v, ls, &legacy);
    tms9918_render_line(&legacy, out, pitch * 4, y, palette);
    if (!v->spriteStatusEvaluated)
        v->status[0] = (UInt8)((v->status[0] & 0x80) | (legacy.status & 0x7F));
}

/* CPU and sprite table addresses rotate the low address bit into bit 16 in
 * SCREEN 7/8. VRAM itself always stores physical bytes (reference MAP_VRAM). */
static unsigned mapped_vram_address(const V9938 *v, unsigned address)
{
    unsigned m = bitmap_mode(v);
    if (m == 0x14 || m == 0x1C)
        address = (address >> 1) | ((address & 1) << 16);
    return address & 0x1FFFF;
}

static uint8_t table_read(const V9938 *v, unsigned address)
{
    return v->vram[mapped_vram_address(v, address)];
}

typedef struct {
    uint32_t bits; /* bit 31 is the leftmost output dot, after magnification */
    int x;
    uint8_t attr;
} Sprite2Line;

static int sprite2_dot(const Sprite2Line *s, int x)
{
    unsigned shift = (unsigned)(x - s->x);
    return shift < 32 && ((s->bits << shift) & 0x80000000u);
}

static uint32_t sprite2_color(const uint8_t palette[16][3], unsigned m,
                              unsigned c)
{
    /* SCREEN 8 sprites have a fixed GRB palette, independent of R#16 loads. */
    static const uint8_t rgb[16][3] = {
        {0,0,0},{0,0,2},{3,0,0},{3,0,2},
        {0,3,0},{0,3,2},{3,3,0},{3,3,2},
        {7,4,2},{0,0,7},{7,0,0},{7,0,7},
        {0,7,0},{0,7,7},{7,7,0},{7,7,7}
    };
    if (m != 0x1C) return color(palette, (uint8_t)c);
    return ((uint32_t)(rgb[c][0] * 255 / 7) << 16) |
           ((uint32_t)(rgb[c][1] * 255 / 7) << 8) |
           (uint32_t)(rgb[c][2] * 255 / 7);
}

static void render_sprites2_line(V9938 *v, const V9938_LineState *ls,
                                 unsigned m, unsigned y, uint32_t *o,
                                 int pitch, unsigned width, int updateStatus)
{
    /* SCREEN 6 scans out 512 dots with 256-dot sprite coordinates: every
     * sprite dot covers two screen dots at the same palette colour
     * (reference SpriteConverter GRAPHIC6 branch). SCREEN 7 is 512 native and
     * SCREEN 5 keeps its one-dot approximation. */
    unsigned scale = (m == 0x10) ? 2 : 1;
    {
        Sprite2Line sprites[8];
        unsigned count = 0, n;
        if (!(ls->r1 & 0x40) || (ls->r8 & 2)) return;
        unsigned size = (ls->r1 & 2) ? 16 : 8;
        unsigned mag = (ls->r1 & 1) ? 2 : 1;
        unsigned table = ((unsigned)(ls->r11 & 3) << 15) |
                         ((unsigned)ls->r5 << 7) | 0x7F;
        unsigned base = table & 0x1FE00;
        unsigned pat = (unsigned)(ls->r6 & 0x3F) << 11;
        int solid = (ls->r8 & 0x20) != 0;
        for (n = 0; n < 32; n++) {
            unsigned a = base + n * 4;
            uint8_t sy = table_read(v, a);
            if (sy == 216) break;
            unsigned row = (y + ls->r23 - sy - 1) & 255;
            if (row >= size * mag) continue;
            if (count == 8) {
                if (updateStatus && !(v->status[0] & 0xC0))
                    v->status[0] = (uint8_t)((v->status[0] & 0x20) | 0x40 | n);
                break;
            }
            row /= mag;
            Sprite2Line *s = &sprites[count++];
            /* A masked 1 KiB window, NOT unconditionally SAT minus 512.
             * R#5 bits 0/1 also mask the per-sprite colour index bits 7/8. */
            s->attr = table_read(v, table & (~0x3FFu | (n * 16 + row)));
            s->x = table_read(v, a + 1) - ((s->attr & 0x80) ? 32 : 0);
            unsigned pattern = table_read(v, a + 2);
            if (size == 16) pattern &= 0xFC;
            unsigned addr = pat + pattern * 8 + row;
            unsigned bits = (unsigned)table_read(v, addr) << 8;
            if (size == 16) bits |= table_read(v, addr + 16);
            s->bits = 0;
            for (unsigned px = 0; px < size; px++) {
                if (!(bits & (0x8000u >> px))) continue;
                for (unsigned mx = 0; mx < mag; mx++)
                    s->bits |= 0x80000000u >> (px * mag + mx);
            }
        }
        if (updateStatus && !(v->status[0] & 0xC0))
            v->status[0] = (uint8_t)((v->status[0] & 0x20) | (n < 32 ? n : 31));

        /* Collision is independent of drawing priority. IC OR CC excludes
         * either participant; transparent zero cannot collide on a V9938. */
        if (updateStatus && count >= 2 && !(v->status[0] & 0x20)) {
            for (unsigned x = 0; x < width; x++) {
                unsigned dotX = x / scale;
                unsigned hits = 0;
                for (unsigned i = 0; i < count; i++) {
                    const Sprite2Line *s = &sprites[i];
                    if ((s->attr & 0x60) || (!(s->attr & 15) && !solid)) continue;
                    if (sprite2_dot(s, (int)dotX)) hits++;
                }
                if (hits < 2) continue;
                v->status[0] |= 0x20;
                v->status[3] = (uint8_t)(x + 12);
                v->status[4] = (uint8_t)((x + 12) >> 8);
                v->status[5] = (uint8_t)(y + 8);
                v->status[6] = (uint8_t)((y + 8) >> 8);
                break;
            }
        }

        if (!o) return;

        /* Reference SpriteConverter: skip leading CC sprites, draw back to
         * front, and merge consecutive following CC layers at matching dots.
         * A transparent base does not occlude lower-priority visible sprites. */
        unsigned first = 0;
        while (first < count && (sprites[first].attr & 0x40)) first++;
        for (int i = (int)count - 1; i >= (int)first; i--) {
            const Sprite2Line *s = &sprites[i];
            unsigned c = s->attr & 15;
            if (!c && !solid) continue;
            int left = s->x < 0 ? 0 : s->x;
            int right = s->x + (int)(size * mag);
            if (right > (int)(width / scale)) right = (int)(width / scale);
            for (int x = left; x < right; x++) {
                if (!sprite2_dot(s, x)) continue;
                unsigned combined = c;
                for (unsigned j = (unsigned)i + 1; j < count; j++) {
                    if (!(sprites[j].attr & 0x40)) break;
                    if (sprite2_dot(&sprites[j], x)) combined |= sprites[j].attr & 15;
                }
                uint32_t pixel = sprite2_color(ls->palette, m, combined);
                for (unsigned k = 0; k < scale; k++)
                    o[y * pitch + x * (int)scale + (int)k] = pixel;
            }
        }
    }
}

/* Evaluate sprite overflow/collision status for one active display line.
 * This is the beam-time path: it must not depend on the renderer or on
 * capture frequency, and it never writes pixels. */
static void evaluate_sprite_status_line(V9938 *v, const V9938_LineState *ls,
                                        unsigned m, unsigned y)
{
    if (m) {
        render_sprites2_line(v, ls, m, y, NULL, 0, mode_width(m), 1);
        return;
    }
    /* Legacy modes use the TMS9918 sprite engine for mode 1 status. */
    TMS9918 legacy;
    legacy_adapter_init(v, ls, &legacy);
    tms9918_sprite_status_line(&legacy, y);
    v->status[0] = (v->status[0] & 0x80) | (legacy.status & 0x7F);
}

static inline uint32_t bitmap_dot_color(const uint32_t pal[16],
                                        const V9938_LineState *ls,
                                        unsigned m, unsigned x, uint8_t c)
{
    if (m == 0x1C)
        return color_screen8(c);
    if (!c && !(ls->r8 & 0x20)) {
        if (m == 0x10)
            return pal[(x & 1) ? (ls->r7 & 3) : (ls->r7 >> 2)];
        return pal[ls->r7 & 15];
    }
    return pal[c];
}

static void render_bitmap_line(V9938 *v, const V9938_LineState *ls,
                               unsigned m, unsigned y, uint32_t *out,
                               int pitch, unsigned width)
{
    /* Palette RGB expansion is invariant for the whole line; doing it per
     * dot cost two multiplies per channel in 512-dot modes. */
    uint32_t pal[16];
    if (m != 0x1C)
        for (unsigned i = 0; i < 16; i++)
            pal[i] = color(ls->palette, (uint8_t)i);

    if (!(ls->r1 & 0x40)) {
        for (unsigned x = 0; x < width; x++) {
            if (m == 0x1C)
                out[y * pitch + x] = color_screen8(ls->r7);
            else if (m == 0x10)
                out[y * pitch + x] = pal[(x & 1) ? (ls->r7 & 3)
                                                : (ls->r7 >> 2)];
            else
                out[y * pitch + x] = pal[ls->r7 & 15];
        }
        return;
    }

    unsigned line = display_line_at(v, ls, y);
    unsigned base = ((unsigned)ls->r2 << 10) & 0x1FFFF;
    base &= ~0x7FFFu;
    if (ls->r25 & 1) base &= ~0x8000u;
    if ((ls->r9 & 0x04) && !(v->status[2] & 0x02)) base &= ~0x8000u;
    unsigned mask = mode_mask(m);
    unsigned scroll = display_scroll_x_at(v, ls, m);
    unsigned width_mask = width - 1;
    uint32_t *dst = out + y * pitch;

    /* Byte-at-a-time fast paths for the packed 2 bpp modes. They avoid the
     * per-dot address/shift helpers in the common case; an odd R#26/R#27
     * scroll falls back to the fully general path below. */
    if (m == 0x10 && !(scroll & 3)) {
        for (unsigned x = 0; x < width; x += 4) {
            unsigned sx = x + scroll;
            unsigned address = (base | (line << 7) | (sx >> 2)) & 0x1FFFF;
            uint8_t b = v->vram[address];
            dst[x] = bitmap_dot_color(pal, ls, m, x, (b >> 6) & 3);
            dst[x + 1] = bitmap_dot_color(pal, ls, m, x + 1, (b >> 4) & 3);
            dst[x + 2] = bitmap_dot_color(pal, ls, m, x + 2, (b >> 2) & 3);
            dst[x + 3] = bitmap_dot_color(pal, ls, m, x + 3, b & 3);
        }
        return;
    }
    if (m == 0x14 && !(scroll & 1)) {
        /* SCREEN 7 is 4bpp: two pixels per byte, with x&2 selecting the
         * upper 64 KiB half of the byte pair. */
        for (unsigned x = 0; x < width; x += 2) {
            unsigned sx = x + scroll;
            unsigned address = (base | (line << 7) | ((sx & 511) >> 2) |
                                ((sx & 2) << 15)) & 0x1FFFF;
            uint8_t b = v->vram[address];
            dst[x] = bitmap_dot_color(pal, ls, m, x, (b >> 4) & 15);
            dst[x + 1] = bitmap_dot_color(pal, ls, m, x + 1, b & 15);
        }
        return;
    }
    if (m == 0x0C && !(scroll & 1)) {
        for (unsigned x = 0; x < width; x += 2) {
            unsigned sx = x + scroll;
            unsigned address = (base | (line << 7) | ((sx & 255) >> 1)) & 0x1FFFF;
            uint8_t b = v->vram[address];
            dst[x] = bitmap_dot_color(pal, ls, m, x, (b >> 4) & 15);
            dst[x + 1] = bitmap_dot_color(pal, ls, m, x + 1, b & 15);
        }
        return;
    }

    for (unsigned x = 0; x < width; x++) {
        /* Native dot grid: SCREEN 6/7 scan out all 512 dots, the
         * 256-dot modes keep one dot per output pixel. */
        unsigned sx = (x + scroll) & width_mask;
        unsigned address = (base | pixel_addr(m, sx, line)) & 0x1FFFF;
        uint8_t c = (uint8_t)((v->vram[address] >> pixel_shift(m, sx)) & mask);
        dst[x] = bitmap_dot_color(pal, ls, m, x, c);
    }
}

V9938* v9938_create(void)
{
    V9938 *v = (V9938 *)calloc(1, sizeof *v);
    static const uint8_t colors[16][3] = {
        {0,0,0},{0,0,0},{1,6,1},{3,7,3},{1,1,7},{2,3,7},{5,1,1},{2,6,7},
        {7,1,1},{7,3,3},{6,6,1},{6,6,4},{1,4,1},{6,2,5},{5,5,5},{7,7,7}
    };
    if (!v) return NULL;
    memcpy(v->palette, colors, sizeof colors);
    /* V9938 power-on values: the data book presets only the colour-burst
     * registers R#20-22 (R#20=0, R#21=0x3B, R#22=0x05). The other control
     * registers reset to zero; blueMSX's R#1/R#2-5/R#8/R#9 values are its
     * MSX boot-state defaults, not the V9938 reset state. */
    v->reg[21] = 0x3B;
    v->reg[22] = 0x05;
    v->status[0] = 0x9F;
    v->status[2] = 0x6C;
    return v;
}

void v9938_destroy(V9938 *v) { free(v); }

uint8_t v9938_read(V9938 *v, unsigned addr)
{
    if (!v) return 0xFF;
    if (addr < 64) return addr == 46 ? command_reg46_read(v) : v->reg[addr];
    if (addr >= 0x98 && addr <= 0x9F) return v9938_read_port(v, addr);
    return 0xFF;
}

/* V9938 register write masks (blueMSX registerValueMaskMSX2). R#24-31 are
 * reserved on the V9938 (the V9958 horizontal-scroll registers), so writes to
 * them are ignored. Command registers keep their documented widths. */
static uint8_t v9938_register_mask(unsigned addr)
{
	static const uint8_t masks[32] = {
		0x7E, 0x7B, 0x7F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF,
		0xFB, 0xBF, 0x07, 0x03, 0xFF, 0xFF, 0x07, 0x0F,
		0x0F, 0xBF, 0xFF, 0xFF, 0x3F, 0x3F, 0x3F, 0xFF,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
	};
	if (addr < 32) return masks[addr];
	switch (addr) {
	case 33: case 37: return 0x01;
	case 35: case 39: case 41: case 43: return 0x03;
	case 45: return 0x7F; /* ARG bit 7 is zero per the data book. */
	default: return 0xFF;
	}
}

void v9938_write(V9938 *v, unsigned addr, uint8_t data)
{
    if (!v) return;
    if (addr < 64)
    {
#ifdef V9938_TRACE
		if (addr == 46) v9938_trace_cmd[data]++;
#endif
		data &= v9938_register_mask(addr);
		v->reg[addr] = data;
		if (addr == 16) v->palettePending = 0;
		/* Interrupt enables gate the INT line, not the F/line latches.
		 * Recompute it whenever IE0 or IE1 changes (openMSX
		 * VDP::setVerticalInterrupt/updateIRQ). */
		if (addr == 0 || addr == 1)
			v->irq = ((v->status[0] & 0x80) && (v->reg[1] & 0x20)) ||
			         (v->hintPending && (v->reg[0] & 0x10));
		/* Display registers take effect from the raster line being scanned
		 * onwards; the split position is the CPU time of the write. */
		if (addr <= 12 || addr == 18 || addr == 19 ||
		    (addr >= 23 && addr <= 27))
			line_state_record(v);
		if (addr == 13)
		{
			/* Writing R#13 restarts the blink phase even when the value
			 * does not change: switch to the ON state unless the ON
			 * period is zero, then reload the alternating period. */
			if (v->blinkState == ((data & 0xF0) == 0))
				v->blinkState ^= 1;
			if ((data & 0xF0) && (data & 0x0F))
				v->blinkCount = (uint16_t)((data >> 4) * 10);
			else
				v->blinkCount = 0; /* stable colour */
		}
		if (addr == 44)
		{
			/* Writing CL clears TR (blueMSX vdpCmdWrite case 0x0C).
			 * In machine-timed mode the command engine consumes the
			 * latched CL later; the CPU must be able to stream writes
			 * (C-BIOS does OTIR bursts without polling TR). Dropping
			 * writes while TR is clear corrupts the MSX2 logo. */
			if (!v->transferActive)
			{
				v->status[2] &= (uint8_t)~0x80;
				v->transferColorPending = 1;
			}
			else if (v->timingActive && v->transferCommand != 0xA0)
			{
				v->status[2] &= (uint8_t)~0x80;
				v->transferColorPending = 1;
			}
			else
				command_color_write(v, data);
		}
		if (addr == 46)
		{
			record_command(v, data);
			command_start(v, data);
			v->commandLo = data & 0x0F;
			v->commandCm = (v->transferActive || v->commandBusy)
				? (data >> 4) : 0;
		}
	}
    else if (addr >= 0x98 && addr <= 0x9F) v9938_write_port(v, addr, data);
}

static unsigned vram_address(const V9938 *v)
{
    return (((unsigned)(v->reg[14] & 7) << 14) | (v->address & 0x3FFF)) & 0x1FFFF;
}

static void vram_increment(V9938 *v)
{
    v->address = (uint16_t)((v->address + 1) & 0x3FFF);
    if (!v->address && bitmap_mode(v))
        v->reg[14] = (uint8_t)((v->reg[14] & 0xF8) | ((v->reg[14] + 1) & 7));
}

uint8_t v9938_read_port(V9938 *v, unsigned port)
{
    if (!v) return 0xFF;
    v->controlPending = 0; /* any I/O read aborts a half-written control word */
    switch (port & 3) {
    case 0: {
        uint8_t value = v->readBuffer;
        unsigned address = mapped_vram_address(v, vram_address(v));
        v->readBuffer = v->vram[address];
        record_vram_access(v, address, v->readBuffer, 0);
        vram_increment(v);
        return value;
    }
    case 1: {
        unsigned status = v->reg[15] & 0x0F;
        uint8_t value;
        if (status == 1) {
            /* S#1 bit 0 = FH. With the line interrupt enabled it reports and
             * acknowledges the latched R#19 interrupt; with IE1 disabled it is
             * the H-blank flag of the line selected by R#19 (reference
             * VDP.c readStatus/peekStatus). */
            value = v->status[1];
            if (v->reg[0] & 0x10) {
                if (v->hintPending) {
                    value |= 0x01;
                    v->hintPending = 0;
                    if (!(v->status[0] & 0x80)) v->irq = 0;
                }
            } else if (v->currentLine == hint_line(v)) {
                value |= 0x01;
            }
        } else {
            value = status < 10 ? v->status[status] : 0xFF;
        }
        /* S#3-6 report the latched sprite collision coordinates with the
         * documented high-bit masks (openMSX VDP::peekStatusReg). */
        if (status == 4) value |= 0xFE;
        if (status == 6) value |= 0xFC;
        record_status_read(v, status, value);
        if (status == 5) {
            /* Reading S#5 resets the collision coordinate latch. */
            v->status[3] = v->status[4] = 0;
            v->status[5] = v->status[6] = 0;
        }
        if (status == 7) v->status[2] &= (uint8_t)~0x80;
        /* Reading S#9 (the high byte of the SRCH/LINE border X result) resets
         * the BD flag in S#2 (reference openMSX resetBD / VDP readStatusReg). */
        if (status == 9) v->status[2] &= (uint8_t)~0x10;
        if (status == 0) {
            v->status[0] &= 0x1F; /* acknowledge F, sprite overflow and collision */
            v->irq = (v->hintPending && (v->reg[0] & 0x10)) ? 1 : 0;
        }
        return value;
    }
    case 2:
        return 0xFF;
    default: {
        unsigned reg = v->reg[17] & 0x3F;
        uint8_t value = reg == 46 ? command_reg46_read(v) : v->reg[reg];
        /* LMCM hands one pixel to the CPU per read of R#44 through the
         * indirect port; the read clears TR and prepares the next pixel. */
        if (reg == 44 && v->transferActive &&
            v->transferCommand == 0xA0 && (v->status[2] & 0x80))
            lmcm_consume(v);
        if (!(v->reg[17] & 0x80)) v->reg[17] = (uint8_t)((v->reg[17] & 0xC0) | ((reg + 1) & 0x3F));
        return value;
    }
    }
}

void v9938_write_port(V9938 *v, unsigned port, uint8_t data)
{
    if (!v) return;
    switch (port & 3) {
    case 0: {
        v->controlPending = 0;
        unsigned address = mapped_vram_address(v, vram_address(v));
        record_vram_access(v, address, data, 1);
        v->vram[address] = data;
        vram_increment(v);
        break;
    }
    case 1:
        if (!v->controlPending) {
            v->controlLatch = data;
            v->controlPending = 1;
            break;
        }
        v->controlPending = 0;
        if (data & 0x80) {
            v9938_write(v, data & 0x3F, v->controlLatch);
        } else {
            /* Setting the 14-bit address pointer must not modify R#14:
             * its low three bits carry A16-A14 and are only changed by a
             * register write or when the pointer wraps past 0x3FFF.  The
             * reference blueMSX writeLatch() and openMSX executeCpuVramAccess()
             * both preserve controlRegs[14] here; clearing it silently forced
             * every addressed access back into the first 16 KiB. */
            v->address = (uint16_t)(((data & 0x3F) << 8) | v->controlLatch);
            if (!(data & 0x40)) {
                unsigned address = mapped_vram_address(v, vram_address(v));
                v->readBuffer = v->vram[address];
                record_vram_access(v, address, v->readBuffer, 0);
                vram_increment(v);
            }
        }
        break;
    case 2:
        if (!v->palettePending) {
            v->paletteFirst = data;
            v->palettePending = 1;
        } else {
            unsigned index = v->reg[16] & 0x0F;
            v->palette[index][0] = (uint8_t)((v->paletteFirst >> 4) & 7);
            /* V9938 palette bytes are RRR in the first byte's upper
             * bits, B in its lower bits, then G in the second byte. */
            v->palette[index][1] = (uint8_t)(data & 7);
            v->palette[index][2] = (uint8_t)(v->paletteFirst & 7);
            v->palettePending = 0;
            v->reg[16] = (uint8_t)((index + 1) & 0x0F);
            line_state_record(v);
        }
        break;
    case 3: {
#ifdef V9938_TRACE
		v9938_trace_port9b++;
		v9938_trace_indirect[v->reg[17] & 0x3F]++;
		if ((v->reg[17] & 0x3F) == 44) {
			v9938_trace_r44_total++;
			if (v->transferActive) v9938_trace_r44_stream++;
		}
#endif
		/* Port 0x9B is always an indirect register write. LMMC/HMMC data
		 * arrives as writes to R#44, so no raw data-port special case. */
        unsigned reg = v->reg[17] & 0x3F;
        v9938_write(v, reg, data);
        if (!(v->reg[17] & 0x80)) v->reg[17] = (uint8_t)((v->reg[17] & 0xC0) | ((reg + 1) & 0x3F));
        break;
    }
    }
}

void v9938_gen_sync_irq(V9938 *v)
{
    if (!v) return;
    /* The F flag latches at VBlank regardless of IE0; IE0 only gates the
     * INT line (V9938 S#0 / openMSX VDP::frameStart). */
    v->status[0] |= 0x80;
    if (v->reg[1] & 0x20) v->irq = 1;
}

int v9938_irq_pending(const V9938 *v)
{
    return v && v->irq;
}

/* R#9 bit 3 is the interlace enable (fixed at frame start in the
 * reference). R#9 bit 2 is the even/odd page-alternation enable. */
int v9938_interlaced(const V9938 *v)
{
    return v && (v->reg[9] & 0x08);
}

/* S#2 bit 1 (EO): true while the odd field is being scanned. It toggles at
 * every v9938_frame_start() and is also the field indicator for host
 * presentation/deinterlacing. */
int v9938_field_odd(const V9938 *v)
{
    return v && (v->status[2] & 0x02);
}

static unsigned line_state_width(const V9938_LineState *ls)
{
    unsigned m = bitmap_mode_regs(ls->r0, ls->r1);
    if (m == 0x10 || m == 0x14) return 512;
    if (!m && (ls->r1 & 0x10) && (ls->r0 & 0x04)) return 512;
    return 256;
}

unsigned v9938_display_width(const V9938 *vdp)
{
    if (!vdp) return 256;
    if (!vdp->lineStateValid) {
        if (is_text2(vdp)) return 512;
        unsigned m = bitmap_mode(vdp);
        return (m == 0x10 || m == 0x14) ? 512u : 256u;
    }

    /* A frame can change mode mid-scan. Preserve every dot from every line
     * by using the widest mode that appears in the captured line state. */
    unsigned width = 256;
    unsigned frameLines = v9938_frame_lines(vdp);
    for (unsigned i = 0; i < frameLines; i++) {
        unsigned w = line_state_width(&vdp->lineState[i]);
        if (w > width) width = w;
    }
    return width;
}

unsigned v9938_render(V9938 *vdp, uint32_t *out, int pitch)
{
    if (!vdp || !out) return 0;
    unsigned width = v9938_display_width(vdp);
    if (pitch < (int)width * 4) return 0;
    int pitch_px = pitch / 4;
    unsigned height = (vdp->reg[9] & 0x80) ? 212u : 192u;

    /* Each raster line is rendered with the mode and registers in force at
     * that point of the frame. This is what makes legacy tile modes, palette
     * writes and mode changes split correctly instead of using the
     * end-of-frame state for the whole image. */
    for (unsigned y = 0; y < height; y++) {
        V9938_LineState fallback;
        const V9938_LineState *ls = line_state_for_row(vdp, y, &fallback);
        unsigned m = bitmap_mode_regs(ls->r0, ls->r1);
        unsigned lineWidth = m ? mode_width(m) : 256;
        if (!m && (ls->r1 & 0x10) && (ls->r0 & 0x04)) lineWidth = 512;

        if (m) {
            if (m == 0x08)
                render_graphic3_line(vdp, ls, y, out, pitch_px);
            else
                render_bitmap_line(vdp, ls, m, y, out, pitch_px, lineWidth);
            render_sprites2_line(vdp, ls, m, y, out, pitch_px, lineWidth,
                                 !vdp->spriteStatusEvaluated);
        } else if ((ls->r1 & 0x10) && (ls->r0 & 0x04)) {
            render_text2_line(vdp, ls, y, out, pitch_px);
        } else if ((ls->r1 & 0x18) == 0x10 && !(ls->r0 & 0x0E)) {
            render_text1_line(vdp, ls, y, out, pitch_px);
        } else if (y < height) {
            render_legacy_line(vdp, ls, y, out, pitch_px);
        } else {
            /* Legacy tile modes scan 212 active rows when R#9 bit 7 is set,
             * otherwise 192 rows. */
            for (unsigned x = 0; x < lineWidth; x++)
                out[y * pitch_px + x] =
                    color(ls->palette, ls->r7 & 0x0F);
        }

        /* The frame is as wide as its widest line. A 256-dot line inside a
         * 512-dot frame still occupies only its native left-hand dots; the
         * remainder is backdrop, not a horizontally stretched image. */
        if (lineWidth < width) {
            uint32_t bg = m
                ? backdrop_color(ls->palette, m, ls->r7, lineWidth)
                : color(ls->palette, ls->r7 & 0x0F);
            for (unsigned x = lineWidth; x < width; x++)
                out[y * pitch_px + x] = bg;
        }

        /* R#18 horizontal set-adjust moves the whole active raster,
         * including the sprite plane and borders. The output keeps the
         * active-area dimensions, so backdrop/border pixels appear at the
         * edge the picture moves away from. */
        int shift = horizontal_adjust(ls);
        if (shift) {
            uint32_t *line = out + y * pitch_px;
            unsigned amount = shift < 0 ? (unsigned)-shift
                                        : (unsigned)shift;
            if (amount > width) amount = width;
            if (shift > 0) {
                memmove(line + amount, line,
                        (width - amount) * sizeof *line);
                for (unsigned x = 0; x < amount; x++)
                    line[x] = m
                        ? backdrop_color(ls->palette, m, ls->r7, x)
                        : color(ls->palette, ls->r7 & 0x0F);
            } else {
                memmove(line, line + amount,
                        (width - amount) * sizeof *line);
                for (unsigned x = width - amount; x < width; x++)
                    line[x] = m
                        ? backdrop_color(ls->palette, m, ls->r7, x)
                        : color(ls->palette, ls->r7 & 0x0F);
            }
        }
    }
    /* The raster history belongs to the frame just rendered. Subsequent
     * direct register writes are a fresh snapshot until the host announces
     * the next frame boundary. */
    vdp->lineStateValid = 0;
    return height;
}

uint8_t *v9938_get_vram(V9938 *v)
{
    return v->vram;
}

uint8_t v9938_peek_register(const V9938 *v, unsigned reg)
{
    return v && reg < 64 ? v->reg[reg] : 0;
}

uint8_t v9938_peek_status(const V9938 *v, unsigned reg)
{
    return v && reg < 10 ? v->status[reg] : 0;
}
