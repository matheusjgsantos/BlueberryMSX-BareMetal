/* Boot the advanced VDP hardware-test cartridges and verify their state. */
#include "msx.h"
#include "msx_cpu.h"
#include "v9938.h"
#include "R800.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BIOS_DIR "bios/cbios-0.37/"
#define GREEN 0x0000FF00u
#define RED   0x00FF0000u
#define WHITE 0x00FFFFFFu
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
    load_file(machine, 3, 0, 0x0000, BIOS_DIR "cbios_sub_msx2.rom", 0x10000);
    load_file(machine, 1, 0, 0x4000, rom, 0x4000);
    machine->bus.write_io(machine->bus.ref, 0xA8, 0xC0);

    for (unsigned frame = 0; frame < 300; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);
    return machine;
}

static uint32_t palette_rgb(const V9938 *vdp, unsigned index)
{
    const uint8_t *p = vdp->palette[index & 15];
    return ((uint32_t)(p[0] * 255 / 7) << 16) |
           ((uint32_t)(p[1] * 255 / 7) << 8) |
           (uint32_t)(p[2] * 255 / 7);
}

static uint8_t ram_byte(MSX_Machine *machine, unsigned address)
{
    return machine->bus.read_mem(machine->bus.ref, (UInt16)address);
}

static void check_512(void)
{
    const char *rom = "tools/hwlab/test-rom/VDP_512.ROM";
    MSX_Machine *machine = boot_cartridge(rom);
    V9938 *vdp = (V9938 *)machine->vdp;
    static uint32_t frame[V9938_MAX_DISPLAY_WIDTH * V9938_MAX_DISPLAY_LINES];

    if (ram_byte(machine, 0xC100) != 0xA5)
        fail(rom, "completion marker", ram_byte(machine, 0xC100));
    if (v9938_display_width(vdp) != 512)
        fail(rom, "display width", v9938_display_width(vdp));
    unsigned height = v9938_render(vdp, frame, V9938_MAX_DISPLAY_WIDTH * 4);
    if (height != 212)
        fail(rom, "display height", height);

    for (unsigned y = 0; y < 212; y++) {
        for (unsigned x = 0; x < 512; x++) {
            unsigned index = (x / 64) & 3;
            uint32_t expected = palette_rgb(vdp, index);
            uint32_t pixel = frame[y * V9938_MAX_DISPLAY_WIDTH + x];
            if (pixel != expected){
                fprintf(stderr, "512 mismatch x=%u y=%u got=%08X expected=%08X idx=%u\n",
                        x, y, pixel, expected, index);
                fail(rom, "band pixel mismatch", (y << 16) | x);
            }
        }
    }
    puts("PASS: VDP_512 native 512-dot bands and marker");
    msx_destroy(machine);
}

static void check_command(void)
{
    const char *rom = "tools/hwlab/test-rom/VDP_COMMAND.ROM";
    MSX_Machine *machine = boot_cartridge(rom);
    V9938 *vdp = (V9938 *)machine->vdp;
    static uint32_t frame[V9938_MAX_DISPLAY_WIDTH * V9938_MAX_DISPLAY_LINES];

    if (ram_byte(machine, 0xC100) != 0xA5)
        fail(rom, "completion marker", ram_byte(machine, 0xC100));
    if (v9938_display_width(vdp) != 256)
        fail(rom, "display width", v9938_display_width(vdp));
    unsigned height = v9938_render(vdp, frame, V9938_MAX_DISPLAY_WIDTH * 4);
    if (height != 192)
        fail(rom, "display height", height);

    for (unsigned y = 0; y < 192; y++) {
        for (unsigned x = 0; x < 256; x++) {
            int in_src = x < 32 && y >= 20 && y < 36;
            int in_dst = x < 32 && y >= 50 && y < 66;
            uint32_t expected = (in_src || in_dst) ? GREEN : BLACK;
            uint32_t pixel = frame[y * V9938_MAX_DISPLAY_WIDTH + x];
            if (pixel != expected)
                fail(rom, "command copy pixel mismatch", (y << 16) | x);
        }
    }
    puts("PASS: VDP_COMMAND HMMM copy and completion marker");
    msx_destroy(machine);
}

static void check_interlace(void)
{
    const char *rom = "tools/hwlab/test-rom/VDP_INTERLACE.ROM";
    MSX_Machine *machine = boot_cartridge(rom);
    V9938 *vdp = (V9938 *)machine->vdp;
    static uint32_t frame[V9938_MAX_DISPLAY_WIDTH * V9938_MAX_DISPLAY_LINES];

    if (!v9938_interlaced(vdp))
        fail(rom, "interlace not enabled", vdp->reg[9]);
    /* The interlace pattern fills two 27 KiB pages through the VDP port.
     * Give the CPU-driven upload enough emulated frames to finish before
     * checking the field markers. */
    for (unsigned i = 0; i < 1500; i++)
        msx_step_frame(machine, MSX_FRAME_TICKS);
    if (ram_byte(machine, 0xC100) != 0x01 || ram_byte(machine, 0xC101) != 0x01)
        fail(rom, "field markers", (ram_byte(machine, 0xC100) << 8) |
                                  ram_byte(machine, 0xC101));
    if (ram_byte(machine, 0xC103) < 2)
        fail(rom, "field transition count", ram_byte(machine, 0xC103));

    for (unsigned field = 0; field < 2; field++) {
        msx_step_frame(machine, MSX_FRAME_TICKS);
        int odd = v9938_field_odd(vdp);
        unsigned height = v9938_render(vdp, frame, V9938_MAX_DISPLAY_WIDTH * 4);
        if (height != 212)
            fail(rom, "display height", height);
        uint32_t expected = odd ? RED : GREEN;
        for (unsigned y = 0; y < 212; y++) {
            for (unsigned x = 0; x < 256; x++) {
                uint32_t pixel = frame[y * V9938_MAX_DISPLAY_WIDTH + x];
                if (pixel != expected)
                    fail(rom, "interlace page pixel mismatch", (y << 16) | x);
            }
        }
    }
    puts("PASS: VDP_INTERLACE field toggle, page selection and markers");
    msx_destroy(machine);
}

int main(void)
{
    check_512();
    check_command();
    check_interlace();
    puts("vdp_advanced_test_rom_test: all checks passed");
    return 0;
}
