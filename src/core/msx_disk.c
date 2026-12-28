#include "msx.h"
#include "msx_disk.h"

#include <stdlib.h>
#include <string.h>

/* National semiconductor FDC register window. The mask is the one used by
 * openMSX's NationalFDC: 0x7F80-0x7FBF and its mirrors decode to eight
 * addresses. C-BIOS uses 0x7FB8-0x7FBC in page 1. */
#define FDC_REG_STATUS 0x3F80
#define FDC_REG_TRACK  0x3F81
#define FDC_REG_SECTOR 0x3F82
#define FDC_REG_DATA   0x3F83

#define ST_BUSY     0x01
#define ST_DRQ      0x02
#define ST_LOST     0x04
#define ST_CRC      0x08
#define ST_RNF      0x10
#define ST_WP       0x40
#define ST_NOTREADY 0x80

#define CMD_TYPE_MASK 0xF0
#define CMD_RESTORE   0x00
#define CMD_SEEK      0x10
#define CMD_STEP      0x20
#define CMD_STEP_IN   0x40
#define CMD_STEP_OUT  0x60
#define CMD_READ      0x80
#define CMD_WRITE     0xA0
#define CMD_READ_ADDR 0xC0
#define CMD_READ_TRK  0xE0
#define CMD_WRITE_TRK 0xF0
#define CMD_FORCE_INT 0xD0

#define SECTOR_SIZE 512

typedef struct {
    uint8_t *image;
    unsigned imageSize;
    unsigned tracks;
    unsigned sides;
    unsigned sectorsPerTrack;
    int present;
    int writable;
    uint8_t track;
} DiskDrive;

typedef struct MSX_FDC {
    int slot;
    int subslot;
    DiskDrive drive[2];
    int selected;
    int side;
    int motor;
    int irq;
    int type; /* 1 = type I/status, 2 = type II/III status */
    uint8_t command;
    uint8_t dataReg;
    uint8_t sectorReg;
    uint8_t statusBase;
    int busy;
    int drq;
    uint8_t buffer[SECTOR_SIZE];
    unsigned pos;
    unsigned length;
    unsigned imageOffset;
    int dirty;
    volatile int spinlock;
} MSX_FDC;

static void fdc_lock(MSX_FDC *fdc)
{
    while (__sync_lock_test_and_set(&fdc->spinlock, 1)) { }
}

static void fdc_unlock(MSX_FDC *fdc)
{
    __sync_lock_release(&fdc->spinlock);
}

