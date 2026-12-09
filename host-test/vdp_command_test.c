/* Command-engine coverage for the V9938: POINT/PSET/LMMV/LMMM/LMMC/HMMV/
 * HMMM/YMMM/HMMC across SCREEN 5-8, all logical operations, zero extents,
 * clipping, overlap and argument bits. Reference semantics are openMSX
 * VDPCmdEngine.cc (clipNX/clipNY, execute*) and blueMSX V9938.c. */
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

static const uint8_t mode_r0[4] = { 0x06, 0x08, 0x0A, 0x0E };
static const unsigned mode_ppb[4] = { 2, 4, 2, 1 };

static unsigned t_pixel_addr(unsigned mode, unsigned x, unsigned y)
{
    switch (mode) {
    case 0: return ((y & 1023) << 7) | ((x & 255) >> 1);
    case 1: return ((y & 1023) << 7) | ((x & 511) >> 2);
    case 2: return (((y & 511) << 7) | ((x & 511) >> 2) |
                    ((x & 2) << 15)) & 0x1FFFF;
    default:return (((y & 511) << 7) | ((x & 255) >> 1) |
                    ((x & 1) << 16)) & 0x1FFFF;
    }
}

static unsigned t_pixel_shift(unsigned mode, unsigned x)
{
    if (mode == 1) return ((~x) & 3) << 1;
    if (mode == 3) return 0;
    return ((~x) & 1) << 2;
}

static unsigned t_pixel_mask(unsigned mode)
{
    return mode == 1 ? 3 : (mode == 3 ? 255 : 15);
}

static uint8_t get_pixel(const V9938 *v, unsigned mode, unsigned x, unsigned y)
{
    unsigned a = t_pixel_addr(mode, x, y);
    return (v->vram[a] >> t_pixel_shift(mode, x)) & t_pixel_mask(mode);
}

static void put_pixel(V9938 *v, unsigned mode, unsigned x, unsigned y, uint8_t c)
{
    unsigned a = t_pixel_addr(mode, x, y);
    unsigned shift = t_pixel_shift(mode, x);
    unsigned mask = t_pixel_mask(mode);
    v->vram[a] = (uint8_t)((v->vram[a] & ~(mask << shift)) |
                           ((c & mask) << shift));
}

static void reg(V9938 *v, unsigned r, uint8_t value)
{
    v9938_write_port(v, 0x99, value);
    v9938_write_port(v, 0x99, (uint8_t)(0x80 | r));
}

static V9938 *make_mode(unsigned mode)
{
    V9938 *v = v9938_create();
    assert(v);
    reg(v, 0, mode_r0[mode]);
    reg(v, 1, 0x00);
    reg(v, 8, 0x02);
    reg(v, 23, 0x00);
    reg(v, 25, 0x00);
    return v;
}

static void set_cmd(V9938 *v, unsigned sx, unsigned sy,
                    unsigned dx, unsigned dy, unsigned nx, unsigned ny,
                    uint8_t color, uint8_t arg)
{
    reg(v, 32, sx & 0xFF); reg(v, 33, (sx >> 8) & 3);
    reg(v, 34, sy & 0xFF); reg(v, 35, (sy >> 8) & 3);
    reg(v, 36, dx & 0xFF); reg(v, 37, (dx >> 8) & 3);
    reg(v, 38, dy & 0xFF); reg(v, 39, (dy >> 8) & 3);
    reg(v, 40, nx & 0xFF); reg(v, 41, (nx >> 8) & 3);
    reg(v, 42, ny & 0xFF); reg(v, 43, (ny >> 8) & 3);
    reg(v, 44, color);
    reg(v, 45, arg);
}

static void cmd(V9938 *v, uint8_t opcode)
{
    reg(v, 46, opcode);
}

static uint8_t logical_ref(unsigned op, uint8_t d, uint8_t s)
{
    uint8_t r;
    switch (op) {
    case 0: r = s; break;
    case 1: r = d & s; break;
    case 2: r = d | s; break;
    case 3: r = d ^ s; break;
    case 4: r = (uint8_t)~s; break;
    case 8: r = s ? s : d; break;
    case 9: r = s ? (d & s) : d; break;
    case 10:r = s ? (d | s) : d; break;
    case 11:r = s ? (d ^ s) : d; break;
    case 12:r = s ? (uint8_t)~s : d; break;
    default:r = d; break; /* 5,6,7,13,14,15 are dummy operations. */
    }
    return r & 15;
}

