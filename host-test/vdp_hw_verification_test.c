/* Host checks for the sprite-mode-2 and command-engine hardware cartridges. */
#include "msx.h"
#include "msx_cpu.h"
#include "v9938.h"
#include "R800.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BIOS_DIR "bios/cbios-0.37/"
#define BLACK 0x000000u
#define RED   0xFF0000u
#define GREEN 0x00FF00u
#define BLUE  0x0000FFu
#define YELLOW 0xFFFF00u
#define MAGENTA 0xFF00FFu
#define CYAN 0x00FFFFu
#define WHITE 0xFFFFFFu

static void fail(const char *rom, const char *what, unsigned value)
{
    fprintf(stderr, "%s: %s (0x%X)\n", rom, what, value);
    exit(1);
}

static void load_file(MSX_Machine *machine, int slot, int subslot,
                      unsigned offset, const char *path, size_t capacity)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        perror(path);
        exit(1);
    }
    uint8_t *data = malloc(capacity);
    if (!data) {
        fprintf(stderr, "out of memory loading %s\n", path);
        exit(1);
    }
    size_t size = fread(data, 1, capacity, file);
    int read_error = ferror(file);
    fclose(file);
    if (size == 0 || read_error) {
        fprintf(stderr, "failed to read %s\n", path);
        exit(1);
    }
    msx_load_data(machine, slot, subslot, (UInt16)offset, data, (int)size);
    free(data);
}

static MSX_Machine *boot_cartridge(const char *rom)
{
    MSX_Machine *machine = msx_create_profile(MSX_MACHINE_MSX2);
    if (!machine) {
        fprintf(stderr, "failed to create MSX2 machine\n");
        exit(1);
    }

    uint8_t zero = 0;
    msx_set_slot(machine, 3, 2, &zero, 0);
    memset(machine->slots[3].subslots[2].data, 0, SLOT_MAX_SIZE);
    load_file(machine, 0, 0, 0x0000, BIOS_DIR "cbios_main_msx2.rom", 0x10000);
    load_file(machine, 0, 0, 0x8000, BIOS_DIR "cbios_logo_msx2.rom", 0x10000);
    load_file(machine, 3, 0, 0x0000, BIOS_DIR "cbios_sub_msx2.rom", 0x10000);
    load_file(machine, 1, 0, 0x4000, rom, 0x4000);
    machine->bus.write_io(machine->bus.ref, 0xA8, 0xC0);

    for (unsigned frame = 0; frame < 300; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);
    return machine;
}

static uint8_t ram_byte(MSX_Machine *machine, unsigned address)
{
    return machine->bus.read_mem(machine->bus.ref, (UInt16)address);
}

static uint32_t palette_rgb(const V9938 *vdp, unsigned index)
{
    const uint8_t *p = vdp->palette[index & 15];
    return ((uint32_t)(p[0] * 255 / 7) << 16) |
           ((uint32_t)(p[1] * 255 / 7) << 8) |
           (uint32_t)(p[2] * 255 / 7);
}

static uint32_t pixel(const uint32_t *frame, unsigned x, unsigned y)
{
    return frame[y * V9938_MAX_DISPLAY_WIDTH + x] & 0xFFFFFFu;
}

static void expect_pixel(const char *rom, const uint32_t *frame,
                         unsigned x, unsigned y, uint32_t expected)
{
    uint32_t actual = pixel(frame, x, y);
    if (actual != expected) {
        fprintf(stderr, "%s: pixel %u,%u got %06X expected %06X\n",
                rom, x, y, actual, expected);
        fail(rom, "pixel mismatch", (y << 16) | x);
    }
}

