/* Regression test: a frame that rewrites the display address while it is
 * being scanned (raster split) must render each line with the register state
 * that was in effect while that line was scanned.
 *
 * Space Manbow does exactly this in SCREEN 5: it keeps a fixed HUD at the top
 * and switches R#23 (vertical scroll) at display line 32 for the playfield.
 * Rendering the whole frame from the end-of-frame registers put the playfield
 * address on the HUD rows, which is the corruption this test guards against.
 *
 * Reference semantics (openMSX VDP::scheduleDisplayStart / PixelRenderer):
 *   display area starts at raster line
 *       3 + 13 + topBorder + (212-line ? 0 : 10) + verticalAdjust
 *   the frame interrupt is raised when the display area ends
 *   the displayed line is (frameRow + R#23) & 255
 * Native output starts at active line zero and retains all 192/212 lines.
 * Framebuffer row y is scanned at raster line lineZero + y.
 */
#include "v9938.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define assert(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "Assertion failed: %s at %s:%d\n", \
                #cond, __FILE__, __LINE__); \
        exit(1); \
    } \
} while (0)

#define FRAME_TICKS 357954u          /* R800_MASTER_FREQUENCY / 60 */
#define ROWS V9938_MAX_DISPLAY_LINES
#define COLS 256
#define PITCH (COLS * 4)
#define LINE_ZERO 32u                /* NTSC, 212-line mode, set adjust 7 */
#define FRAME_IRQ_LINE (LINE_ZERO + 212u)   /* 244 */

static uint32_t s_img[ROWS * COLS];
static uint32_t s_a[ROWS * COLS];
static uint32_t s_b[ROWS * COLS];

static void write_register(V9938 *vdp, unsigned reg, uint8_t value)
{
    v9938_write_port(vdp, 0x99, value);
    v9938_write_port(vdp, 0x99, (uint8_t)(0x80 | reg));
}

static void set_screen5_regs(V9938 *vdp)
{
    write_register(vdp, 0, 0x06);
    write_register(vdp, 1, 0x62);
    write_register(vdp, 8, 0x02);
    write_register(vdp, 2, 0x20);
    write_register(vdp, 7, 0x00);
    write_register(vdp, 9, 0x80);   /* 212-line mode */
    write_register(vdp, 18, 0x00);  /* vertical set adjust 7 (default) */
    write_register(vdp, 23, 0x00);
    write_register(vdp, 25, 0x00);
    write_register(vdp, 26, 0x00);
    write_register(vdp, 27, 0x00);
}

static void setup_screen5(V9938 *vdp)
{
    /* GRAPHIC 4 (SCREEN 5): R#0 = 0x06 selects the bitmap mode, R#1 = 0x62
     * keeps the 8x8 sprite mode with display enabled. R#2 = 0x20 puts the
     * page at 0x8000; R#8 disables sprites in the raster test fixture. */
    set_screen5_regs(vdp);
    for (unsigned a = 0; a < 0x20000u; a++)
        vdp->vram[a] = (uint8_t)(a ^ (a >> 5) ^ (a >> 9));
}

static void set_legacy_regs(V9938 *vdp)
{
    write_register(vdp, 0, 0x00);
    write_register(vdp, 1, 0x40);  /* display on, 8x8 sprites */
    write_register(vdp, 2, 0x04);  /* name table at 0x1000 */
    write_register(vdp, 3, 0x80);  /* colour table at 0x2000 */
    write_register(vdp, 4, 0x00);  /* pattern table at 0x0000 */
    write_register(vdp, 9, 0x80);  /* 212-line mode */
    write_register(vdp, 18, 0x00);
    write_register(vdp, 23, 0x00);
    write_register(vdp, 25, 0x00);
    write_register(vdp, 7, 0x00);
    write_register(vdp, 10, 0x00);
}

static void write_palette(V9938 *vdp, unsigned index,
                          unsigned r, unsigned g, unsigned b)
{
    write_register(vdp, 16, (uint8_t)index);
    v9938_write_port(vdp, 0x9A, (uint8_t)((r << 4) | b));
    v9938_write_port(vdp, 0x9A, (uint8_t)g);
}

/* Frame time (master ticks) at which the given raster line is scanned. */
static unsigned frame_time_for_raster(unsigned raster)
{
    unsigned offset = (raster + V9938_FRAME_LINES - FRAME_IRQ_LINE)
                      % V9938_FRAME_LINES;
    return (offset * FRAME_TICKS + V9938_FRAME_LINES - 1) / V9938_FRAME_LINES;
}

static void render(V9938 *vdp, uint32_t *out)
{
    memset(out, 0, ROWS * PITCH);
    v9938_render(vdp, out, PITCH);
}

static unsigned differing_pixels(const uint32_t *lhs, const uint32_t *rhs,
                                 unsigned row)
{
    unsigned n = 0;
    for (unsigned x = 0; x < COLS; x++)
        if (lhs[row * COLS + x] != rhs[row * COLS + x]) n++;
    return n;
}

static void test_frame_time_mapping(V9938 *vdp)
{
    v9938_frame_start(vdp);
    v9938_set_frame_time(vdp, 0, FRAME_TICKS);
    assert(vdp->currentLine == FRAME_IRQ_LINE);

    /* Display line 32 of the active area -> raster 64, 82 lines after the
     * interrupt: the split Space Manbow programs. */
    v9938_set_frame_time(vdp, frame_time_for_raster(LINE_ZERO + 32u),
                         FRAME_TICKS);
    assert(vdp->currentLine == LINE_ZERO + 32u);

    /* An arbitrary later line, and the wrap back to the top of the frame. */
    v9938_set_frame_time(vdp, frame_time_for_raster(200), FRAME_TICKS);
    assert(vdp->currentLine == 200);
    v9938_set_frame_time(vdp, frame_time_for_raster(20), FRAME_TICKS);
    assert(vdp->currentLine == 20);
    v9938_set_frame_time(vdp, FRAME_TICKS, FRAME_TICKS);
    assert(vdp->currentLine == FRAME_IRQ_LINE);
}