static void test_pset_point_all_modes(void)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        V9938 *v = make_mode(mode);
        uint8_t color = mode == 3 ? 0xE3 : (uint8_t)(0xA + mode);
        set_cmd(v, 0, 0, 5, 3, 1, 1, color, 0);
        cmd(v, 0x50); /* PSET, IMP */
        assert(get_pixel(v, mode, 5, 3) == (color & t_pixel_mask(mode)));
        assert(get_pixel(v, mode, 4, 3) == 0);
        assert(!(v->status[2] & 0x01));

        set_cmd(v, 5, 3, 0, 0, 1, 1, 0, 0);
        cmd(v, 0x40); /* POINT */
        assert(v->status[7] == (color & t_pixel_mask(mode)));
        assert(!(v->status[2] & 0x01));
        v9938_destroy(v);
    }
    puts("PASS: PSET/POINT in SCREEN 5-8");
}

static void test_lmmv_logical_ops(void)
{
    for (unsigned op = 0; op < 16; op++) {
        V9938 *v = make_mode(0);
        put_pixel(v, 0, 10, 10, 5);
        set_cmd(v, 0, 0, 10, 10, 1, 1, 3, 0);
        cmd(v, (uint8_t)(0x80 | op));
        assert(get_pixel(v, 0, 10, 10) == logical_ref(op, 5, 3));
        assert(!(v->status[2] & 0x01));
        v9938_destroy(v);
    }
    /* Transparent operations leave the destination untouched for colour 0. */
    for (unsigned op = 8; op <= 12; op++) {
        V9938 *v = make_mode(0);
        put_pixel(v, 0, 10, 10, 5);
        set_cmd(v, 0, 0, 10, 10, 1, 1, 0, 0);
        cmd(v, (uint8_t)(0x80 | op));
        assert(get_pixel(v, 0, 10, 10) == 5);
        v9938_destroy(v);
    }
    /* Non-transparent NOT writes the complement even for colour 0. */
    V9938 *v = make_mode(0);
    put_pixel(v, 0, 10, 10, 5);
    set_cmd(v, 0, 0, 10, 10, 1, 1, 0, 0);
    cmd(v, 0x84);
    assert(get_pixel(v, 0, 10, 10) == 15);
    v9938_destroy(v);
    puts("PASS: LMMV logical operations 0-15 and transparent colour zero");
}

static void test_lmmm_overlap_direction(void)
{
    V9938 *v = make_mode(0);
    for (unsigned x = 0; x < 10; x++) put_pixel(v, 0, x, 5, (uint8_t)(x + 1));
    /* Destination above source with DIX=0: the forward copy must not feed
     * already-written pixels back into the source. */
    set_cmd(v, 0, 5, 20, 5, 8, 1, 0, 0);
    cmd(v, 0x90);
    for (unsigned x = 0; x < 8; x++)
        assert(get_pixel(v, 0, 20 + x, 5) == x + 1);

    /* Overlapping copy to the right: start at the right edge and use DIX=1
     * so the command walks away from the destination. */
    set_cmd(v, 7, 5, 9, 5, 8, 1, 0, 0x04);
    cmd(v, 0x90);
    for (unsigned x = 0; x < 8; x++)
        assert(get_pixel(v, 0, 2 + x, 5) == x + 1);
    assert(get_pixel(v, 0, 0, 5) == 1);
    assert(get_pixel(v, 0, 1, 5) == 2);

    /* Vertical overlap: destination below source; DIY=1 from the bottom. */
    for (unsigned y = 0; y < 6; y++) put_pixel(v, 0, 30, y, (uint8_t)(y + 1));
    set_cmd(v, 30, 5, 30, 7, 1, 6, 0, 0x08);
    cmd(v, 0x90);
    for (unsigned y = 0; y < 6; y++)
        assert(get_pixel(v, 0, 30, 2 + y) == y + 1);
    v9938_destroy(v);
    puts("PASS: LMMM logical copy, overlap direction and argument bits");
}