static void check_sprite(void)
{
    const char *rom = "tools/hwlab/test-rom/VDP_SPRITE.ROM";
    MSX_Machine *machine = boot_cartridge(rom);
    V9938 *vdp = (V9938 *)machine->vdp;
    static uint32_t frame[V9938_MAX_DISPLAY_WIDTH * V9938_MAX_DISPLAY_LINES];

    if (ram_byte(machine, 0xC100) != 0xA5)
        fail(rom, "completion marker", ram_byte(machine, 0xC100));
    if ((ram_byte(machine, 0xC101) & 0x60) != 0x60)
        fail(rom, "collision/overflow status", ram_byte(machine, 0xC101));
    if (v9938_display_width(vdp) != 256)
        fail(rom, "display width", v9938_display_width(vdp));
    unsigned height = v9938_render(vdp, frame, V9938_MAX_DISPLAY_WIDTH * 4);
    if (height != 212)
        fail(rom, "display height", height);

    expect_pixel(rom, frame, 0, 0, BLACK);
    expect_pixel(rom, frame, 32, 121, RED);
    expect_pixel(rom, frame, 33, 121, RED);
    expect_pixel(rom, frame, 71, 121, BLUE);
    expect_pixel(rom, frame, 80, 121, YELLOW);
    expect_pixel(rom, frame, 96, 121, MAGENTA);
    expect_pixel(rom, frame, 112, 121, CYAN);
    expect_pixel(rom, frame, 128, 121, WHITE);
    expect_pixel(rom, frame, 144, 121, RED);
    /* Sprites 8 and 9 are beyond the eight-sprite line limit. */
    expect_pixel(rom, frame, 160, 121, BLACK);
    expect_pixel(rom, frame, 176, 121, BLACK);
    puts("PASS: VDP_SPRITE mode-2 patterns, colours, collision and overflow");
    msx_destroy(machine);
}

static void check_cmd_blit(void)
{
    const char *rom = "tools/hwlab/test-rom/VDP_CMD_BLIT.ROM";
    MSX_Machine *machine = boot_cartridge(rom);
    V9938 *vdp = (V9938 *)machine->vdp;
    static uint32_t frame[V9938_MAX_DISPLAY_WIDTH * V9938_MAX_DISPLAY_LINES];

    if (ram_byte(machine, 0xC100) != 0xA5)
        fail(rom, "completion marker", ram_byte(machine, 0xC100));
    if (!(ram_byte(machine, 0xC200) & 0x10))
        fail(rom, "SRCH border flag", ram_byte(machine, 0xC200));
    if (ram_byte(machine, 0xC201) != 0x01 || ram_byte(machine, 0xC202) != 0xFE)
        fail(rom, "SRCH result", (ram_byte(machine, 0xC201) << 8) |
                                 ram_byte(machine, 0xC202));
    if (ram_byte(machine, 0xC203) != 0x02)
        fail(rom, "POINT result", ram_byte(machine, 0xC203));
    if ((ram_byte(machine, 0xC204) | (ram_byte(machine, 0xC205) << 8)) != 0x019E)
        fail(rom, "HMMM CE polling count",
             ram_byte(machine, 0xC204) | (ram_byte(machine, 0xC205) << 8));

    unsigned height = v9938_render(vdp, frame, V9938_MAX_DISPLAY_WIDTH * 4);
    if (height != 212)
        fail(rom, "display height", height);

    expect_pixel(rom, frame, 0, 32, palette_rgb(vdp, 2));
    expect_pixel(rom, frame, 31, 47, palette_rgb(vdp, 2));
    expect_pixel(rom, frame, 32, 32, palette_rgb(vdp, 4));
    expect_pixel(rom, frame, 33, 32, palette_rgb(vdp, 5));
    expect_pixel(rom, frame, 0, 64, palette_rgb(vdp, 1));
    expect_pixel(rom, frame, 1, 64, palette_rgb(vdp, 2));
    expect_pixel(rom, frame, 31, 64, palette_rgb(vdp, 2));
    expect_pixel(rom, frame, 32, 64, palette_rgb(vdp, 3));
    expect_pixel(rom, frame, 33, 64, palette_rgb(vdp, 4));
    expect_pixel(rom, frame, 0, 96, palette_rgb(vdp, 1));
    expect_pixel(rom, frame, 32, 96, palette_rgb(vdp, 3));
    expect_pixel(rom, frame, 64, 32, palette_rgb(vdp, 7));
    expect_pixel(rom, frame, 64, 64, palette_rgb(vdp, 7));
    expect_pixel(rom, frame, 95, 79, palette_rgb(vdp, 7));
    puts("PASS: VDP_CMD_BLIT LMMV/HMMV/LMMM/HMMM/YMMM/PSET/LINE/SRCH/POINT");
    msx_destroy(machine);
}