static void test_horizontal_retrace_status(V9938 *vdp)
{
    /* V9938 S#2 bit 5 is HR (horizontal retrace). For SCREEN 5 it is high
     * for 312 of 1368 master clocks per line; time zero is VSCAN at horizontal
     * phase 202. These edges are what Space Manbow polls around its split. */
    v9938_frame_start(vdp);
    write_register(vdp, 15, 0x02);

    v9938_set_frame_time(vdp, 0, FRAME_TICKS);
    assert((vdp->status[2] & 0x20) != 0);
    v9938_set_frame_time(vdp, 168, FRAME_TICKS);
    assert((vdp->status[2] & 0x20) != 0);
    v9938_set_frame_time(vdp, 169, FRAME_TICKS);
    assert((vdp->status[2] & 0x20) == 0);

    v9938_set_frame_time(vdp, 1225, FRAME_TICKS);
    assert((vdp->status[2] & 0x20) != 0);
    assert((v9938_read_port(vdp, 0x99) & 0x20) != 0);
    v9938_set_frame_time(vdp, 169, FRAME_TICKS);
    assert((v9938_read_port(vdp, 0x99) & 0x20) == 0);
    write_register(vdp, 15, 0x00);
}

static void test_vertical_scroll_split(V9938 *vdp)
{
    /* Baselines: the whole frame rendered with one scroll value. */
    write_register(vdp, 23, 0x00);
    v9938_frame_start(vdp);
    render(vdp, s_a);
    write_register(vdp, 23, 0x01);
    v9938_frame_start(vdp);
    render(vdp, s_b);

    /* Baseline difference has to be visible, otherwise the split below could
     * pass trivially. */
    for (unsigned y = 0; y < ROWS; y += 16)
        assert(differing_pixels(s_a, s_b, y) > 32);

    /* The split frame: HUD scroll 0 at the frame interrupt, playfield scroll 1
     * from display line 32 (raster 64) onwards. */
    write_register(vdp, 23, 0x00);
    v9938_frame_start(vdp);
    v9938_set_frame_time(vdp, 0, FRAME_TICKS);
    write_register(vdp, 23, 0x00);
    v9938_set_frame_time(vdp, frame_time_for_raster(LINE_ZERO + 32u),
                         FRAME_TICKS);
    assert(vdp->currentLine == 64);
    write_register(vdp, 23, 0x01);
    render(vdp, s_img);

    /* Framebuffer row y is scanned at raster line LINE_ZERO + y, so the split
     * lands on row 32 (raster 64 = LINE_ZERO + 32). */
    unsigned split_row = 64u - LINE_ZERO;
    assert(split_row == 32);
    for (unsigned y = 0; y < ROWS; y++) {
        const uint32_t *expect = (y < split_row) ? s_a : s_b;
        unsigned bad = 0;
        for (unsigned x = 0; x < COLS; x++)
            if (s_img[y * COLS + x] != expect[y * COLS + x]) bad++;
        if (bad) {
            fprintf(stderr, "row %u: %u/%u pixels differ from the expected "
                            "phase (%s)\n", y, bad, COLS,
                    y < split_row ? "HUD" : "playfield");
            exit(1);
        }
    }

    /* Rows above the split must not have picked up the playfield scroll and
     * rows below must not have kept the HUD scroll. */
    for (unsigned y = 0; y < split_row; y += 4) {
        if (differing_pixels(s_img, s_b, y) == 0) {
            fprintf(stderr, "row %u above the split used the playfield "
                            "scroll\n", y);
            exit(1);
        }
    }
    for (unsigned y = split_row; y < ROWS; y += 4) {
        if (differing_pixels(s_img, s_a, y) == 0) {
            fprintf(stderr, "row %u below the split kept the HUD scroll\n", y);
            exit(1);
        }
    }
}

static void test_display_page_split(V9938 *vdp)
{
    write_register(vdp, 23, 0x00);
    write_register(vdp, 2, 0x20);
    v9938_frame_start(vdp);
    render(vdp, s_a);
    write_register(vdp, 2, 0x40);   /* page 2, 0x10000 */
    v9938_frame_start(vdp);
    render(vdp, s_b);
    for (unsigned y = 0; y < ROWS; y += 16)
        assert(differing_pixels(s_a, s_b, y) > 32);

    /* Switch the display page at raster 100 -> framebuffer row 68. */
    write_register(vdp, 2, 0x20);
    v9938_frame_start(vdp);
    v9938_set_frame_time(vdp, 0, FRAME_TICKS);
    write_register(vdp, 2, 0x20);
    v9938_set_frame_time(vdp, frame_time_for_raster(100), FRAME_TICKS);
    assert(vdp->currentLine == 100);
    write_register(vdp, 2, 0x40);
    render(vdp, s_img);

    unsigned split_row = 100u - LINE_ZERO;
    assert(split_row == 68);
    for (unsigned y = 0; y < ROWS; y++) {
        const uint32_t *expect = (y < split_row) ? s_a : s_b;
        for (unsigned x = 0; x < COLS; x++)
            assert(s_img[y * COLS + x] == expect[y * COLS + x]);
    }
    write_register(vdp, 2, 0x20);
}

static void test_aleste_vblank_hud_state(V9938 *vdp)
{
    /* openMSX trace of Aleste: at VBlank (display line 214) the game writes
     * R#2=$3F and R#23=0 for the HUD; at the following line interrupt it
     * writes R#2=$1F and the new playfield scroll. The VBlank writes happen at
     * frame time zero, before raster wraps to the top of the next display. */
    write_register(vdp, 23, 0x00);
    write_register(vdp, 2, 0x3F);       /* HUD on page 1, 0x8000 */
    v9938_frame_start(vdp);
    render(vdp, s_b);

    write_register(vdp, 2, 0x1F);       /* previous frame ended on the game */
    write_register(vdp, 23, 0x37);
    v9938_frame_start(vdp);
    v9938_set_frame_time(vdp, 0, FRAME_TICKS);
    assert(vdp->currentLine == FRAME_IRQ_LINE);
    write_register(vdp, 2, 0x3F);       /* Aleste VBlank handler */
    write_register(vdp, 23, 0x00);

    /* The VBlank writes are registers for the next frame. Start that frame
     * before modelling its line-interrupt split. */
    v9938_frame_start(vdp);
    unsigned splitRaster = LINE_ZERO + 8u;
    v9938_set_frame_time(vdp, frame_time_for_raster(splitRaster), FRAME_TICKS);
    write_register(vdp, 2, 0x1F);       /* Aleste line-interrupt handler */
    write_register(vdp, 23, 0x12);

    assert(vdp->lineState[LINE_ZERO].r2 == 0x3F);
    assert(vdp->lineState[LINE_ZERO].r23 == 0x00);
    assert(vdp->lineState[splitRaster].r2 == 0x1F);
    assert(vdp->lineState[splitRaster].r23 == 0x12);

    render(vdp, s_img);
    unsigned splitRow = splitRaster - LINE_ZERO;
    assert(splitRow == 8);
    for (unsigned y = 0; y < splitRow; y++) {
        unsigned bad = differing_pixels(s_img, s_b, y);
        if (bad) {
            fprintf(stderr, "Aleste HUD row %u: %u pixels do not use the "
                            "VBlank page/scroll state\n", y, bad);
            exit(1);
        }
    }
}

