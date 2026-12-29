/* C-BIOS 0.38 + National/WD2793 boot integration tests. */
#include "msx.h"
#include "msx_disk.h"
#include "R800.h"
#include "v9938.h"
#include "tms9918.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BIOS_DIR "bios/cbios-0.38/"
#define FRAMES 1800
#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); \
} } while (0)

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
    CHECK(size != 0);
    msx_load_data(machine, slot, subslot, (UInt16)offset, image, (int)size);
}

static MSX_Machine *make_disk_machine(void)
{
    MSX_Machine *machine = msx_create_profile(MSX_MACHINE_MSX2);
    CHECK(machine != NULL);
    uint8_t zero = 0;
    msx_set_slot(machine, 3, 2, &zero, 0);
    memset(machine->slots[3].subslots[2].data, 0, SLOT_MAX_SIZE);
    load_rom(machine, 0, 0, 0x0000, "cbios_main_msx2.rom");
    load_rom(machine, 0, 0, 0x8000, "cbios_logo_msx2.rom");
    load_rom(machine, 3, 0, 0x0000, "cbios_sub_msx2.rom");
    load_rom(machine, 3, 1, 0x4000, "cbios_disk.rom");
    machine->bus.write_io(machine->bus.ref, 0xA8, 0xC0);
    return machine;
}

static MSX_Machine *make_msx1_disk_machine(void)
{
    MSX_Machine *machine = msx_create();
    CHECK(machine != NULL);
    uint8_t zero = 0;
    msx_set_slot(machine, 3, 0, &zero, 0);
    memset(machine->slots[3].subslots[0].data, 0, SLOT_MAX_SIZE);
    load_rom(machine, 0, 0, 0x0000, "cbios_main_msx1.rom");
    load_rom(machine, 0, 0, 0x8000, "cbios_logo_msx1.rom");
    load_rom(machine, 3, 1, 0x4000, "cbios_disk.rom");
    machine->bus.write_io(machine->bus.ref, 0xA8, 0xC0);
    return machine;
}

static void make_boot_disk(uint8_t *image)
{
    static const uint8_t marker[] = "DISK-BOOT-OK";
    /* Boot code is entered by C-BIOS at BOOT_LOAD + 0x1E. It copies a marker
     * from the end of the boot sector to C200, then stops in a tight loop. */
    static const uint8_t code[] = {
        0x21, 0xE0, 0xC1,             /* ld hl,0xC1E0 (offset 480) */
        0x11, 0x00, 0xC2,             /* ld de,0xC200 */
        0x01, 0x0C, 0x00,             /* ld bc,12 */
        0xED, 0xB0,                   /* ldir */
        0x18, 0xFE                    /* jr $ */
    };
    memset(image, 0, 720 * 1024);
    image[0] = 0xEB;                  /* C-BIOS boot-sector signature */
    image[1] = 0x1C;
    image[2] = 0x90;
    image[11] = 0x00; image[12] = 0x02; /* 512 bytes/sector */
    image[13] = 2;                      /* sectors/cluster */
    image[14] = 1; image[15] = 0;       /* reserved */
    image[16] = 2;                      /* FAT copies */
    image[17] = 112; image[18] = 0;     /* root entries */
    image[19] = 0xA0; image[20] = 0x05; /* 1440 sectors */
    image[21] = 0xF9;                   /* media */
    image[22] = 3; image[23] = 0;       /* sectors/FAT */
    image[24] = 9; image[25] = 0;       /* sectors/track */
    image[26] = 2; image[27] = 0;       /* sides */
    image[510] = 0x55;
    image[511] = 0xAA;
    memcpy(image + 0x1E, code, sizeof code);
    memcpy(image + 480, marker, sizeof marker - 1);
}

static int contains(const uint8_t *data, size_t size, const char *text)
{
    size_t length = strlen(text);
    for (size_t i = 0; i + length <= size; i++)
        if (memcmp(data + i, text, length) == 0) return 1;
    return 0;
}

