/* Incremental V9938 command-engine timing, CE/TR backpressure and contention. */
#include "v9938.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); \
        exit(1); \
    } \
} while (0)

static void reg(V9938 *v, unsigned r, uint8_t value)
{
    v9938_write_port(v, 0x99, value);
    v9938_write_port(v, 0x99, (uint8_t)(0x80 | r));
}

static void cmd(V9938 *v, uint8_t value)
{
    reg(v, 46, value);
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

static V9938 *make_vdp(void)
{
    V9938 *v = v9938_create();
    CHECK(v != NULL, "v9938_create");
    v9938_set_timing_mode(v, 1);
    reg(v, 0, 0x06); /* SCREEN 5 */
    reg(v, 1, 0x00);
    reg(v, 8, 0x02); /* sprites disabled */
    reg(v, 9, 0x00);
    return v;
}

static void test_hmmm_is_incremental(void)
{
    V9938 *v = make_vdp();
    for (unsigned i = 0; i < 8; i++) {
        v->vram[i] = 0x11;
        v->vram[128 + i] = 0x11;
    }

    set_cmd(v, 0, 0, 0, 10, 8, 2, 0, 0);
    cmd(v, 0xD0); /* HMMM, 8 bytes total */

    CHECK(v->status[2] & 0x01, "HMMM starts with CE set");
    CHECK(v->vram[10 * 128] == 0x00, "HMMM does not complete on R#46 write");

    v9938_set_frame_time(v, 1000, 357954);
    CHECK(v->status[2] & 0x01, "HMMM remains busy after one time slice");
    CHECK(v->vram[10 * 128] == 0x11, "first HMMM byte copied");
    CHECK(v->vram[10 * 128 + 1] == 0x11, "second HMMM byte copied");
    CHECK(v->vram[10 * 128 + 2] == 0x00, "later HMMM bytes still pending");

    v9938_set_frame_time(v, 357954, 357954);
    for (unsigned i = 0; i < 4; i++) {
        CHECK(v->vram[10 * 128 + i] == 0x11, "HMMM row 0 byte copied");
        CHECK(v->vram[11 * 128 + i] == 0x11, "HMMM row 1 byte copied");
    }
    CHECK(v->vram[10 * 128 + 4] == 0x00, "HMMM width is four bytes");
    CHECK(!(v->status[2] & 0x01), "HMMM clears CE when done");
    CHECK(v->reg[38] == 12, "HMMM updates DY");
    CHECK(v->reg[42] == 0, "HMMM updates NY");
    v9938_destroy(v);
    puts("PASS: HMMM executes incrementally with CE");
}

static void test_hmmc_tr_backpressure(void)
{
    V9938 *v = make_vdp();
    unsigned t = 1000;
    reg(v, 17, 0x80 | 44); /* indirect R#44, no auto-increment */
    set_cmd(v, 0, 0, 0, 0, 4, 1, 0, 0);
    v->transferColorPending = 0;
    cmd(v, 0xF0); /* HMMC, two packed bytes */

    CHECK(!(v->status[2] & 0x80), "HMMC starts with TR clear");
    v9938_set_frame_time(v, t, 357954);
    CHECK(v->status[2] & 0x80, "HMMC raises TR after a time slice");

    /* R#44 writes latch CL and clear TR immediately. The command engine
     * consumes the latched byte on a later command-clock advance. */
    v9938_write(v, 0x9B, 0x11);
    CHECK(!(v->status[2] & 0x80), "R#44 write clears TR");
    CHECK(v->vram[0] == 0x00, "HMMC byte waits for command clock");
    t += 100;
    v9938_set_frame_time(v, t, 357954);
    CHECK(v->vram[0] == 0x11, "latched HMMC byte consumed");
    CHECK(!(v->status[2] & 0x80), "TR clears after consumed byte");

    v9938_set_frame_time(v, t + 100, 357954);
    CHECK(v->status[2] & 0x80, "HMMC re-raises TR");

    /* Writes are not dropped while TR is clear; the last latched CL is
     * consumed by the engine when its command clock arrives. */
    v9938_write(v, 0x9B, 0x22);
    CHECK(!(v->status[2] & 0x80), "second R#44 write clears TR");
    t += 200;
    v9938_set_frame_time(v, t, 357954);
    CHECK(v->vram[1] == 0x22, "streamed HMMC byte consumed");
    CHECK(!(v->status[2] & 0x01), "HMMC clears CE after final byte");
    v9938_destroy(v);
    puts("PASS: HMMC TR backpressure");
}

static void test_hmmc_cbios_stream(void)
{
    /* C-BIOS draws its MSX2 logo with HMMC NX=256, NY=85 in SCREEN 5 and
     * sends 255/256-byte OTIR bursts at the core's 23 T-state repeat interval. Every
     * byte must survive in order; dropping writes while TR is clear leaves
     * only every third byte and garbles the logo. */
    enum { WIDTH_BYTES = 128, HEIGHT = 85, BYTES = WIDTH_BYTES * HEIGHT };
    static uint8_t src[BYTES];
    for (unsigned i = 0; i < BYTES; i++) src[i] = (uint8_t)(i * 7u + 3u);

    V9938 *v = make_vdp();
    reg(v, 17, 0x80 | 44);
    set_cmd(v, 0, 0, 0, 31, 256, 85, 0, 0);
    v->transferColorPending = 0;
    cmd(v, 0xF0);
    reg(v, 17, 0x80 | 44);

    unsigned sent = 0, elapsed = 0, bursts = 0;
    while (!(v->status[2] & 0x01) || sent < BYTES) {
        if (!(v->status[2] & 0x01) && sent >= BYTES) break;
        if (sent >= BYTES) break;
        unsigned n = sent == 0 ? 255 : 256;
        if (n > BYTES - sent) n = BYTES - sent;
        for (unsigned j = 0; j < n; j++) {
            v9938_write(v, 0x9B, src[sent++]);
            elapsed += 23 * 6; /* OTIR repeat interval used by C-BIOS */
            if (elapsed >= 357954) {
                /* Mirror the machine: advance to the actual CPU time at the
                 * frame boundary, then begin a fresh frame timeline. */
                v9938_set_frame_time(v, elapsed, 357954);
                elapsed -= 357954;
                v9938_frame_start(v);
            }
            v9938_set_frame_time(v, elapsed, 357954);
        }
        bursts++;
        if (bursts > 64) break;
    }
    CHECK(sent == BYTES, "C-BIOS HMMC stream length");
    CHECK(!(v->status[2] & 0x01), "C-BIOS HMMC completes");
    for (unsigned i = 0; i < BYTES; i++)
        CHECK(v->vram[31 * 128 + i] == src[i],
              "C-BIOS HMMC byte order/content");
    v9938_destroy(v);
    puts("PASS: C-BIOS HMMC 255/256-byte stream");
}

static void test_lmcm_tr_backpressure(void)
{
    V9938 *v = make_vdp();
    v->vram[0] = 0x21;
    reg(v, 17, 0x80 | 44);
    set_cmd(v, 0, 0, 0, 0, 2, 1, 0, 0);
    v->transferColorPending = 0;
    cmd(v, 0xA0); /* LMCM, two pixels */

    CHECK(!(v->status[2] & 0x80), "LMCM starts with TR clear");
    v9938_set_frame_time(v, 1000, 357954);
    CHECK(v->status[2] & 0x80, "LMCM raises TR for first pixel");
    CHECK(v->reg[44] == 0x02, "LMCM fetches first pixel");

    CHECK(v9938_read(v, 0x9B) == 0x02, "LMCM CPU read returns first pixel");
    CHECK(!(v->status[2] & 0x80), "LMCM read clears TR");

    v9938_set_frame_time(v, 1000 + 1000, 357954);
    CHECK(v->status[2] & 0x80, "LMCM re-raises TR for next pixel");
    CHECK(v->reg[44] == 0x01, "LMCM fetches second pixel");
    CHECK(v9938_read(v, 0x9B) == 0x01, "LMCM CPU read returns second pixel");
    CHECK(!(v->status[2] & 0x01), "LMCM clears CE after final pixel");
    v9938_destroy(v);
    puts("PASS: LMCM TR backpressure");
}

static unsigned copied_bytes_after_ticks(uint8_t sprite_reg)
{
    V9938 *v = make_vdp();
    reg(v, 1, 0x40); /* display active */
    reg(v, 8, sprite_reg);
    /* Put the beam on active line 35 before starting the command. */
    v9938_set_frame_time(v, 95524, 357954);
    for (unsigned i = 0; i < 16; i++)
        v->vram[i] = 0x11;
    set_cmd(v, 0, 0, 0, 10, 16, 1, 0, 0);
    cmd(v, 0xD0); /* HMMM, eight bytes */
    v9938_set_frame_time(v, 95524 + 1000, 357954);
    unsigned copied = 0;
    for (unsigned i = 0; i < 16; i++)
        if (v->vram[10 * 128 + i] == 0x11)
            copied++;
    v9938_destroy(v);
    return copied;
}

static void test_contention_changes_progress(void)
{
    unsigned no_sprites = copied_bytes_after_ticks(0x02);
    unsigned with_sprites = copied_bytes_after_ticks(0x00);
    CHECK(no_sprites > with_sprites,
          "sprite/display contention slows command execution");
    printf("PASS: contention (no sprites=%u, sprites=%u bytes)\n",
           no_sprites, with_sprites);
}

static void advance_ticks(V9938 *v, unsigned elapsed)
{
    v9938_set_frame_time(v, elapsed, 357954);
}

static void put_px(V9938 *v, unsigned x, unsigned y, uint8_t color)
{
    unsigned address = y * 128 + x / 2;
    unsigned shift = (x & 1) ? 0 : 4;
    v->vram[address] = (uint8_t)((v->vram[address] & ~(0x0F << shift)) |
                                 ((color & 0x0F) << shift));
}

static uint8_t get_px(const V9938 *v, unsigned x, unsigned y)
{
    unsigned address = y * 128 + x / 2;
    unsigned shift = (x & 1) ? 0 : 4;
    return (v->vram[address] >> shift) & 0x0F;
}

static void test_point_pset_timed(void)
{
    V9938 *v = make_vdp();
    put_px(v, 5, 3, 0xA);
    set_cmd(v, 5, 3, 0, 0, 0, 0, 0, 0);
    cmd(v, 0x40);
    CHECK(v->status[2] & 0x01, "POINT starts busy");
    advance_ticks(v, 1000000);
    CHECK(!(v->status[2] & 0x01), "POINT completes");
    CHECK(v->status[7] == 0x0A, "POINT returns S#7");
    CHECK(v->reg[44] == 0x0A, "POINT updates R#44");

    put_px(v, 5, 3, 0x0);
    set_cmd(v, 0, 0, 5, 3, 0, 0, 0xA, 0);
    cmd(v, 0x50);
    advance_ticks(v, 2000000);
    CHECK(get_px(v, 5, 3) == 0x0A, "PSET draws pixel");
    CHECK(!(v->status[2] & 0x01), "PSET completes");
    v9938_destroy(v);
    puts("PASS: POINT/PSET timed commands");
}

static void test_srch_timed(void)
{
    V9938 *v = make_vdp();
    put_px(v, 0, 0, 0x0);
    put_px(v, 1, 0, 0x1);
    set_cmd(v, 0, 0, 0, 0, 0, 0, 1, 0);
    cmd(v, 0x60);
    advance_ticks(v, 1000000);
    CHECK(!(v->status[2] & 0x01), "SRCH completes");
    CHECK(v->status[2] & 0x10, "SRCH sets BD on match");
    CHECK(v->status[8] == 1, "SRCH result X");
    v9938_destroy(v);
    puts("PASS: SRCH timed scan");
}

static void test_line_timed(void)
{
    V9938 *v = make_vdp();
    set_cmd(v, 0, 0, 0, 0, 3, 0, 1, 0);
    cmd(v, 0x70);
    advance_ticks(v, 1000000);
    CHECK(!(v->status[2] & 0x01), "LINE completes");
    CHECK(get_px(v, 0, 0) == 1 && get_px(v, 1, 0) == 1 &&
          get_px(v, 2, 0) == 1 && get_px(v, 3, 0) == 1,
          "LINE draws NX+1 dots");
    CHECK(get_px(v, 4, 0) == 0, "LINE stops after NX+1 dots");
    v9938_destroy(v);
    puts("PASS: LINE timed draw");
}

static void test_lmmv_lmmm_timed(void)
{
    V9938 *v = make_vdp();
    set_cmd(v, 0, 0, 0, 10, 4, 2, 1, 0);
    cmd(v, 0x80);
    advance_ticks(v, 1000000);
    CHECK(!(v->status[2] & 0x01), "LMMV completes");
    for (unsigned y = 10; y < 12; y++)
        for (unsigned x = 0; x < 4; x++)
            CHECK(get_px(v, x, y) == 1, "LMMV destination pixel");

    put_px(v, 0, 0, 1); put_px(v, 1, 0, 2);
    put_px(v, 2, 0, 3); put_px(v, 3, 0, 4);
    set_cmd(v, 0, 0, 0, 20, 4, 1, 0, 0);
    cmd(v, 0x90);
    advance_ticks(v, 2000000);
    CHECK(!(v->status[2] & 0x01), "LMMM completes");
    for (unsigned x = 0; x < 4; x++)
        CHECK(get_px(v, x, 20) == get_px(v, x, 0), "LMMM copied pixel");
    v9938_destroy(v);
    puts("PASS: LMMV/LMMM timed copies");
}

static void test_hmmv_ymmm_timed(void)
{
    V9938 *v = make_vdp();
    reg(v, 44, 0x11);
    set_cmd(v, 0, 0, 0, 0, 4, 1, 0x11, 0);
    cmd(v, 0xC0); /* HMMV: two packed bytes */
    advance_ticks(v, 1000000);
    CHECK(!(v->status[2] & 0x01), "HMMV completes");
    CHECK(v->vram[0] == 0x11 && v->vram[1] == 0x11, "HMMV bytes");

    for (unsigned i = 0; i < 8; i++)
        v->vram[5 * 128 + i] = 0x22;
    set_cmd(v, 0, 5, 0, 20, 0, 1, 0, 0);
    cmd(v, 0xE0); /* YMMM */
    advance_ticks(v, 2000000);
    CHECK(!(v->status[2] & 0x01), "YMMM completes");
    for (unsigned i = 0; i < 8; i++)
        CHECK(v->vram[20 * 128 + i] == 0x22, "YMMM copied line bytes");
    v9938_destroy(v);
    puts("PASS: HMMV/YMMM timed copies");
}

static void test_abort_timed(void)
{
    V9938 *v = make_vdp();
    set_cmd(v, 0, 0, 0, 10, 16, 2, 0, 0);
    cmd(v, 0xD0);
    advance_ticks(v, 2000);
    CHECK(v->status[2] & 0x01, "HMMM busy before abort");
    cmd(v, 0x00);
    CHECK(!(v->status[2] & 0x01), "CMD=0 aborts and clears CE");
    unsigned before = v->commandIndex;
    advance_ticks(v, 3000000);
    CHECK(v->commandIndex == before, "aborted command does not advance");
    v9938_destroy(v);
    puts("PASS: timed abort");
}

int main(void)
{
    test_hmmm_is_incremental();
    test_hmmc_tr_backpressure();
    test_hmmc_cbios_stream();
    test_lmcm_tr_backpressure();
    test_contention_changes_progress();
    test_point_pset_timed();
    test_srch_timed();
    test_line_timed();
    test_lmmv_lmmm_timed();
    test_hmmv_ymmm_timed();
    test_abort_timed();
    puts("vdp_incremental_command_test: all checks passed");
    return 0;
}