static void check_cmd_cpu(void)
{
    const char *rom = "tools/hwlab/test-rom/VDP_CMD_CPU.ROM";
    MSX_Machine *machine = boot_cartridge(rom);
    V9938 *vdp = (V9938 *)machine->vdp;
    static uint32_t frame[V9938_MAX_DISPLAY_WIDTH * V9938_MAX_DISPLAY_LINES];

    if (ram_byte(machine, 0xC100) != 0xA5)
        fail(rom, "completion marker", ram_byte(machine, 0xC100));
    for (unsigned i = 0; i < 4; i++)
        if (ram_byte(machine, 0xC220 + i) != i + 1)
            fail(rom, "LMMC readback", ram_byte(machine, 0xC220 + i));
    for (unsigned i = 0; i < 8; i++)
        if (ram_byte(machine, 0xC230 + i) != i + 1)
            fail(rom, "HMMC readback", ram_byte(machine, 0xC230 + i));

    unsigned height = v9938_render(vdp, frame, V9938_MAX_DISPLAY_WIDTH * 4);
    if (height != 212)
        fail(rom, "display height", height);

    for (unsigned i = 0; i < 4; i++)
        expect_pixel(rom, frame, i, 128, palette_rgb(vdp, i + 1));
    for (unsigned i = 0; i < 8; i++)
        expect_pixel(rom, frame, 32 + i, 128, palette_rgb(vdp, i + 1));
    puts("PASS: VDP_CMD_CPU LMMC/HMMC/LMCM with TR backpressure");
    msx_destroy(machine);
}


static void check_reg_split(void)
{
    const char *rom = "tools/hwlab/test-rom/VDP_REG_SPLIT.ROM";
    MSX_Machine *machine = boot_cartridge(rom);
    V9938 *vdp = (V9938 *)machine->vdp;
    static uint32_t frame[V9938_MAX_DISPLAY_WIDTH * V9938_MAX_DISPLAY_LINES];

    unsigned height = v9938_render(vdp, frame, V9938_MAX_DISPLAY_WIDTH * 4);
    if (height != 212)
        fail(rom, "display height", height);

    /* Register splits at active rows 48, 96 and 144. */
    if (vdp->lineState[32].r0 != 0x06 || vdp->lineState[32].r8 != 0x00 ||
        vdp->lineState[32].r5 != 0x0F)
        fail(rom, "top band registers", vdp->lineState[32].r0);
    if (vdp->lineState[80].r8 != 0x20 || vdp->lineState[80].r5 != 0x1F)
        fail(rom, "middle band registers",
             (vdp->lineState[80].r8 << 8) | vdp->lineState[80].r5);
    if (vdp->lineState[128].r1 != 0x00)
        fail(rom, "blank band registers", vdp->lineState[128].r1);
    if (vdp->lineState[176].r0 != 0x00 || vdp->lineState[176].r2 != 0x06 ||
        vdp->lineState[177].r8 != 0x02)
        fail(rom, "SCREEN 4 band registers", vdp->lineState[177].r8);

    /* Top band: colour 0 is transparent (backdrop blue), colour 1 is red,
     * and the colour-zero sprite at x=64 is transparent over red. */
    expect_pixel(rom, frame, 0, 0, RED);
    expect_pixel(rom, frame, 128, 0, BLUE);
    expect_pixel(rom, frame, 64, 33, RED);

    /* Middle band: TP=1 makes colour 0 solid palette 0 (black), the
     * mid-frame palette write turns colour 1 green, and the alternate
     * sprite table supplies a green colour-2 sprite. */
    expect_pixel(rom, frame, 0, 60, GREEN);
    expect_pixel(rom, frame, 128, 60, BLACK);
    expect_pixel(rom, frame, 64, 81, GREEN);

    /* Blank band: R#1 forces backdrop everywhere. */
    expect_pixel(rom, frame, 0, 100, BLUE);
    expect_pixel(rom, frame, 128, 100, BLUE);
    expect_pixel(rom, frame, 0, 140, BLUE);
    expect_pixel(rom, frame, 64, 140, BLUE);

    /* Bottom band: SCREEN 4 tile page, white foreground. */
    expect_pixel(rom, frame, 0, 160, WHITE);
    expect_pixel(rom, frame, 255, 211, WHITE);

    puts("PASS: VDP_REG_SPLIT R#1/R#8/palette/sprite-table/mode splits");
    msx_destroy(machine);
}

int main(void)
{
    check_sprite();
    check_cmd_blit();
    check_cmd_cpu();
    check_reg_split();
    puts("vdp_hw_verification_test: all checks passed");
    return 0;
}
