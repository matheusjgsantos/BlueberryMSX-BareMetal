/* WD2793/National memory-mapped register and sector transfer tests. */
#include "msx.h"
#include "msx_disk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); \
} } while (0)

#define ST_BUSY 0x01
#define ST_DRQ  0x02
#define ST_RNF  0x10
#define ST_WP   0x40

static uint8_t read_mem(MSX_Machine *m, unsigned addr)
{
    return m->bus.read_mem(m->bus.ref, (UInt16)addr);
}

static void write_mem(MSX_Machine *m, unsigned addr, uint8_t value)
{
    m->bus.write_mem(m->bus.ref, (UInt16)addr, value);
}

static void select_page1_slot3(MSX_Machine *m)
{
    m->bus.write_io(m->bus.ref, 0xA8, 0xCC);
    m->bus.write_mem(m->bus.ref, 0xFFFF, 0x04);
    m->bus.write_io(m->bus.ref, 0xA8, 0x0C);
    CHECK(m->activeSlot[1] == 3);
    CHECK(m->subslotReg[3] == 0x04);
}

static uint8_t poll_status(MSX_Machine *m, uint8_t mask, uint8_t value)
{
    uint8_t status = 0;
    for (unsigned i = 0; i < 1000; i++) {
        status = read_mem(m, 0x7FB8);
        if ((status & mask) == value) return status;
    }
    return status;
}

int main(void)
{
    MSX_Machine *m = msx_create_profile(MSX_MACHINE_MSX2);
    CHECK(m != NULL);

    uint8_t diskRom[0x4000];
    for (unsigned i = 0; i < sizeof diskRom; i++) diskRom[i] = (uint8_t)(i ^ 0x5A);
    msx_load_data(m, 3, 1, 0x4000, diskRom, sizeof diskRom);

    uint8_t image[720 * 1024];
    memset(image, 0, sizeof image);
    /* Standard 720 KiB BPB: 512 bytes/sector, 9 sectors/track, 2 sides. */
    image[11] = 0x00; image[12] = 0x02;
    image[13] = 2;
    image[19] = 0xA0; image[20] = 0x05; /* 1440 sectors */
    image[24] = 9; image[25] = 0;
    image[26] = 2; image[27] = 0;
    for (unsigned i = 0; i < 512; i++) image[18 * 512 + i] = (uint8_t)(i + 1);
    CHECK(msx_disk_attach(m, 3, 1, image, sizeof image, 1));

    select_page1_slot3(m);
    CHECK(read_mem(m, 0x4000) == diskRom[0]);
    CHECK(read_mem(m, 0x7F00) == diskRom[0x3F00]);

    /* Drive A, motor on, side 0. */
    write_mem(m, 0x7FBC, 0x09);
    write_mem(m, 0x7FB8, 0x0C); /* restore */
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);
    CHECK(read_mem(m, 0x7FB9) == 0);

    write_mem(m, 0x7FBB, 5);
    write_mem(m, 0x7FB8, 0x1C); /* seek track 5 */
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);
    CHECK(read_mem(m, 0x7FB9) == 5);

    /* Read physical track 1, side 0, sector 1 (LBA 9). */
    write_mem(m, 0x7FB9, 1);
    write_mem(m, 0x7FBA, 1);
    write_mem(m, 0x7FB8, 0x80);
    CHECK((poll_status(m, ST_DRQ, ST_DRQ) & ST_DRQ) != 0);
    for (unsigned i = 0; i < 512; i++)
        CHECK(read_mem(m, 0x7FBB) == (uint8_t)(i + 1));
    CHECK((read_mem(m, 0x7FBC) & 0x80) != 0); /* INTRQ latched */
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);

    /* Write a new sector 2 and verify both dirty state and image contents. */
    write_mem(m, 0x7FBA, 2);
    write_mem(m, 0x7FB8, 0xA0);
    CHECK((poll_status(m, ST_DRQ, ST_DRQ) & ST_DRQ) != 0);
    for (unsigned i = 0; i < 512; i++) write_mem(m, 0x7FBB, (uint8_t)(0xF0 ^ i));
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);
    CHECK(msx_disk_dirty(m));
    CHECK(msx_disk_image_size(m) == sizeof image);
    const uint8_t *out = msx_disk_image(m);
    CHECK(out != NULL);
    for (unsigned i = 0; i < 512; i++) CHECK(out[19 * 512 + i] == (uint8_t)(0xF0 ^ i));
    msx_disk_mark_clean(m);
    CHECK(!msx_disk_dirty(m));

    /* A missing record reports RNF and never hangs the polling loop. */
    write_mem(m, 0x7FBA, 40);
    write_mem(m, 0x7FB8, 0x80);
    CHECK((poll_status(m, ST_BUSY, 0) & ST_RNF) != 0);

    msx_disk_detach(m);
    CHECK(!msx_disk_present(m));

    /* A read-only image reports write-protect on a write command. */
    CHECK(msx_disk_attach(m, 3, 1, image, sizeof image, 0));
    select_page1_slot3(m);
    write_mem(m, 0x7FBC, 0x09);
    write_mem(m, 0x7FBA, 1);
    write_mem(m, 0x7FB8, 0xA0);
    CHECK((poll_status(m, ST_BUSY, 0) & ST_WP) != 0);

    msx_destroy(m);
    puts("PASS: National WD2793 registers, sector read/write and errors");
    return 0;
}