static void test_sprite_register_split(void)
{
    V9938 *v = v9938_create();
    assert(v);
    setup_screen5(v);
    memset(v->vram, 0, sizeof v->vram);
    write_register(v, 1, 0x60); /* display on, 8x8 sprites */
    write_register(v, 5, 0x07); /* SAT at 0x200, colours at 0 */
    write_register(v, 6, 0x01); /* pattern at 0x800 */
    write_register(v, 8, 0x00);
    write_register(v, 11, 0x00);
    v->vram[0x200] = 0; v->vram[0x201] = 30;
    v->vram[0x204] = 216;
    v->vram[0x8600] = 0; v->vram[0x8601] = 90;
    v->vram[0x8604] = 216;
    for (unsigned row = 0; row < 8; row++) {
        v->vram[row] = 4;
        v->vram[0x8400 + row] = 6;
        v->vram[0x800 + row] = 0x80;
        v->vram[0x1000 + row] = 0xC0;
    }
    v9938_frame_start(v);
    render(v, s_a);
    assert(s_a[1 * COLS + 30] != s_a[1 * COLS + 90]);

    write_register(v, 1, 0x61); /* magnification */
    write_register(v, 5, 0x0F);
    write_register(v, 6, 0x02);
    write_register(v, 8, 0x20); /* solid colour 0 */
    write_register(v, 11, 0x01);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[1 * COLS + 90] != s_a[1 * COLS + 90]);

    write_register(v, 1, 0x60);
    write_register(v, 5, 0x07);
    write_register(v, 6, 0x01);
    write_register(v, 8, 0x00);
    write_register(v, 11, 0x00);
    v9938_frame_start(v);
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 4), FRAME_TICKS);
    write_register(v, 1, 0x61);
    write_register(v, 5, 0x0F);
    write_register(v, 6, 0x02);
    write_register(v, 8, 0x20);
    write_register(v, 11, 0x01);
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 6), FRAME_TICKS);
    write_register(v, 8, 0x02); /* disable sprites from this row onward */
    render(v, s_img);
    for (unsigned y = 0; y < 8; y++) {
        const uint32_t *expected = y < 4 ? s_a : s_b;
        for (unsigned x = 0; x < COLS; x++) {
            if (y >= 6) continue;
            assert(s_img[y * COLS + x] == expected[y * COLS + x]);
        }
    }
    assert(s_img[7 * COLS + 90] != s_b[7 * COLS + 90]);
    assert(s_img[7 * COLS + 30] == s_a[7 * COLS + 200]);
    assert(v->lineState[LINE_ZERO + 3].r5 == 0x07);
    assert(v->lineState[LINE_ZERO + 4].r5 == 0x0F);
    assert(v->lineState[LINE_ZERO + 6].r8 == 0x02);

    /* A blanking-time sprite-table change also carries across raster wrap. */
    v9938_frame_start(v);
    v9938_set_frame_time(v, 0, FRAME_TICKS);
    write_register(v, 8, 0x00);
    write_register(v, 5, 0x07);
    write_register(v, 6, 0x01);
    write_register(v, 11, 0x00);
    write_register(v, 1, 0x60);
    /* The blanking writes seed the next frame. Start it before modelling the
     * line-4 table change. */
    v9938_frame_start(v);
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 4), FRAME_TICKS);
    write_register(v, 5, 0x0F);
    write_register(v, 6, 0x02);
    write_register(v, 11, 0x01);
    assert(v->lineState[LINE_ZERO + 1].r5 == 0x07);
    assert(v->lineState[LINE_ZERO + 4].r5 == 0x0F);
    render(v, s_img);
    assert(s_img[1 * COLS + 30] == s_a[1 * COLS + 30]);
    assert(s_img[5 * COLS + 90] != s_a[5 * COLS + 90]);
    v9938_destroy(v);
}

static void test_blanking_and_tp_split(void)
{
    V9938 *v = v9938_create();
    assert(v);
    setup_screen5(v);
    write_register(v, 1, 0x60); /* display and 8x8 sprites */
    write_register(v, 7, 0x03);
    write_register(v, 8, 0x02); /* no sprites, TP clear */
    memset(v->vram, 0, sizeof v->vram);
    for (unsigned y = 0; y < 16; y++)
        v->vram[0x8000 + y * 128] = 0x10; /* palette 1, then colour 0 */
    v9938_frame_start(v);
    render(v, s_a);
    assert(s_a[0] != s_a[1]);
    write_register(v, 8, 0x22); /* solid zero */
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == s_a[0] && s_b[1] != s_a[1]);

    write_register(v, 8, 0x02);
    v9938_frame_start(v);
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 4), FRAME_TICKS);
    write_register(v, 1, 0x20); /* blank at row 4 */
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 8), FRAME_TICKS);
    write_register(v, 1, 0x60); /* resume at row 8 */
    write_register(v, 8, 0x22); /* solid colour zero from row 8 */
    render(v, s_img);
    for (unsigned y = 0; y < 12; y++) {
        assert(s_img[y * COLS] == (y < 4 ? s_a[y * COLS] :
                                  y < 8 ? s_a[y * COLS + 1] : s_b[y * COLS]));
        assert(s_img[y * COLS + 1] == (y < 4 ? s_a[y * COLS + 1] :
                                      y < 8 ? s_a[y * COLS + 1] : s_b[y * COLS + 1]));
    }
    assert(v->lineState[LINE_ZERO + 3].r1 == 0x60);
    assert(v->lineState[LINE_ZERO + 4].r1 == 0x20);
    assert(v->lineState[LINE_ZERO + 7].r8 == 0x02);
    assert(v->lineState[LINE_ZERO + 8].r8 == 0x22);

    /* Writes during VBlank carry to the following active line zero. */
    v9938_frame_start(v);
    v9938_set_frame_time(v, 0, FRAME_TICKS);
    write_register(v, 1, 0x20);
    write_register(v, 8, 0x02);
    /* The VBlank writes are next-frame state; start that frame to render it. */
    v9938_frame_start(v);
    render(v, s_img);
    assert(s_img[0] == s_a[1] && s_img[0] != s_a[0]);
    assert(s_img[10 * COLS] == s_a[10 * COLS + 1]);
    v9938_destroy(v);
}

