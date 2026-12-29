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
#define ST_LOST 0x04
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

static void advance_time(MSX_Machine *m, unsigned *now, unsigned target)
{
    *now = target;
    msx_disk_set_frame_time(m, *now, MSX_FRAME_TICKS);
}

static uint8_t wait_busy_clear(MSX_Machine *m, unsigned *now)
{
    uint8_t status = 0;
    for (unsigned i = 0; i < 4000; i++) {
        status = read_mem(m, 0x7FB8);
        if (!(status & ST_BUSY)) return status;
        advance_time(m, now, *now + 1000);
    }
    return status;
}

static uint8_t wait_drq(MSX_Machine *m, unsigned *now)
{
    uint8_t status = 0;
    for (unsigned i = 0; i < 20000; i++) {
        status = read_mem(m, 0x7FB8);
        if (status & ST_DRQ) return status;
        advance_time(m, now, *now + 25);
    }
    return status;
}

static void build_test_format(uint8_t *raw, unsigned track)
{
    unsigned pos = 0;
    memset(raw, 0x4E, 6250);
#define PUT(v) do { if (pos < 6250) raw[pos++] = (uint8_t)(v); } while (0)
#define FILL(n, v) do { for (unsigned k = 0; k < (n); k++) PUT(v); } while (0)
    FILL(80, 0x4E); FILL(12, 0x00); FILL(3, 0xC2); PUT(0xFC); FILL(50, 0x4E);
    for (unsigned sector = 1; sector <= 9; sector++) {
        FILL(12, 0x00);
        FILL(3, 0xA1); PUT(0xFE);
        PUT(track); PUT(0); PUT(sector); PUT(2);
        PUT(0); PUT(0); /* CRC placeholder */
        FILL(22, 0x4E);
        FILL(12, 0x00);
        FILL(3, 0xA1); PUT(0xFB);
        for (unsigned i = 0; i < 512; i++) PUT((sector * 17 + i) & 0x7F);
        PUT(0); PUT(0); /* CRC placeholder */
        FILL(84, 0x4E);
    }
#undef FILL
#undef PUT
}