static void test_byte_commands_all_modes(void)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        V9938 *v = make_mode(mode);
        unsigned ppb = mode_ppb[mode];
        uint8_t color = 0xA5;

        /* HMMV: one packed byte. */
        set_cmd(v, 0, 0, 16, 3, ppb, 1, color, 0);
        cmd(v, 0xC0);
        unsigned a = t_pixel_addr(mode, 16, 3);
        assert(v->vram[a] == color);
        assert(v->vram[a + 1] == 0);

        /* HMMM: copy that byte to another location. */
        set_cmd(v, 16, 3, 40, 4, ppb, 1, 0, 0);
        cmd(v, 0xD0);
        assert(v->vram[t_pixel_addr(mode, 40, 4)] == color);

        /* YMMM: copy rows from SY to DY at the same X, from DX to the
         * right edge (NX is ignored). */
        for (unsigned y = 0; y < 3; y++) {
            unsigned rowAddr = t_pixel_addr(mode, 16, 20 + y);
            v->vram[rowAddr] = (uint8_t)(0x10 + y);
        }
        set_cmd(v, 0, 20, 16, 30, 0, 3, 0, 0);
        cmd(v, 0xE0);
        for (unsigned y = 0; y < 3; y++) {
            unsigned srcAddr = t_pixel_addr(mode, 16, 20 + y);
            unsigned dstAddr = t_pixel_addr(mode, 16, 30 + y);
            assert(v->vram[dstAddr] == v->vram[srcAddr]);
        }
        v9938_destroy(v);
    }
    puts("PASS: HMMV/HMMM/YMMM in SCREEN 5-8");
}

static void test_byte_extents_and_clipping(void)
{
    /* NX=0 and NX < pixels-per-byte both mean a full line of bytes. */
    for (unsigned nx = 0; nx <= 1; nx++) {
        V9938 *v = make_mode(0);
        set_cmd(v, 0, 0, 0, 7, nx, 1, 0x5A, 0);
        cmd(v, 0xC0);
        for (unsigned x = 0; x < 128; x++)
            assert(v->vram[7 * 128 + x] == 0x5A);
        v9938_destroy(v);
    }

    /* NY=0 means 1024 rows; SCREEN 5 wraps through the 128 KiB space. */
    V9938 *v = make_mode(0);
    set_cmd(v, 0, 0, 0, 0, 2, 0, 0xC3, 0);
    cmd(v, 0xC0);
    assert(v->vram[0] == 0xC3);
    assert(v->vram[1023 * 128] == 0xC3);
    v9938_destroy(v);

    /* DIX=0 clips at the right edge; DIX=1 at the left edge. */
    v = make_mode(0);
    set_cmd(v, 0, 0, 250, 3, 10, 1, 0x11, 0x00);
    cmd(v, 0xC0);
    assert(v->vram[3 * 128 + 124] == 0x00);
    assert(v->vram[3 * 128 + 125] == 0x11);
    assert(v->vram[3 * 128 + 126] == 0x11);
    assert(v->vram[3 * 128 + 127] == 0x11);
    set_cmd(v, 0, 0, 250, 4, 10, 1, 0x22, 0x04);
    cmd(v, 0xC0);
    assert(v->vram[4 * 128 + 121] == 0x22);
    assert(v->vram[4 * 128 + 125] == 0x22);
    assert(v->vram[4 * 128 + 126] == 0x00);

    /* Out-of-range DX still processes one byte at the wrapped coordinate. */
    set_cmd(v, 0, 0, 256, 5, 2, 1, 0x33, 0);
    cmd(v, 0xC0);
    assert(v->vram[5 * 128] == 0x33);
    assert(v->vram[5 * 128 + 1] == 0x00);

    /* DIY clips the vertical extent to DY+1 rows. */
    v9938_destroy(v);
    v = make_mode(0);
    set_cmd(v, 0, 0, 0, 2, 2, 10, 0x44, 0x08);
    cmd(v, 0xC0);
    assert(v->vram[0] == 0x44);
    assert(v->vram[2 * 128] == 0x44);
    assert(v->vram[3 * 128] == 0x00);
    v9938_destroy(v);
    puts("PASS: byte command zero extents and DIX/DIY clipping");
}

static void test_lmmc_hmmc_all_modes(void)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        V9938 *v = make_mode(mode);
        unsigned ppb = mode_ppb[mode];
        uint8_t color = mode == 3 ? 0xE3 : (uint8_t)(0xA + mode);

        /* LMMC: the R#44 write made before the command is latched as the
         * first transfer pixel (zero at x=8); subsequent writes follow. */
        set_cmd(v, 0, 0, 8, 6, ppb * 2, 1, 0, 0);
        cmd(v, 0xB0);
        reg(v, 17, 0x80 | 44);
        v9938_write_port(v, 0x9B, color);
        v9938_write_port(v, 0x9B, color);
        assert(get_pixel(v, mode, 8, 6) == 0);
        assert(get_pixel(v, mode, 9, 6) == (color & t_pixel_mask(mode)));
        if (ppb > 1)
            assert(get_pixel(v, mode, 10, 6) == (color & t_pixel_mask(mode)));
        cmd(v, 0x00); /* abort any remaining transfer before the next case */

        /* HMMC: one packed byte per R#44 write, again with the pre-command
         * colour register latched as the first byte. */
        set_cmd(v, 0, 0, 16, 9, ppb * 2, 1, 0, 0);
        cmd(v, 0xF0);
        reg(v, 17, 0x80 | 44);
        v9938_write_port(v, 0x9B, 0x5A);
        assert(v->vram[t_pixel_addr(mode, 16, 9)] == 0x00);
        assert(v->vram[t_pixel_addr(mode, 16 + ppb, 9)] == 0x5A);
        assert(!(v->status[2] & 0x01));
        v9938_destroy(v);
    }
    puts("PASS: LMMC/HMMC in SCREEN 5-8");
}