/* Without v9938_frame_start() the VDP keeps its single-snapshot behaviour, so
 * existing callers and tests are unaffected. */
static void test_legacy_single_snapshot(void)
{
    V9938 *vdp = v9938_create();
    if (!vdp) {
        fprintf(stderr, "Failed to create V9938\n");
        exit(1);
    }
    setup_screen5(vdp);
    write_register(vdp, 23, 0x00);
    render(vdp, s_a);
    write_register(vdp, 23, 0x01);
    render(vdp, s_b);
    /* Every row used the last written scroll value. */
    for (unsigned y = 0; y < ROWS; y += 8)
        assert(differing_pixels(s_a, s_b, y) > 32);

    /* A frame time reported outside a started frame latches nothing per line:
     * the frame stays a single snapshot of the current registers. */
    v9938_set_frame_time(vdp, frame_time_for_raster(64), FRAME_TICKS);
    write_register(vdp, 23, 0x00);
    render(vdp, s_img);
    for (unsigned y = 0; y < ROWS; y++)
        for (unsigned x = 0; x < COLS; x++)
            assert(s_img[y * COLS + x] == s_a[y * COLS + x]);
    v9938_destroy(vdp);
}

static void test_legacy_raster_register_split(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_legacy_regs(v);
    memset(v->vram, 0, sizeof v->vram);
    for (unsigned row = 0; row < 27; row++) {
        for (unsigned col = 0; col < 32; col++) {
            v->vram[0x1000 + row * 32 + col] = 1;
            v->vram[0x1800 + row * 32 + col] = 2;
        }
    }
    for (unsigned i = 0; i < 8; i++) {
        v->vram[0x0008 + i] = 0x80; /* character 1: left dot */
        v->vram[0x0010 + i] = 0x01; /* character 2: right dot */
    }
    for (unsigned i = 0; i < 32; i++) v->vram[0x2000 + i] = 0xF1;

    set_legacy_regs(v);
    v9938_frame_start(v);
    render(v, s_a);
    write_register(v, 2, 0x06);          /* second name table */
    v9938_frame_start(v);
    render(v, s_b);
    for (unsigned y = 0; y < 192; y += 16)
        assert(differing_pixels(s_a, s_b, y) > 0);

    set_legacy_regs(v);
    v9938_frame_start(v);
    v9938_set_frame_time(v, 0, FRAME_TICKS);
    write_register(v, 2, 0x04);
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 32), FRAME_TICKS);
    write_register(v, 2, 0x06);
    render(v, s_img);

    for (unsigned y = 0; y < 192; y++) {
        const uint32_t *expect = (y < 32) ? s_a : s_b;
        for (unsigned x = 0; x < COLS; x++)
            assert(s_img[y * COLS + x] == expect[y * COLS + x]);
    }
    assert(v->lineState[LINE_ZERO + 31].r2 == 0x04);
    assert(v->lineState[LINE_ZERO + 32].r2 == 0x06);
    v9938_destroy(v);
}

static void test_midframe_mode_split(void)
{
    V9938 *v = v9938_create();
    assert(v);
    setup_screen5(v);
    v9938_frame_start(v);
    render(v, s_b);                     /* bitmap reference */

    set_legacy_regs(v);
    v9938_frame_start(v);
    render(v, s_a);                     /* legacy reference, same VRAM */
    for (unsigned y = 0; y < 192; y += 16)
        assert(differing_pixels(s_a, s_b, y) > 0);

    set_legacy_regs(v);
    v9938_frame_start(v);
    v9938_set_frame_time(v, 0, FRAME_TICKS);
    set_legacy_regs(v);
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 32), FRAME_TICKS);
    set_screen5_regs(v);
    render(v, s_img);

    for (unsigned y = 0; y < 192; y++) {
        const uint32_t *expect = (y < 32) ? s_a : s_b;
        for (unsigned x = 0; x < COLS; x++)
            assert(s_img[y * COLS + x] == expect[y * COLS + x]);
    }
    v9938_destroy(v);
}

static void test_midframe_palette_split(void)
{
    V9938 *v = v9938_create();
    assert(v);
    setup_screen5(v);
    for (unsigned y = 0; y < 64; y++)
        for (unsigned x = 0; x < 128; x++)
            v->vram[0x8000 + y * 128 + x] = 0x11; /* two colour-1 dots */

    write_palette(v, 1, 0, 7, 0);
    v9938_frame_start(v);
    render(v, s_a);
    write_palette(v, 1, 7, 0, 0);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_a[0] == 0x00FF00u);
    assert(s_b[0] == 0xFF0000u);

    write_palette(v, 1, 0, 7, 0);
    v9938_frame_start(v);
    v9938_set_frame_time(v, 0, FRAME_TICKS);
    write_palette(v, 1, 0, 7, 0);
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 32), FRAME_TICKS);
    write_palette(v, 1, 7, 0, 0);
    render(v, s_img);

    for (unsigned y = 0; y < 64; y++) {
        const uint32_t *expect = (y < 32) ? s_a : s_b;
        for (unsigned x = 0; x < COLS; x++)
            assert(s_img[y * COLS + x] == expect[y * COLS + x]);
    }
    assert(v->lineState[LINE_ZERO + 31].palette[1][1] == 7);
    assert(v->lineState[LINE_ZERO + 32].palette[1][0] == 7);
    v9938_destroy(v);
}

/* Test that legacy SCREEN 1-3 modes render 212 lines when R#9 bit 7 is set.
 * The old code only rendered 192 rows, leaving the bottom 20 rows blank.
 */