int main(void)
{
    MSX_Machine *m = msx_create_profile(MSX_MACHINE_MSX2);
    CHECK(m != NULL);
    msx_disk_set_timing_mode(m, 0);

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

    /* Drive B is independent media and survives later drive-A attachment. */
    static uint8_t imageB[720 * 1024];
    memset(imageB, 0, sizeof imageB);
    imageB[11] = 0x00; imageB[12] = 0x02;
    imageB[13] = 2;
    imageB[19] = 0xA0; imageB[20] = 0x05;
    imageB[24] = 9; imageB[25] = 0;
    imageB[26] = 2; imageB[27] = 0;
    for (unsigned i = 0; i < 512; i++) imageB[18 * 512 + i] = (uint8_t)(0x80 ^ i);
    CHECK(msx_disk_attach_drive(m, 1, 3, 1, imageB, sizeof imageB, 1));
    CHECK(msx_disk_image_size_drive(m, 0) == sizeof image);
    CHECK(msx_disk_image_size_drive(m, 1) == sizeof imageB);
    CHECK(msx_disk_image_drive(m, 1)[18 * 512] == 0x80);

    /* Drive B, motor on, side 0; seek track 1 and read its first sector. */
    write_mem(m, 0x7FBC, 0x0A);
    write_mem(m, 0x7FBB, 1);
    write_mem(m, 0x7FB8, 0x1C); /* seek track 1 */
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);
    write_mem(m, 0x7FBA, 1);
    write_mem(m, 0x7FB8, 0x80);
    CHECK((poll_status(m, ST_DRQ, ST_DRQ) & ST_DRQ) != 0);
    for (unsigned i = 0; i < 512; i++)
        CHECK(read_mem(m, 0x7FBB) == (uint8_t)(0x80 ^ i));
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);

    /* Selecting A again still reads A's original media. */
    write_mem(m, 0x7FBC, 0x09);
    write_mem(m, 0x7FBB, 1);
    write_mem(m, 0x7FB8, 0x1C);
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);
    write_mem(m, 0x7FBA, 1);
    write_mem(m, 0x7FB8, 0x80);
    CHECK((poll_status(m, ST_DRQ, ST_DRQ) & ST_DRQ) != 0);
    for (unsigned i = 0; i < 512; i++)
        CHECK(read_mem(m, 0x7FBB) == (uint8_t)(i + 1));
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);

    /* A B: write sets only B's dirty flag and updates B's image. */
    write_mem(m, 0x7FBC, 0x0A);
    write_mem(m, 0x7FBA, 2);
    write_mem(m, 0x7FB8, 0xA0);
    CHECK((poll_status(m, ST_DRQ, ST_DRQ) & ST_DRQ) != 0);
    for (unsigned i = 0; i < 512; i++) write_mem(m, 0x7FBB, (uint8_t)(0x55 ^ i));
    CHECK((poll_status(m, ST_BUSY, 0) & ST_BUSY) == 0);
    CHECK(!msx_disk_dirty_drive(m, 0));
    CHECK(msx_disk_dirty_drive(m, 1));
    CHECK(msx_disk_image_drive(m, 1)[19 * 512] == 0x55);
    CHECK(msx_disk_dirty(m));

    unsigned nLockedSize = 0;
    int nLockedDirty = 0;
    const uint8_t *pLocked = msx_disk_lock_image_drive(m, 1, &nLockedSize,
                                                        &nLockedDirty);
    CHECK(pLocked != NULL && nLockedSize == sizeof imageB && nLockedDirty);
    msx_disk_unlock_image_drive(m, 1, 1);
    CHECK(!msx_disk_dirty_drive(m, 1));
    CHECK(!msx_disk_dirty(m));

    msx_disk_detach_drive(m, 0);
    CHECK(msx_disk_present(m));
    CHECK(msx_disk_image_size_drive(m, 0) == 0);
    CHECK(msx_disk_image_size_drive(m, 1) == sizeof imageB);
    msx_disk_detach_drive(m, 1);
    CHECK(!msx_disk_present(m));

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

    /* Timing mode: Type-I commands and Type-II DRQ are driven by the
     * machine's master clock instead of completing instantaneously. */
    MSX_Machine *t = msx_create_profile(MSX_MACHINE_MSX2);
    CHECK(t != NULL);
    CHECK(msx_disk_attach(t, 3, 1, image, sizeof image, 1));
    select_page1_slot3(t);
    unsigned now = 0;

    write_mem(t, 0x7FBC, 0x09); /* drive A, motor on */
    write_mem(t, 0x7FBB, 1);
    write_mem(t, 0x7FB8, 0x1C); /* seek track 1 */
    CHECK((read_mem(t, 0x7FB8) & ST_BUSY) != 0);
    CHECK((wait_busy_clear(t, &now) & ST_BUSY) == 0);
    CHECK(read_mem(t, 0x7FB9) == 1);

    write_mem(t, 0x7FBA, 1);
    write_mem(t, 0x7FB8, 0x80); /* read sector */
    CHECK((read_mem(t, 0x7FB8) & ST_DRQ) == 0);
    advance_time(t, &now, now + 1000);
    CHECK((read_mem(t, 0x7FB8) & ST_DRQ) == 0);
    for (unsigned i = 0; i < 512; i++) {
        CHECK((wait_drq(t, &now) & ST_DRQ) != 0);
        CHECK(read_mem(t, 0x7FBB) == (uint8_t)(i + 1));
    }
    uint8_t done = read_mem(t, 0x7FB8);
    CHECK((done & ST_BUSY) == 0);
    CHECK((done & (ST_LOST | ST_RNF)) == 0);

    /* Write timing: one DRQ per byte; all 512 bytes reach the image. */
    write_mem(t, 0x7FBA, 2);
    write_mem(t, 0x7FB8, 0xA0);
    for (unsigned i = 0; i < 512; i++) {
        CHECK((wait_drq(t, &now) & ST_DRQ) != 0);
        write_mem(t, 0x7FBB, (uint8_t)(0xA0 ^ i));
    }
    done = read_mem(t, 0x7FB8);
    CHECK((done & ST_BUSY) == 0);
    CHECK(msx_disk_dirty_drive(t, 0));
    const uint8_t *timedImage = msx_disk_image_drive(t, 0);
    for (unsigned i = 0; i < 512; i++)
        CHECK(timedImage[19 * 512 + i] == (uint8_t)(0xA0 ^ i));

    /* A byte not serviced before the next DRQ sets LOST and advances. */
    msx_disk_mark_clean_drive(t, 0);
    write_mem(t, 0x7FBA, 1);
    write_mem(t, 0x7FB8, 0x80);
    CHECK((wait_drq(t, &now) & ST_DRQ) != 0);
    advance_time(t, &now, now + 1000);
    uint8_t lost = read_mem(t, 0x7FB8);
    CHECK((lost & ST_LOST) != 0);
    CHECK((lost & ST_DRQ) != 0);
    write_mem(t, 0x7FB8, 0xD0); /* force interrupt / abort */
    CHECK((read_mem(t, 0x7FB8) & ST_BUSY) == 0);

    /* Track read/write: format a standard 9-sector track and read it back. */
    static uint8_t rawTrack[6250];
    static uint8_t rawRead[6250];
    build_test_format(rawTrack, 2);
    write_mem(t, 0x7FBB, 2);
    write_mem(t, 0x7FB8, 0x1C); /* seek track 2 */
    CHECK((wait_busy_clear(t, &now) & ST_BUSY) == 0);
    write_mem(t, 0x7FB8, 0xF0); /* write track */
    for (unsigned i = 0; i < sizeof rawTrack; i++) {
        CHECK((wait_drq(t, &now) & ST_DRQ) != 0);
        write_mem(t, 0x7FBB, rawTrack[i]);
    }
    done = read_mem(t, 0x7FB8);
    CHECK((done & ST_BUSY) == 0);
    CHECK((done & ST_RNF) == 0);
    CHECK(msx_disk_dirty_drive(t, 0));

    const uint8_t *formatted = msx_disk_image_drive(t, 0);
    for (unsigned sector = 1; sector <= 9; sector++) {
        const uint8_t *p = formatted + (36 + sector - 1) * 512;
        for (unsigned i = 0; i < 512; i++)
            CHECK(p[i] == (uint8_t)((sector * 17 + i) & 0x7F));
    }

    write_mem(t, 0x7FB8, 0xE0); /* read track */
    for (unsigned i = 0; i < sizeof rawRead; i++) {
        CHECK((wait_drq(t, &now) & ST_DRQ) != 0);
        rawRead[i] = read_mem(t, 0x7FBB);
    }
    CHECK((read_mem(t, 0x7FB8) & ST_BUSY) == 0);
    CHECK(rawRead[158] == 0xA1 && rawRead[159] == 0xA1 &&
          rawRead[160] == 0xA1 && rawRead[161] == 0xFE);
    CHECK(rawRead[162] == 2 && rawRead[163] == 0 &&
          rawRead[164] == 1 && rawRead[165] == 2);
    CHECK(rawRead[206] == (uint8_t)(17 & 0x7F));

    msx_destroy(t);
    puts("PASS: National WD2793 registers, sector read/write and errors");
    return 0;
}