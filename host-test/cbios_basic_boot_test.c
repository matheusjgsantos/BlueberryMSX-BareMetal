/* C-BIOS 0.38 boot test: clean-room BASIC must reach its prompt. */
#include "msx.h"
#include "R800.h"
#include "msx_disk.h"
#include "tms9918.h"
#include "v9938.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BIOS_DIR "bios/cbios-0.38/"
#define FRAMES 1800

static void load_rom(MSX_Machine *machine, int slot, int subslot,
                     unsigned offset, const char *name)
{
    char path[128];
    snprintf(path, sizeof path, "%s%s", BIOS_DIR, name);
    FILE *file = fopen(path, "rb");
    if (!file) {
        perror(path);
        exit(1);
    }
    uint8_t image[0x10000];
    size_t size = fread(image, 1, sizeof image, file);
    fclose(file);
    if (size == 0) {
        fprintf(stderr, "empty BIOS image: %s\n", path);
        exit(1);
    }
    msx_load_data(machine, slot, subslot, (UInt16)offset, image, (int)size);
}

static int contains(const uint8_t *data, size_t size, const char *text)
{
    size_t length = strlen(text);
    if (length == 0 || length > size) return 0;
    for (size_t i = 0; i + length <= size; i++)
        if (memcmp(data + i, text, length) == 0) return 1;
    return 0;
}

static int check_msx1(void)
{
    MSX_Machine *machine = msx_create();
    if (!machine) return 1;
    uint8_t zero = 0;
    msx_set_slot(machine, 3, 0, &zero, 0);
    memset(machine->slots[3].subslots[0].data, 0, SLOT_MAX_SIZE);
    load_rom(machine, 0, 0, 0x0000, "cbios_main_msx1.rom");
    load_rom(machine, 0, 0, 0x8000, "cbios_logo_msx1.rom");
    load_rom(machine, 3, 1, 0x4000, "cbios_disk.rom");
    if (!msx_disk_attach(machine, 3, 1, NULL, 0, 0)) return 1;
    machine->bus.write_io(machine->bus.ref, 0xA8, 0xC0);
    for (unsigned frame = 0; frame < FRAMES; frame++) {
        /* C-BIOS asks for the date on a fresh MSX1 boot; accept it. */
        if (frame == 600) msx_ppi_set_ec(machine, MSX_EC_RETURN, 1);
        if (frame == 610) msx_ppi_set_ec(machine, MSX_EC_RETURN, 0);
        msx_step_frame(machine, MSX_FRAME_TICKS);
    }

    TMS9918 *vdp = (TMS9918 *)machine->vdp;
    int ok = ((R800 *)machine->z80)->regs.PC.W != 0 &&
             contains(vdp->vram, 0x4000, "C-BIOS BASIC version 1.0") &&
             contains(vdp->vram, 0x4000, "Ok");
    if (!ok)
        fprintf(stderr, "MSX1 BASIC prompt not found (PC=%04X)\n",
                ((R800 *)machine->z80)->regs.PC.W);
    msx_destroy(machine);
    return ok ? 0 : 1;
}

static int check_msx2(void)
{
    MSX_Machine *machine = msx_create_profile(MSX_MACHINE_MSX2);
    if (!machine) return 1;
    uint8_t zero = 0;
    msx_set_slot(machine, 3, 2, &zero, 0);
    memset(machine->slots[3].subslots[2].data, 0, SLOT_MAX_SIZE);
    load_rom(machine, 0, 0, 0x0000, "cbios_main_msx2.rom");
    load_rom(machine, 0, 0, 0x8000, "cbios_logo_msx2.rom");
    load_rom(machine, 3, 0, 0x0000, "cbios_sub_msx2.rom");
    load_rom(machine, 3, 1, 0x4000, "cbios_disk.rom");
    if (!msx_disk_attach(machine, 3, 1, NULL, 0, 0)) return 1;
    machine->bus.write_io(machine->bus.ref, 0xA8, 0xC0);
    for (unsigned frame = 0; frame < FRAMES; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);

    V9938 *vdp = (V9938 *)machine->vdp;
    int ok = ((R800 *)machine->z80)->regs.PC.W != 0 &&
             contains(vdp->vram, 0x20000, "C-BIOS BASIC version 2.0") &&
             contains(vdp->vram, 0x20000, "Ok");
    if (!ok)
        fprintf(stderr, "MSX2 BASIC prompt not found (PC=%04X)\n",
                ((R800 *)machine->z80)->regs.PC.W);
    msx_destroy(machine);
    return ok ? 0 : 1;
}

static int check_msx2plus(void)
{
    /* The core models MSX2+ as the MSX2 machine plus the C-BIOS music ROM. */
    MSX_Machine *machine = msx_create_profile(MSX_MACHINE_MSX2);
    if (!machine) return 1;
    uint8_t zero = 0;
    msx_set_slot(machine, 3, 2, &zero, 0);
    memset(machine->slots[3].subslots[2].data, 0, SLOT_MAX_SIZE);
    load_rom(machine, 0, 0, 0x0000, "cbios_main_msx2+.rom");
    load_rom(machine, 0, 0, 0x8000, "cbios_logo_msx2+.rom");
    load_rom(machine, 3, 0, 0x0000, "cbios_sub_msx2+.rom");
    load_rom(machine, 3, 1, 0x4000, "cbios_music.rom");
    machine->bus.write_io(machine->bus.ref, 0xA8, 0xC0);
    for (unsigned frame = 0; frame < FRAMES; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);

    V9938 *vdp = (V9938 *)machine->vdp;
    int ok = ((R800 *)machine->z80)->regs.PC.W != 0 &&
             contains(vdp->vram, 0x20000, "C-BIOS BASIC version 3.0") &&
             contains(vdp->vram, 0x20000, "Ok");
    if (!ok)
        fprintf(stderr, "MSX2+ BASIC prompt not found (PC=%04X)\n",
                ((R800 *)machine->z80)->regs.PC.W);
    msx_destroy(machine);
    return ok ? 0 : 1;
}

int main(void)
{
    if (check_msx1() || check_msx2() || check_msx2plus()) return 1;
    puts("PASS: C-BIOS 0.38 BASIC prompt on MSX1, MSX2 and MSX2+");
    return 0;
}