static void test_legacy_212_line_mode(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_legacy_regs(v);
    memset(v->vram, 0, sizeof v->vram);

    /* Pattern table: character 0 = all dots, character 1 = empty. */
    for (unsigned i = 0; i < 8; i++) {
        v->vram[0x0000 + i] = 0xFF;
        v->vram[0x0008 + i] = 0x00;
    }
    /* Colour table: every entry has colour 1 on colour 0 (blue on blue) so
     * the output is deterministic and non-zero for both pattern values. */
    for (unsigned i = 0; i < 32; i++) v->vram[0x2000 + i] = 0x11;
    /* Name table: rows 0-23 use character 0 (all dots), rows 24-26 use
     * character 1 (empty). The 212-line mode adds 20 rows below 192. */
    for (unsigned row = 0; row < 27; row++) {
        for (unsigned col = 0; col < 32; col++) {
            v->vram[0x1000 + row * 32 + col] = (row < 24) ? 0 : 1;
        }
    }
    /* Palette: colour 1 = blue. */
    write_palette(v, 1, 0, 0, 7);
    write_register(v, 7, 0x01); /* backdrop = colour 1 */

    /* 212-line mode with R#9 = 0x80 */
    write_register(v, 9, 0x80);
    v9938_frame_start(v);
    render(v, s_a);

    /* The render function should return 212 for 212-line mode. */
    v9938_frame_start(v);
    unsigned height = v9938_render(v, s_b, PITCH);
    assert(height == 212u);

    /* Verify that rows 192-211 are rendered, not blank. */
    for (unsigned y = 192; y < 212; y++) {
        for (unsigned x = 0; x < COLS; x++) {
            assert(s_b[y * COLS + x] != 0u);
        }
    }
    v9938_destroy(v);
}

static void set_graphic1_regs(V9938 *vdp)
{
    write_register(vdp, 0, 0x00);
    write_register(vdp, 1, 0x40);  /* display on, 8x8 sprites */
    write_register(vdp, 2, 0x04);  /* name table 0x1000 */
    write_register(vdp, 3, 0x80);  /* colour table 0x2000 */
    write_register(vdp, 4, 0x00);  /* pattern table 0x0000 */
    write_register(vdp, 9, 0x80);  /* 212-line mode */
    write_register(vdp, 10, 0x00);
    write_register(vdp, 18, 0x00);
    write_register(vdp, 23, 0x00);
    write_register(vdp, 25, 0x00);
    write_register(vdp, 7, 0x00);
}

static void set_graphic2_regs(V9938 *vdp)
{
    set_graphic1_regs(vdp);
    write_register(vdp, 0, 0x02);  /* GRAPHIC2 */
}

/* GRAPHIC1 R#23 scroll moves the name row and glyph row together, wraps at
 * 256 lines, and applies only from the raster line where it was written. */
static void test_legacy_vertical_scroll(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_graphic1_regs(v);
    memset(v->vram, 0, sizeof v->vram);

    /* Every character is solid. The colour table gives each group of eight
     * characters a distinct foreground colour, so each name row is one
     * identifiable band. */
    for (unsigned i = 0; i < 8 * 256; i++) v->vram[i] = 0xFF;
    for (unsigned i = 0; i < 32; i++)
        v->vram[0x2000 + i] = (uint8_t)(((15 - (i & 3)) << 4) | 1);
    for (unsigned row = 0; row < 32; row++)
        for (unsigned col = 0; col < 32; col++)
            v->vram[0x1000 + row * 32 + col] = (uint8_t)(row * 8);
    write_palette(v, 12, 0, 0, 7);   /* blue */
    write_palette(v, 13, 0, 7, 0);   /* green */
    write_palette(v, 14, 7, 0, 0);   /* red */
    write_palette(v, 15, 7, 7, 7);   /* white */
    write_register(v, 7, 0x01);

    write_register(v, 23, 0);
    v9938_frame_start(v);
    render(v, s_a);
    assert(s_a[0] == 0xFFFFFFu);         /* name row 0 -> colour 15 */
    assert(s_a[8 * COLS] == 0xFF0000u);  /* name row 8 -> colour 14 */
    assert(s_a[16 * COLS] == 0x00FF00u); /* name row 16 -> colour 13 */
    assert(s_a[24 * COLS] == 0x0000FFu); /* name row 24 -> colour 12 */

    /* Eight-line scroll: row 0 reads name row 8, row 8 reads name row 16,
     * and so on. */
    write_register(v, 23, 8);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0xFF0000u);
    assert(s_b[8 * COLS] == 0x00FF00u);
    assert(s_b[16 * COLS] == 0x0000FFu);
    assert(s_b[24 * COLS] == 0xFFFFFFu);

    /* The scroll is an 8-bit line counter: 255 shows source line 255,
     * which is name row 31 (colour 12). */
    write_register(v, 23, 255);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0x0000FFu);

    /* A mid-frame scroll change affects only its suffix. */
    write_register(v, 23, 0);
    v9938_frame_start(v);
    v9938_set_frame_time(v, 0, FRAME_TICKS);
    v9938_set_frame_time(v, frame_time_for_raster(LINE_ZERO + 8), FRAME_TICKS);
    write_register(v, 23, 8);
    render(v, s_img);
    for (unsigned y = 0; y < 32; y++) {
        uint32_t expect = y < 8 ? 0xFFFFFFu :
                          y < 16 ? 0x00FF00u :
                          y < 24 ? 0x0000FFu : 0xFFFFFFu;
        for (unsigned x = 0; x < COLS; x++)
            assert(s_img[y * COLS + x] == expect);
    }
    v9938_destroy(v);
}

/* GRAPHIC2/3 use the same R#23 line counter for the name row, the 8 KiB
 * pattern/colour quarter and the glyph row. R#3/R#4 low bits are table
 * masks: clearing them forces the corresponding quarter to zero. */
