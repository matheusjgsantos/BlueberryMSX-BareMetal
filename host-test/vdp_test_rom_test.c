/* Boot the generated VDP test cartridges through C-BIOS and verify the
 * rendered raster output. This covers both the detailed patterns and the
 * block-pattern variants used with the HD31 HDMI capture device. */
#include "msx.h"
#include "msx_cpu.h"
#include "v9938.h"
#include "R800.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BIOS_DIR "release/v1.0/BIOS/"
#define WHITE 0x00FFFFFFu
#define GREEN 0x0000FF00u
#define RED   0x00FF0000u
#define BLACK 0x00000000u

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
    load_file(machine, 3, 0, 0x0000, BIOS_DIR "cbios_sub.rom", 0x10000);
    load_file(machine, 1, 0, 0x4000, rom, 0x4000);
    machine->bus.write_io(machine->bus.ref, 0xA8, 0xC0);

    for (unsigned frame = 0; frame < 300; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);
    return machine;
}

static void check_rom(const char *path, int split, int block_pattern)
{
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;

    MSX_Machine *machine = boot_cartridge(path);
    R800 *cpu = (R800 *)machine->z80;
    V9938 *vdp = (V9938 *)machine->vdp;
    static uint32_t frame[V9938_MAX_DISPLAY_WIDTH * V9938_MAX_DISPLAY_LINES];

    unsigned width = v9938_display_width(vdp);
    unsigned height = v9938_render(vdp, frame, V9938_MAX_DISPLAY_WIDTH * 4);
    if (width != 256)
        fail(name, "unexpected display width", width);
    if (height != (split ? 212u : 192u))
        fail(name, "unexpected display height", height);
    if (cpu->regs.PC.W < 0x4000 || cpu->regs.PC.W >= 0x8000)
        fail(name, "CPU escaped the cartridge", cpu->regs.PC.W);

    const uint8_t expected_regs[] = {
        vdp->reg[0], vdp->reg[1], vdp->reg[2], vdp->reg[3], vdp->reg[4],
        vdp->reg[7], vdp->reg[9], vdp->reg[19], vdp->reg[23]
    };
    const uint8_t wanted_regs[] = {
        0x00, (uint8_t)(split ? 0x60 : 0x40), 0x06, 0x80, 0x00,
        0x00, (uint8_t)(split ? 0x80 : 0x00), (uint8_t)(split ? 100 : 0), 0x00
    };
    for (unsigned i = 0; i < sizeof wanted_regs; i++)
        if (expected_regs[i] != wanted_regs[i])
            fail(name, "unexpected VDP register", i);

    for (unsigned y = 0; y < height; y++) {
        for (unsigned x = 0; x < width; x++) {
            uint32_t pixel = frame[y * V9938_MAX_DISPLAY_WIDTH + x];
            uint32_t background = split && y >= 100 ? RED : GREEN;
            uint32_t expected;

            if (split && y >= 192)
                expected = BLACK;
            else if (block_pattern)
                expected = (((x / 8) + (y / 8)) & 1) == 0
                         ? BLACK : background;
            else {
                if (pixel != WHITE && pixel != background) {
                    fprintf(stderr, "%s: bad pixel at %u,%u: %08X\n",
                            name, x, y, pixel);
                    exit(1);
                }
                continue;
            }

            if (pixel != expected) {
                fprintf(stderr, "%s: pixel at %u,%u is %08X, expected %08X\n",
                        name, x, y, pixel, expected);
                exit(1);
            }
        }
    }

    printf("PASS: %s (%ux%u, %s)", name, width, height,
           block_pattern ? "block" : "detailed");
    if (split)
        puts(" with green rows 0-99 and red rows 100-191");
    else
        putchar('\n');
    msx_destroy(machine);
}

int main(void)
{
    check_rom("tools/hwlab/test-rom/VDP_LEGACY.ROM", 0, 0);
    check_rom("tools/hwlab/test-rom/VDP_BLOCKS.ROM", 0, 1);
    check_rom("tools/hwlab/test-rom/VDP_SPLIT.ROM", 1, 0);
    check_rom("tools/hwlab/test-rom/VDP_SPLIT_BLOCKS.ROM", 1, 1);
    puts("vdp_test_rom_test: all checks passed");
    return 0;
}