static void test_lmcm_clipping(void)
{
    V9938 *v = make_mode(0);
    for (unsigned x = 0; x < 8; x++) put_pixel(v, 0, x, 2, (uint8_t)(x + 1));
    /* DIY clips a downward LMCM to SY+1 rows. */
    set_cmd(v, 0, 2, 0, 0, 4, 10, 0, 0x08);
    cmd(v, 0xA0);
    reg(v, 17, 0x80 | 44);
    assert(v9938_read_port(v, 0x9B) == 1);
    assert(v9938_read_port(v, 0x9B) == 2);
    assert(v9938_read_port(v, 0x9B) == 3);
    assert(v9938_read_port(v, 0x9B) == 4);
    assert(v->status[2] & 0x01); /* three clipped rows, not ten */
    for (unsigned i = 4; i < 12; i++)
        (void)v9938_read_port(v, 0x9B);
    assert(!(v->status[2] & 0x01));
    v9938_destroy(v);
    puts("PASS: LMCM DIY clipping");
}


static void test_point_cl_and_s7(void)
{
    V9938 *v = make_mode(0);
    put_pixel(v, 0, 7, 4, 0xA);
    set_cmd(v, 7, 4, 0, 0, 1, 1, 0, 0);
    cmd(v, 0x40);
    assert(v->status[7] == 0xA);
    assert(v->reg[44] == 0xA);
    assert(v9938_read(v, 44) == 0xA);
    /* S#7 read clears TR, as blueMSX vdpGetColor / openMSX readStatusReg. */
    v->status[2] |= 0x80;
    reg(v, 15, 7);
    assert(v9938_read_port(v, 0x99) == 0xA);
    assert(!(v->status[2] & 0x80));
    v9938_destroy(v);
    puts("PASS: POINT updates CL/R#44 and S#7, and S#7 clears TR");
}

static void test_completion_registers(void)
{
    /* LMMV: DY advances by the row count, NY reaches zero. */
    V9938 *v = make_mode(0);
    set_cmd(v, 0, 0, 10, 5, 2, 3, 7, 0);
    cmd(v, 0x80);
    assert(v->reg[38] == 8);
    assert(v->reg[39] == 0);
    assert(v->reg[42] == 0);
    assert(v->reg[36] == 10); /* DX unchanged */
    assert(v->reg[40] == 2);  /* NX unchanged */
    v9938_destroy(v);

    /* LMMV with DIY clipping: 10 NY clipped to 3 rows, NY=7. */
    v = make_mode(0);
    set_cmd(v, 0, 0, 10, 2, 2, 10, 7, 0x08);
    cmd(v, 0x80);
    assert(v->reg[38] == 0xFF);
    assert(v->reg[39] == 3);
    assert(v->reg[42] == 7);
    v9938_destroy(v);

    /* LMMM advances both source and destination Y. */
    v = make_mode(0);
    set_cmd(v, 1, 2, 10, 5, 2, 3, 0, 0);
    cmd(v, 0x90);
    assert(v->reg[34] == 5);
    assert(v->reg[38] == 8);
    assert(v->reg[42] == 0);
    assert(v->reg[32] == 1);
    assert(v->reg[36] == 10);
    v9938_destroy(v);

    /* HMMV and HMMM update the same completion registers. */
    v = make_mode(0);
    set_cmd(v, 0, 0, 10, 5, 2, 3, 0xA5, 0);
    cmd(v, 0xC0);
    assert(v->reg[38] == 8);
    assert(v->reg[42] == 0);
    v9938_destroy(v);

    v = make_mode(0);
    set_cmd(v, 1, 2, 10, 5, 2, 3, 0, 0);
    cmd(v, 0xD0);
    assert(v->reg[34] == 5);
    assert(v->reg[38] == 8);
    assert(v->reg[42] == 0);
    v9938_destroy(v);

    /* YMMM advances both Y coordinates. */
    v = make_mode(0);
    set_cmd(v, 0, 20, 10, 30, 0, 3, 0, 0);
    cmd(v, 0xE0);
    assert(v->reg[34] == 23);
    assert(v->reg[38] == 33);
    assert(v->reg[42] == 0);
    v9938_destroy(v);

    /* LINE updates DY only; DX is preserved. */
    v = make_mode(0);
    set_cmd(v, 0, 0, 10, 20, 10, 0, 7, 0);
    cmd(v, 0x70);
    assert(v->reg[38] == 20);
    assert(v->reg[36] == 10);
    v9938_destroy(v);

    v = make_mode(0);
    set_cmd(v, 0, 0, 0, 30, 16, 16, 9, 0);
    cmd(v, 0x70);
    assert(v->reg[38] == 46);
    v9938_destroy(v);
    puts("PASS: completion updates SY/DY/NY and preserves NX/SX/DX");
}