static void test_graphic2_vertical_scroll_and_masks(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_graphic2_regs(v);
    memset(v->vram, 0, sizeof v->vram);

    for (unsigned row = 0; row < 32; row++)
        for (unsigned col = 0; col < 32; col++)
            v->vram[0x1000 + row * 32 + col] = 0;
    for (unsigned i = 0; i < 8; i++) {
        v->vram[0x0000 + i] = 0x00;  /* quarter 0, char 0: empty */
        v->vram[0x0008 + i] = 0xFF;  /* quarter 0, char 1: solid */
        v->vram[0x0800 + i] = 0xFF;  /* quarter 1: solid */
        v->vram[0x1000 + i] = 0xFF;  /* quarter 2: solid */
    }
    for (unsigned i = 0; i < 16; i++) v->vram[0x2000 + i] = 0xF1;
    for (unsigned i = 0; i < 8; i++) v->vram[0x2800 + i] = 0x1F;
    write_palette(v, 1, 0, 0, 7);    /* blue */
    write_palette(v, 15, 7, 7, 7);   /* white */
    write_register(v, 7, 0x01);

    /* R#4=03 enables all four 8 KiB quarters. */
    write_register(v, 4, 0x03);
    write_register(v, 23, 0);
    v9938_frame_start(v);
    render(v, s_a);
    assert(s_a[0] == 0x0000FFu);         /* quarter 0, empty -> bg */

    write_register(v, 23, 64);           /* source line 64 = quarter 1 */
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0xFFFFFFu);         /* quarter 1 pattern -> fg */

    /* R#4=00 masks quarters 1-3 off: line 64 reads quarter 0 again. */
    write_register(v, 4, 0x00);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0x0000FFu);

    /* R#4=01 enables only quarters 0/1. */
    write_register(v, 4, 0x01);
    write_register(v, 23, 128);          /* source line 128 = quarter 2 */
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0x0000FFu);
    write_register(v, 4, 0x03);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0xFFFFFFu);

    /* R#3 low bits mask the colour-table quarter the same way. */
    write_register(v, 4, 0x03);
    write_register(v, 23, 64);
    write_register(v, 3, 0xA0);          /* colour quarter 1 enabled */
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0x0000FFu);         /* colour 0x1F -> fg 1 = blue */
    write_register(v, 3, 0x80);          /* colour quarter 1 masked off */
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0xFFFFFFu);         /* colour 0xF1 -> fg 15 = white */

    /* R#25 is reserved on the V9938 (V9958 horizontal-scroll register):
     * writes are ignored, so the name base stays 0x8000 and char 1 is used. */
    write_register(v, 2, 0x20);          /* name base 0x8000 */
    for (unsigned i = 0; i < 32; i++) v->vram[0x8000 + i] = 1;
    write_register(v, 4, 0x03);
    write_register(v, 23, 0);
    write_register(v, 25, 0x01);
    assert(v9938_peek_register(v, 25) == 0x00);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0xFFFFFFu);         /* char 1 from 0x8000 -> fg */
    v9938_destroy(v);
}

/* MULTICOLOR uses the same 8-bit R#23 line counter for the name row and
 * the 4-line pattern row. */
static void test_multicolor_vertical_scroll(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_graphic1_regs(v);
    write_register(v, 1, 0x48);  /* display on, M2 = MULTICOLOR */
    memset(v->vram, 0, sizeof v->vram);

    for (unsigned row = 0; row < 32; row++)
        for (unsigned col = 0; col < 32; col++)
            v->vram[0x1000 + row * 32 + col] = (row & 1) ? 1 : 0;
    for (unsigned i = 0; i < 8; i++) {
        v->vram[0x0000 + i] = (i == 0) ? 0x21 : 0x43;
        v->vram[0x0008 + i] = 0x65;
    }
    write_palette(v, 1, 0, 0, 7);    /* blue */
    write_palette(v, 2, 7, 0, 0);    /* red */
    write_palette(v, 3, 0, 7, 0);    /* green */
    write_palette(v, 4, 7, 7, 7);    /* white */
    write_palette(v, 5, 7, 7, 0);    /* yellow */
    write_palette(v, 6, 7, 0, 7);    /* magenta */
    write_palette(v, 7, 3, 3, 3);    /* grey */
    write_palette(v, 8, 7, 4, 0);    /* orange */
    write_register(v, 7, 0x01);

    write_register(v, 23, 0);
    v9938_frame_start(v);
    render(v, s_a);
    assert(s_a[0] == 0x0000FFu);         /* line 0, row 0 -> colour 1 */
    assert(s_a[4] == 0xFF0000u);         /* right block -> colour 2 */
    assert(s_a[4 * COLS] == 0x00FF00u);  /* line 4, pattern row 1 -> 0x43 */
    assert(s_a[4 * COLS + 4] == 0xFFFFFFu);

    write_register(v, 23, 4);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0x00FF00u);         /* line 4 of the same char row */
    assert(s_b[4] == 0xFFFFFFu);
    assert(s_b[4 * COLS] == 0xFFFF00u);  /* line 8, char 1, pattern row 0 */
    assert(s_b[4 * COLS + 4] == 0xFF00FFu);
    v9938_destroy(v);
}

/* GRAPHIC3 (SCREEN 4) also scrolls its 8 KiB pattern/colour tables with
 * R#23 (blueMSX RefreshLine4). */
static void test_graphic3_vertical_scroll(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_graphic1_regs(v);
    write_register(v, 0, 0x04);  /* GRAPHIC3 / SCREEN 4 */
    memset(v->vram, 0, sizeof v->vram);

    for (unsigned row = 0; row < 32; row++)
        for (unsigned col = 0; col < 32; col++)
            v->vram[0x1000 + row * 32 + col] = (row & 1) ? 1 : 0;
    for (unsigned i = 0; i < 8; i++) {
        v->vram[0x0000 + i] = 0x00;
        v->vram[0x0008 + i] = 0xFF;
    }
    for (unsigned i = 0; i < 32; i++) v->vram[0x2000 + i] = 0xF1;
    write_palette(v, 1, 0, 0, 7);
    write_palette(v, 15, 7, 7, 7);
    write_register(v, 7, 0x01);

    write_register(v, 23, 0);
    v9938_frame_start(v);
    render(v, s_a);
    assert(s_a[0] == 0x0000FFu);
    assert(s_a[8 * COLS] == 0xFFFFFFu);

    write_register(v, 23, 8);
    v9938_frame_start(v);
    render(v, s_b);
    assert(s_b[0] == 0xFFFFFFu);
    assert(s_b[8 * COLS] == 0x0000FFu);
    v9938_destroy(v);
}

/* R#18's low nibble is the horizontal set-adjust. Values 1..7 move the
 * active raster left by that many dots, 8..15 move it right by 8..1 dots,
 * and 0 is neutral (openMSX (R#18 & 15) ^ 7, minus 7). Space Manbow uses
 * this in SCREEN 4 for smooth scrolling between 8-dot tile steps. */