static void test_bootable_disk(void)
{
    MSX_Machine *machine = make_disk_machine();
    uint8_t image[720 * 1024];
    make_boot_disk(image);
    CHECK(msx_disk_attach(machine, 3, 1, image, sizeof image, 1));
    for (unsigned frame = 0; frame < FRAMES; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);

    CHECK(((R800 *)machine->z80)->regs.PC.W >= 0xC000);
    CHECK(memcmp(machine->slots[3].subslots[2].data + 0xC200,
                 "DISK-BOOT-OK", 12) == 0);
    CHECK(!msx_disk_dirty(machine));
    msx_destroy(machine);
}

static void test_no_media_returns_to_basic(void)
{
    MSX_Machine *machine = make_disk_machine();
    CHECK(msx_disk_attach(machine, 3, 1, NULL, 0, 0));
    for (unsigned frame = 0; frame < FRAMES; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);

    V9938 *vdp = (V9938 *)machine->vdp;
    CHECK(contains(vdp->vram, 0x20000, "C-BIOS BASIC version 2.0"));
    CHECK(contains(vdp->vram, 0x20000, "Disk BASIC version 1.0"));
    CHECK(contains(vdp->vram, 0x20000, "Ok"));
    msx_destroy(machine);
}

static void test_msx1_bootable_disk(void)
{
    MSX_Machine *machine = make_msx1_disk_machine();
    uint8_t image[720 * 1024];
    make_boot_disk(image);
    CHECK(msx_disk_attach(machine, 3, 1, image, sizeof image, 1));
    for (unsigned frame = 0; frame < FRAMES; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);

    CHECK(((R800 *)machine->z80)->regs.PC.W == 0xC029);
    CHECK(memcmp(machine->slots[3].subslots[0].data + 0xC200,
                 "DISK-BOOT-OK", 12) == 0);
    CHECK(!msx_disk_dirty(machine));
    msx_destroy(machine);
}

static void test_msx1_no_media_reaches_firmware(void)
{
    MSX_Machine *machine = make_msx1_disk_machine();
    CHECK(msx_disk_attach(machine, 3, 1, NULL, 0, 0));
    for (unsigned frame = 0; frame < FRAMES; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);

    TMS9918 *vdp = (TMS9918 *)machine->vdp;
    CHECK(contains(vdp->vram, 0x4000, "Enter date") ||
          contains(vdp->vram, 0x4000, "C-BIOS BASIC version 1.0"));
    msx_destroy(machine);
}

static void test_cbios_writeback(void)
{
    MSX_Machine *machine = make_disk_machine();
    uint8_t image[720 * 1024];
    FILE *file = fopen("test-images/2026-12-28-cbios-0.38/WRTEST.DSK", "rb");
    if (!file) {
        perror("WRTEST.DSK");
        exit(1);
    }
    CHECK(fread(image, 1, sizeof image, file) == sizeof image);
    fclose(file);

    CHECK(msx_disk_attach(machine, 3, 1, image, sizeof image, 1));
    for (unsigned frame = 0; frame < FRAMES; frame++)
        msx_step_frame(machine, MSX_FRAME_TICKS);

    CHECK(msx_disk_dirty(machine));
    const uint8_t *out = msx_disk_image(machine);
    CHECK(out != NULL);
    for (unsigned i = 0; i < 512; i++) CHECK(out[512 + i] == (uint8_t)i);
    CHECK(machine->slots[3].subslots[2].data[0xC210] == 0x57);
    msx_destroy(machine);
}

int main(void)
{
    test_bootable_disk();
    test_no_media_returns_to_basic();
    test_msx1_bootable_disk();
    test_msx1_no_media_reaches_firmware();
    test_cbios_writeback();
    puts("PASS: C-BIOS 0.38 disk boot and no-media fallback (MSX1 + MSX2)");
    return 0;
}