static void test_transfer_completion_registers(void)
{
    /* LMMC with DIY clipping: 10 NY clipped to 3 rows, NY=7. */
    V9938 *v = make_mode(0);
    set_cmd(v, 0, 0, 8, 6, 1, 10, 0, 0x08);
    cmd(v, 0xB0);
    reg(v, 17, 0x80 | 44);
    for (unsigned i = 0; i < 7; i++)
        v9938_write_port(v, 0x9B, 0x0A);
    assert(v->reg[38] == 0xFF);
    assert(v->reg[39] == 3);
    assert(v->reg[42] == 3);
    assert(!(v->status[2] & 0x01));
    v9938_destroy(v);

    /* HMMC uses the same completion registers. */
    v = make_mode(0);
    set_cmd(v, 0, 0, 16, 6, 2, 10, 0, 0x08);
    cmd(v, 0xF0);
    reg(v, 17, 0x80 | 44);
    for (unsigned i = 0; i < 7; i++)
        v9938_write_port(v, 0x9B, 0x5A);
    assert(v->reg[38] == 0xFF);
    assert(v->reg[39] == 3);
    assert(v->reg[42] == 3);
    v9938_destroy(v);

    /* LMCM updates source Y. */
    v = make_mode(0);
    for (unsigned x = 0; x < 4; x++) put_pixel(v, 0, x, 2, (uint8_t)(x + 1));
    set_cmd(v, 0, 2, 0, 0, 1, 10, 0, 0x08);
    cmd(v, 0xA0);
    reg(v, 17, 0x80 | 44);
    (void)v9938_read_port(v, 0x9B);
    (void)v9938_read_port(v, 0x9B);
    (void)v9938_read_port(v, 0x9B);
    assert(v->reg[34] == 0xFF);
    assert(v->reg[35] == 3);
    assert(v->reg[42] == 7);
    assert(!(v->status[2] & 0x01));
    v9938_destroy(v);
    puts("PASS: LMMC/HMMC/LMCM completion registers");
}

static void test_command_readback_and_abort(void)
{
    V9938 *v = make_mode(0);
    set_cmd(v, 0, 0, 10, 10, 1, 1, 3, 0);
    cmd(v, 0x84); /* LMMV NOT, LO=4; command completes immediately. */
    assert(v9938_read(v, 46) == 0x04);

    /* Start an LMMC transfer and check CM while it is active. */
    set_cmd(v, 0, 0, 8, 6, 4, 1, 0, 0);
    cmd(v, 0xB0);
    assert(v9938_read(v, 46) == 0xB0);
    reg(v, 17, 46);
    assert(v9938_read_port(v, 0x9B) == 0xB0);

    /* CMD=0 aborts: CE and CM clear, further R#44 writes do not touch VRAM. */
    cmd(v, 0x00);
    assert(!(v->status[2] & 0x01));
    assert(v9938_read(v, 46) == 0x00);
    uint8_t before = v->vram[t_pixel_addr(0, 8, 6)];
    reg(v, 17, 0x80 | 44);
    v9938_write_port(v, 0x9B, 0x0F);
    assert(v->vram[t_pixel_addr(0, 8, 6)] == before);
    v9938_destroy(v);
    puts("PASS: R#46 CM/LO readback and abort behavior");
}

int main(void)
{
    test_pset_point_all_modes();
    test_lmmv_logical_ops();
    test_lmmm_overlap_direction();
    test_byte_commands_all_modes();
    test_byte_extents_and_clipping();
    test_lmmc_hmmc_all_modes();
    test_lmcm_clipping();
    test_point_cl_and_s7();
    test_completion_registers();
    test_transfer_completion_registers();
    test_command_readback_and_abort();
    printf("vdp_command_test: all checks passed\n");
    return 0;
}