static void test_r18_horizontal_set_adjust(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_graphic1_regs(v);
    write_register(v, 0, 0x04);  /* GRAPHIC3 / SCREEN 4 */
    memset(v->vram, 0, sizeof v->vram);

    for (unsigned col = 0; col < 32; col++)
        v->vram[0x1000 + col] = (col & 1) ? 1 : 0;
    for (unsigned i = 0; i < 8; i++) {
        v->vram[0x0000 + i] = 0x00;  /* char 0: background */
        v->vram[0x0008 + i] = 0xFF;  /* char 1: foreground */
    }
    for (unsigned i = 0; i < 32; i++) v->vram[0x2000 + i] = 0xF1;
    write_palette(v, 0, 0, 0, 0);    /* backdrop */
    write_palette(v, 1, 0, 0, 7);    /* blue */
    write_palette(v, 15, 7, 7, 7);   /* white */
    write_register(v, 7, 0x00);

    write_register(v, 18, 0x00);     /* neutral */
    v9938_frame_start(v);
    render(v, s_a);
    assert(s_a[0] == 0x0000FFu);
    assert(s_a[8] == 0xFFFFFFu);

    write_register(v, 18, 0x01);     /* one dot left */
    v9938_frame_start(v);
    render(v, s_b);
    for (unsigned x = 0; x < COLS - 1; x++)
        assert(s_b[x] == s_a[x + 1]);
    assert(s_b[COLS - 1] == 0x000000u);

    write_register(v, 18, 0x0F);     /* one dot right */
    v9938_frame_start(v);
    render(v, s_b);
    for (unsigned x = 1; x < COLS; x++)
        assert(s_b[x] == s_a[x - 1]);
    assert(s_b[0] == 0x000000u);

    write_register(v, 18, 0x08);     /* eight dots right */
    v9938_frame_start(v);
    render(v, s_b);
    for (unsigned x = 8; x < COLS; x++)
        assert(s_b[x] == s_a[x - 8]);
    for (unsigned x = 0; x < 8; x++)
        assert(s_b[x] == 0x000000u);

    v9938_destroy(v);
}

static unsigned frame_time_for_line_with_base(unsigned line, unsigned base)
{
    unsigned offset = (line + V9938_FRAME_LINES - base) % V9938_FRAME_LINES;
    return (offset * FRAME_TICKS + V9938_FRAME_LINES - 1) / V9938_FRAME_LINES;
}

/* R#18 high nibble is the vertical set-adjust: openMSX's
 * getVerticalAdjust() is (R#18 >> 4) ^ 7, so 0 is neutral+7 and 7 is
 * neutral. It moves both the active-area origin and the R#19 line
 * interrupt. */
static void test_r18_vertical_set_adjust(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_screen5_regs(v);  /* R#18=00 -> adjust 7 */
    v9938_frame_start(v);
    v9938_set_frame_time(v, 0, FRAME_TICKS);
    unsigned line_adjust7 = v->currentLine;

    write_register(v, 18, 0x70);  /* adjust 0 (neutral) */
    v9938_frame_start(v);
    v9938_set_frame_time(v, 0, FRAME_TICKS);
    assert(v->currentLine == line_adjust7 - 7);

    write_register(v, 0, 0x16);   /* IE1 on, SCREEN 5 mode bits */
    write_register(v, 19, 100);
    write_register(v, 23, 0);

    write_register(v, 18, 0x00);  /* active origin 32, hint line 132 */
    v9938_frame_start(v);
    v->hintPending = 0;
    v9938_set_frame_time(v, frame_time_for_line_with_base(131, 244), FRAME_TICKS);
    assert(!v->hintPending);
    v9938_set_frame_time(v, frame_time_for_line_with_base(132, 244), FRAME_TICKS);
    assert(v->hintPending);

    write_register(v, 18, 0x70);  /* active origin 25, hint line 125 */
    v9938_frame_start(v);
    v->hintPending = 0;
    v9938_set_frame_time(v, frame_time_for_line_with_base(124, 237), FRAME_TICKS);
    assert(!v->hintPending);
    v9938_set_frame_time(v, frame_time_for_line_with_base(125, 237), FRAME_TICKS);
    assert(v->hintPending);
    v9938_destroy(v);
}

static void set_screen5_page(V9938 *vdp, uint8_t r2, uint8_t r9)
{
    write_register(vdp, 0, 0x06);
    write_register(vdp, 1, 0x62);
    write_register(vdp, 8, 0x02);  /* sprites disabled */
    write_register(vdp, 2, r2);
    write_register(vdp, 9, r9);
    write_register(vdp, 18, 0x00);
    write_register(vdp, 23, 0x00);
    write_register(vdp, 25, 0x00);
}

/* S#2 bit 1 (EO) is the even/odd field flag: it toggles on every frame
 * start and is independent of the R#9 interlace enable. R#9 bit 3 is the
 * interlace enable query. */
static void test_interlace_field_toggle(void)
{
    V9938 *v = v9938_create();
    assert(v);
    assert(!v9938_field_odd(v));
    v9938_frame_start(v);
    assert(v9938_field_odd(v));
    v9938_frame_start(v);
    assert(!v9938_field_odd(v));

    /* Only EO toggles; the other status bits are preserved. */
    v->status[2] |= 0x21;
    uint8_t before = v->status[2];
    v9938_frame_start(v);
    assert((v->status[2] & 0x21) == (before & 0x21));

    assert(!v9938_interlaced(v));
    write_register(v, 9, 0x08);
    assert(v9938_interlaced(v));
    v9938_destroy(v);
}

/* R#9 bit 2 enables even/odd page alternation in bitmap modes: the even
 * field forces page 0 and the odd field uses the R#2 bit 5 page (blueMSX
 * vdpIsOddPage / openMSX getEvenOddMask). R#25 bit 0 still forces page 0. */