static unsigned rd16(const uint8_t *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static void geometry_from_image(DiskDrive *d)
{
    unsigned size = d->imageSize;
    d->tracks = d->sides = d->sectorsPerTrack = 0;

    if (size >= 512) {
        unsigned bytesPerSector = rd16(d->image + 11);
        unsigned spt = rd16(d->image + 24);
        unsigned heads = rd16(d->image + 26);
        unsigned total = rd16(d->image + 19);
        if (total == 0 && size >= 32) {
            total = (unsigned)d->image[32] | ((unsigned)d->image[33] << 8) |
                    ((unsigned)d->image[34] << 16) |
                    ((unsigned)d->image[35] << 24);
        }
        if (bytesPerSector == SECTOR_SIZE && spt >= 1 && spt <= 36 &&
            heads >= 1 && heads <= 2 && total >= 1 &&
            (unsigned long long)total * SECTOR_SIZE <= size) {
            d->sectorsPerTrack = spt;
            d->sides = heads;
            d->tracks = total / (spt * heads);
        }
    }

    /* Standard MSX raw floppy formats used when the BPB is not available. */
    if (d->tracks == 0) {
        switch (size) {
        case 160 * 1024: d->tracks = 40; d->sides = 1; d->sectorsPerTrack = 8; break;
        case 180 * 1024: d->tracks = 40; d->sides = 1; d->sectorsPerTrack = 9; break;
        case 320 * 1024: d->tracks = 40; d->sides = 2; d->sectorsPerTrack = 8; break;
        case 360 * 1024: d->tracks = 40; d->sides = 2; d->sectorsPerTrack = 9; break;
        case 640 * 1024: d->tracks = 80; d->sides = 2; d->sectorsPerTrack = 8; break;
        case 720 * 1024: d->tracks = 80; d->sides = 2; d->sectorsPerTrack = 9; break;
        default:
            if (size && size % (SECTOR_SIZE * 18) == 0) {
                d->tracks = size / (SECTOR_SIZE * 18);
                d->sides = 2;
                d->sectorsPerTrack = 9;
            }
            break;
        }
    }
}

static int drive_ready(const MSX_FDC *fdc)
{
    const DiskDrive *d = &fdc->drive[fdc->selected & 1];
    return fdc->motor && d->present && d->image &&
           d->tracks && d->sides && d->sectorsPerTrack;
}

static int locate_sector(const MSX_FDC *fdc, DiskDrive *d,
                         unsigned track, unsigned side, unsigned sector,
                         unsigned *offset)
{
    if (!d->present || !d->image || track >= d->tracks ||
        side >= d->sides || sector < 1 || sector > d->sectorsPerTrack)
        return 0;
    unsigned long long lba = ((unsigned long long)track * d->sides + side) *
                             d->sectorsPerTrack + (sector - 1);
    unsigned long long byteOffset = lba * SECTOR_SIZE;
    if (byteOffset + SECTOR_SIZE > d->imageSize) return 0;
    *offset = (unsigned)byteOffset;
    return 1;
}

static void finish_command(MSX_FDC *fdc, uint8_t status)
{
    fdc->statusBase = status;
    fdc->busy = 0;
    fdc->drq = 0;
    fdc->irq = 1;
}

static uint8_t type1_status(const MSX_FDC *fdc)
{
    const DiskDrive *d = &fdc->drive[fdc->selected & 1];
    uint8_t value = 0;
    if (!fdc->motor || !d->present) value |= ST_NOTREADY;
    else value |= 0x20; /* head loaded */
    if (!d->writable) value |= ST_WP;
    if (d->track == 0) value |= 0x04;
    if (fdc->busy) value |= ST_BUSY;
    return value;
}

static void start_type1(MSX_FDC *fdc, uint8_t command)
{
    DiskDrive *d = &fdc->drive[fdc->selected & 1];
    unsigned op = command & CMD_TYPE_MASK;

    fdc->type = 1;
    fdc->irq = 0;
    if (op == CMD_STEP || op == CMD_STEP_IN || op == CMD_STEP_OUT) {
        int direction = (op == CMD_STEP_OUT) ? -1 : 1;
        if (command & 0x01) {
            int next = (int)d->track + direction;
            if (next < 0) next = 0;
            d->track = (uint8_t)next;
        }
    } else if (op == CMD_SEEK) {
        d->track = fdc->dataReg;
    } else { /* restore */
        d->track = 0;
    }
    fdc->busy = 0;
    fdc->drq = 0;
    fdc->statusBase = type1_status(fdc);
    fdc->irq = 1;
}

static int valid_type2_target(MSX_FDC *fdc, unsigned *offset)
{
    DiskDrive *d = &fdc->drive[fdc->selected & 1];
    if (!drive_ready(fdc)) return -1;
    if (!locate_sector(fdc, d, d->track, (unsigned)fdc->side,
                       fdc->sectorReg, offset)) return 0;
    return 1;
}

static void start_type2(MSX_FDC *fdc, uint8_t command)
{
    DiskDrive *d = &fdc->drive[fdc->selected & 1];
    unsigned op = command & CMD_TYPE_MASK;
    unsigned offset = 0;
    int target;

    fdc->type = 2;
    fdc->irq = 0;
    fdc->statusBase = 0;
    fdc->pos = 0;
    fdc->length = SECTOR_SIZE;
    target = valid_type2_target(fdc, &offset);

    if (target < 0) {
        finish_command(fdc, ST_NOTREADY);
        return;
    }
    if (!target) {
        finish_command(fdc, ST_RNF);
        return;
    }

    if (op == CMD_WRITE) {
        if (!d->writable) {
            finish_command(fdc, ST_WP);
            return;
        }
        fdc->imageOffset = offset;
        fdc->busy = 1;
        fdc->drq = 1;
        return;
    }

    if (op == CMD_READ) {
        memcpy(fdc->buffer, d->image + offset, SECTOR_SIZE);
        fdc->busy = 1;
        fdc->drq = 1;
        return;
    }

    if (op == CMD_READ_ADDR) {
        /* ID field: C/H/R/N plus two CRC bytes. This is enough for software
         * that probes the disk geometry before issuing sector commands. */
        static const uint8_t id[6] = { 0, 0, 1, 2, 0, 0 };
        memcpy(fdc->buffer, id, sizeof id);
        fdc->buffer[0] = d->track;
        fdc->buffer[1] = (uint8_t)fdc->side;
        fdc->length = sizeof id;
        fdc->busy = 1;
        fdc->drq = 1;
        return;
    }

    /* Track read/write is used by formatting. It is not claimed as complete
     * yet; reject cleanly rather than leaving the controller busy. */
    finish_command(fdc, ST_RNF);
}

static uint8_t fdc_read(MSX_FDC *fdc, uint16_t addr)
{
    switch (addr & 0x3FC7) {
    case FDC_REG_STATUS:
        if (fdc->type == 1) {
            fdc->statusBase = type1_status(fdc);
        } else {
            /* Type II/III status retains its completion/error bits; DRQ and
             * BUSY are live below. */
        }
        {
            uint8_t value = fdc->statusBase;
            if (fdc->drq) value |= ST_DRQ;
            if (fdc->busy) value |= ST_BUSY;
            fdc->irq = 0;
            return value;
        }
    case FDC_REG_TRACK:
        return fdc->drive[fdc->selected & 1].track;
    case FDC_REG_SECTOR:
        return fdc->sectorReg;
    case FDC_REG_DATA: {
        uint8_t value = fdc->dataReg;
        if (fdc->drq && fdc->type == 2 &&
            ((fdc->command & 0xE0) == CMD_READ ||
             (fdc->command & 0xE0) == CMD_READ_ADDR)) {
            value = fdc->buffer[fdc->pos++];
            fdc->dataReg = value;
            if (fdc->pos >= fdc->length) {
                if ((fdc->command & 0x10) && fdc->sectorReg < 255) {
                    DiskDrive *d = &fdc->drive[fdc->selected & 1];
                    unsigned offset;
                    fdc->sectorReg++;
                    if (locate_sector(fdc, d, d->track, (unsigned)fdc->side,
                                      fdc->sectorReg, &offset)) {
                        memcpy(fdc->buffer, d->image + offset, SECTOR_SIZE);
                        fdc->pos = 0;
                        fdc->length = SECTOR_SIZE;
                        return value;
                    }
                }
                finish_command(fdc, 0);
            }
        }
        return value;
    }
    default: {
        /* National drive/IRQ/DRQ status latch. Bit 7 = INTRQ, bit 6 = !DRQ. */
        uint8_t value = 0x7F;
        if (fdc->irq) value |= 0x80;
        if (fdc->drq) value &= (uint8_t)~0x40;
        return value;
    }
    }
}

static void fdc_write(MSX_FDC *fdc, uint16_t addr, uint8_t value)
{
    switch (addr & 0x3FC7) {
    case FDC_REG_STATUS:
        fdc->command = value;
        fdc->statusBase = 0;
        fdc->drq = 0;
        fdc->busy = 0;
        fdc->pos = 0;
        switch (value & CMD_TYPE_MASK) {
        case CMD_RESTORE:
        case CMD_SEEK:
        case CMD_STEP:
        case CMD_STEP_IN:
        case CMD_STEP_OUT:
            start_type1(fdc, value);
            break;
        case CMD_FORCE_INT:
            fdc->type = 1;
            fdc->statusBase = type1_status(fdc);
            fdc->irq = 1;
            break;
        default:
            start_type2(fdc, value);
            break;
        }
        break;
    case FDC_REG_TRACK:
        fdc->drive[fdc->selected & 1].track = value;
        break;
    case FDC_REG_SECTOR:
        fdc->sectorReg = value;
        break;
    case FDC_REG_DATA:
        fdc->dataReg = value;
        if (fdc->drq && fdc->type == 2 &&
            (fdc->command & 0xE0) == CMD_WRITE) {
            fdc->buffer[fdc->pos++] = value;
            if (fdc->pos >= fdc->length) {
                DiskDrive *d = &fdc->drive[fdc->selected & 1];
                memcpy(d->image + fdc->imageOffset, fdc->buffer,
                       SECTOR_SIZE);
                fdc->dirty = 1;
                finish_command(fdc, 0);
            }
        }
        break;
    default:
        /* National drive select/side/motor latch. */
        if ((value & 0x03) == 1) fdc->selected = 0;
        else if ((value & 0x03) == 2) fdc->selected = 1;
        fdc->side = (value & 0x04) ? 1 : 0;
        fdc->motor = (value & 0x08) ? 1 : 0;
        break;
    }
}

int msx_disk_attach(MSX_Machine *machine, int slot, int subslot,
                    const uint8_t *image, unsigned image_size, int writable)
{
    if (!machine || slot < 0 || slot >= NUM_SLOTS ||
        subslot < 0 || subslot >= NUM_SUBSLOTS) return 0;
    msx_disk_detach(machine);

    MSX_FDC *fdc = (MSX_FDC *)calloc(1, sizeof *fdc);
    if (!fdc) return 0;
    fdc->slot = slot;
    fdc->subslot = subslot;

    DiskDrive *d = &fdc->drive[0];
    if (image && image_size) {
        d->image = (uint8_t *)malloc(image_size);
        if (!d->image) {
            free(fdc);
            return 0;
        }
        memcpy(d->image, image, image_size);
        d->imageSize = image_size;
        d->present = 1;
        d->writable = writable;
        geometry_from_image(d);
    }
    d->track = 0;
    fdc->drive[1].track = 0;
    fdc->statusBase = type1_status(fdc);

    machine->disk = fdc;
    machine->diskSlot = slot;
    machine->diskSubSlot = subslot;
    return 1;
}

void msx_disk_detach(MSX_Machine *machine)
{
    if (!machine || !machine->disk) return;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    for (unsigned i = 0; i < 2; i++) free(fdc->drive[i].image);
    free(fdc);
    machine->disk = NULL;
    machine->diskSlot = -1;
    machine->diskSubSlot = -1;
}

int msx_disk_present(const MSX_Machine *machine)
{
    if (!machine || !machine->disk) return 0;
    const MSX_FDC *fdc = (const MSX_FDC *)machine->disk;
    return fdc->drive[0].present || fdc->drive[1].present;
}

int msx_disk_dirty(const MSX_Machine *machine)
{
    if (!machine || !machine->disk) return 0;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    fdc_lock(fdc);
    int dirty = fdc->dirty;
    fdc_unlock(fdc);
    return dirty;
}

void msx_disk_mark_clean(MSX_Machine *machine)
{
    if (!machine || !machine->disk) return;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    fdc_lock(fdc);
    fdc->dirty = 0;
    fdc_unlock(fdc);
}

unsigned msx_disk_image_size(const MSX_Machine *machine)
{
    if (!machine || !machine->disk) return 0;
    const MSX_FDC *fdc = (const MSX_FDC *)machine->disk;
    return fdc->drive[0].imageSize;
}

const uint8_t *msx_disk_image(const MSX_Machine *machine)
{
    if (!machine || !machine->disk) return NULL;
    const MSX_FDC *fdc = (const MSX_FDC *)machine->disk;
    return fdc->drive[0].image;
}

const uint8_t *msx_disk_lock_image(MSX_Machine *machine,
                                   unsigned *image_size, int *dirty)
{
    if (!machine || !machine->disk) return NULL;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    DiskDrive *d = &fdc->drive[0];
    if (!d->image) return NULL;
    fdc_lock(fdc);
    if (image_size) *image_size = d->imageSize;
    if (dirty) *dirty = fdc->dirty;
    return d->image;
}

void msx_disk_unlock_image(MSX_Machine *machine, int mark_clean)
{
    if (!machine || !machine->disk) return;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    if (mark_clean) fdc->dirty = 0;
    fdc_unlock(fdc);
}

int msx_disk_read_memory(MSX_Machine *machine, int slot, int subslot,
                         UInt16 addr, uint8_t *value)
{
    if (!machine || !machine->disk) return 0;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    if (slot != fdc->slot || subslot != fdc->subslot) return 0;
    if (addr < 0x4000 || addr >= 0xC000) return 0;
    uint16_t reg = addr & 0x3FC7;
    if (reg < FDC_REG_STATUS || reg > 0x3F87) return 0;
    fdc_lock(fdc);
    if (value) *value = fdc_read(fdc, addr);
    fdc_unlock(fdc);
    return 1;
}

int msx_disk_write_memory(MSX_Machine *machine, int slot, int subslot,
                          UInt16 addr, uint8_t value)
{
    if (!machine || !machine->disk) return 0;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    if (slot != fdc->slot || subslot != fdc->subslot) return 0;
    if (addr < 0x4000 || addr >= 0xC000) return 0;
    uint16_t reg = addr & 0x3FC7;
    if (reg < FDC_REG_STATUS || reg > 0x3F87) return 0;
    fdc_lock(fdc);
    fdc_write(fdc, addr, value);
    fdc_unlock(fdc);
    return 1;
}