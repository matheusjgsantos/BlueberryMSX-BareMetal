/* MSX2 memory-mapper and expanded-slot behavior visible to software:
 * mapper register read-back masks, per-region segment selection, and
 * independent RAM segments (C-BIOS MAP_REG1..4 at 0xFC-0xFF). */
#include "msx.h"
#include "v9938.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

static void select_mapper_ram(MSX_Machine *m)
{
    /* Primary slot 3 on every page, then subslot 3 on every page. */
    m->bus.write_io(m->bus.ref, 0xA8, 0xFF);
    m->bus.write_mem(m->bus.ref, 0xFFFF, 0xFF);
}

int main(void)
{
    MSX_Machine *m = msx_create_profile(MSX_MACHINE_MSX2);
    CHECK(m != NULL);
    CHECK(m->slots[3].subslots[3].mapperRam != NULL);
    CHECK(m->slots[3].subslots[3].mapperSize == 128 * 1024);
    select_mapper_ram(m);

    /* 8 segments -> the high five read-back bits are one (openMSX
     * MSXMemoryMapperBase::peekIO). */
    for (unsigned seg = 0; seg < 8; seg++) {
        m->bus.write_io(m->bus.ref, 0xFC, (UInt8)seg);
        CHECK(m->bus.read_io(m->bus.ref, 0xFC) == (UInt8)(0xF8 | seg));
    }
    m->bus.write_io(m->bus.ref, 0xFC, 0xFF);
    CHECK(m->bus.read_io(m->bus.ref, 0xFC) == 0xFF);

    /* Each page sees its selected segment, and segments retain data. */
    for (unsigned seg = 0; seg < 8; seg++) {
        m->bus.write_io(m->bus.ref, 0xFC, (UInt8)seg);
        m->bus.write_mem(m->bus.ref, 0x0000, (UInt8)(0xA0 + seg));
    }
    for (unsigned seg = 0; seg < 8; seg++) {
        m->bus.write_io(m->bus.ref, 0xFC, (UInt8)seg);
        CHECK(m->bus.read_mem(m->bus.ref, 0x0000) == (UInt8)(0xA0 + seg));
    }

    /* Two pages can select the same segment; changing one page is
     * independent of the other. */
    m->bus.write_io(m->bus.ref, 0xFC, 1);
    m->bus.write_io(m->bus.ref, 0xFD, 1);
    m->bus.write_mem(m->bus.ref, 0x0000, 0xAA);
    CHECK(m->bus.read_mem(m->bus.ref, 0x4000) == 0xAA);
    m->bus.write_io(m->bus.ref, 0xFD, 2);
    CHECK(m->bus.read_mem(m->bus.ref, 0x4000) != 0xAA);
    m->bus.write_mem(m->bus.ref, 0x4000, 0xBB);
    m->bus.write_io(m->bus.ref, 0xFD, 1);
    CHECK(m->bus.read_mem(m->bus.ref, 0x4000) == 0xAA);
    m->bus.write_io(m->bus.ref, 0xFD, 2);
    CHECK(m->bus.read_mem(m->bus.ref, 0x4000) == 0xBB);

    /* All four region registers are independent. */
    for (unsigned page = 0; page < 4; page++) {
        m->bus.write_io(m->bus.ref, (UInt16)(0xFC + page), (UInt8)(page + 3));
        m->bus.write_mem(m->bus.ref, (UInt16)(page * 0x4000), (UInt8)(0x50 + page));
    }
    for (unsigned page = 0; page < 4; page++) {
        m->bus.write_io(m->bus.ref, (UInt16)(0xFC + page), (UInt8)(page + 3));
        CHECK(m->bus.read_mem(m->bus.ref, (UInt16)(page * 0x4000)) ==
              (UInt8)(0x50 + page));
    }

    /* Re-using the subslot for ordinary RAM removes the mapper backing. */
    {
        uint8_t scratch = 0;
        msx_set_slot(m, 3, 3, &scratch, 0);
    }
    CHECK(m->slots[3].subslots[3].mapperRam == NULL);

    msx_destroy(m);
    puts("PASS: MSX2 memory mapper registers, segments and slot reuse");
    return 0;
}