static void test_even_odd_page_selection(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_screen5_page(v, 0x20, 0x80); /* R#2 page 1, even/odd disabled */
    memset(v->vram, 0, sizeof v->vram);
    for (unsigned y = 0; y < 212; y++) {
        for (unsigned x = 0; x < 128; x++) {
            v->vram[0x0000 + y * 128 + x] = 0x11; /* page 0: colour 1 */
            v->vram[0x8000 + y * 128 + x] = 0x22; /* page 1: colour 2 */
        }
    }
    write_palette(v, 1, 0, 7, 0); /* green */
    write_palette(v, 2, 7, 0, 0); /* red */

    /* R#9 bit 2 clear: R#2 bit 5 selects the page in both fields. */
    v9938_frame_start(v); /* odd field */
    render(v, s_a);
    assert(s_a[0] == 0xFF0000u);
    v9938_frame_start(v); /* even field */
    render(v, s_b);
    assert(s_b[0] == 0xFF0000u);

    /* R#9 bit 2 set: even field forces page 0, odd field uses page 1. */
    write_register(v, 9, 0x84);
    v9938_frame_start(v); /* odd */
    render(v, s_a);
    assert(s_a[0] == 0xFF0000u);
    v9938_frame_start(v); /* even */
    render(v, s_b);
    assert(s_b[0] == 0x00FF00u);

    /* The interlace bit does not change the page rule. */
    write_register(v, 9, 0x8C);
    v9938_frame_start(v); /* odd */
    render(v, s_a);
    assert(s_a[0] == 0xFF0000u);
    v9938_frame_start(v); /* even */
    render(v, s_b);
    assert(s_b[0] == 0x00FF00u);

    /* R#25 is reserved on the V9938, so its bit 0 cannot force page 0
     * (that is a V9958 feature); the odd field still uses R#2 page 1. */
    write_register(v, 9, 0x84);
    write_register(v, 25, 0x01);
    assert(v9938_peek_register(v, 25) == 0x00);
    v9938_frame_start(v); /* odd */
    render(v, s_a);
    assert(s_a[0] == 0xFF0000u);

    /* R#2 page 0: the odd field has no page-1 base to select. */
    write_register(v, 2, 0x00);
    v9938_frame_start(v); /* even */
    render(v, s_b);
    assert(s_b[0] == 0x00FF00u);
    v9938_frame_start(v); /* odd */
    render(v, s_b);
    assert(s_b[0] == 0x00FF00u);
    v9938_destroy(v);
}

/* R#9 bit 1 selects PAL timing (313 lines, 50 Hz) and is fixed at frame
 * start (openMSX VDP::frameStart). The PAL top border is 36 lines and the
 * S#2 VR bit marks vertical retrace outside the active display. */
static void test_pal_frame_timing_and_vr(void)
{
    V9938 *v = v9938_create();
    assert(v);
    set_screen5_regs(v);
    write_register(v, 9, 0x82);  /* PAL, 212-line */
    v9938_frame_start(v);
    assert(v9938_pal_timing(v));
    assert(v9938_frame_lines(v) == V9938_PAL_LINES);
    /* PAL 212-line origin = 3+13+36+0+7 = 59; frame time zero is the end
     * of the active area, line 59+212 = 271. */
    assert(v->currentLine == 271);

    v9938_set_frame_time(v, 0, 429545);
    assert(v->currentLine == 271);
    assert(v->status[2] & 0x40);  /* VBlank: VR set */

    /* Active row 0 (line 59): VR clear. */
    unsigned offset = (59 + V9938_PAL_LINES - 271) % V9938_PAL_LINES;
    unsigned elapsed = (offset * 429545u + V9938_PAL_LINES - 1) /
                       V9938_PAL_LINES;
    v9938_set_frame_time(v, elapsed, 429545);
    assert(v->currentLine == 59);
    assert(!(v->status[2] & 0x40));

    /* The line immediately before the active area is still display time. */
    offset = (58 + V9938_PAL_LINES - 271) % V9938_PAL_LINES;
    elapsed = (offset * 429545u + V9938_PAL_LINES - 1) / V9938_PAL_LINES;
    v9938_set_frame_time(v, elapsed, 429545);
    assert(v->currentLine == 58);
    assert(!(v->status[2] & 0x40));

    /* Top border line 10: VR set. */
    offset = (10 + V9938_PAL_LINES - 271) % V9938_PAL_LINES;
    elapsed = (offset * 429545u + V9938_PAL_LINES - 1) / V9938_PAL_LINES;
    v9938_set_frame_time(v, elapsed, 429545);
    assert(v->currentLine == 10);
    assert(v->status[2] & 0x40);

    /* R#19 line interrupt uses the PAL line count and top border. */
    write_register(v, 0, 0x16);
    write_register(v, 19, 100);
    write_register(v, 23, 0);
    v9938_frame_start(v);
    v->hintPending = 0;
    offset = (159 + V9938_PAL_LINES - 271) % V9938_PAL_LINES;
    elapsed = (offset * 429545u + V9938_PAL_LINES - 1) / V9938_PAL_LINES;
    v9938_set_frame_time(v, elapsed, 429545);
    assert(v->currentLine == 159);
    assert(v->hintPending);

    /* PAL timing is fixed at frame start: a mid-frame R#9 write does not
     * change the line count until the next frame boundary. */
    write_register(v, 9, 0x80);
    assert(v9938_frame_lines(v) == V9938_PAL_LINES);
    v9938_frame_start(v);
    assert(!v9938_pal_timing(v));
    assert(v9938_frame_lines(v) == V9938_FRAME_LINES);
    assert(v->currentLine == 244);
    v9938_destroy(v);
}

int main(void)
{
    V9938 *vdp = v9938_create();
    if (!vdp) {
        fprintf(stderr, "Failed to create V9938\n");
        return 1;
    }
    setup_screen5(vdp);

    test_frame_time_mapping(vdp);
    test_horizontal_retrace_status(vdp);
    test_vertical_scroll_split(vdp);
    test_display_page_split(vdp);
    test_aleste_vblank_hud_state(vdp);
    v9938_destroy(vdp);
    test_sprite_register_split();
    test_blanking_and_tp_split();
    test_legacy_single_snapshot();
    test_legacy_raster_register_split();
    test_midframe_mode_split();
    test_midframe_palette_split();
    test_legacy_212_line_mode();
    test_legacy_vertical_scroll();
    test_graphic2_vertical_scroll_and_masks();
    test_multicolor_vertical_scroll();
    test_graphic3_vertical_scroll();
    test_r18_vertical_set_adjust();
    test_r18_horizontal_set_adjust();
    test_interlace_field_toggle();
    test_even_odd_page_selection();
    test_pal_frame_timing_and_vr();

    printf("vdp_raster_split_test: all checks passed\n");
    return 0;
}
