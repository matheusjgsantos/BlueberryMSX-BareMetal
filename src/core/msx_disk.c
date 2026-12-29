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

/* Time-driven WD2793 timing. The master clock is the R800 clock used by the
 * machine; a standard 300-RPM, 6250-byte raw track moves at 31,250 bytes/s. */
#define FDC_MASTER_HZ       21477270u
#define FDC_BYTE_TICKS      (FDC_MASTER_HZ / (5u * 6250u))
#define FDC_COMMAND_TICKS   (FDC_MASTER_HZ / 1000u)
#define FDC_SECTOR_GAP_TICKS (FDC_MASTER_HZ / 2000u)
#define FDC_SETTLE_TICKS    ((FDC_MASTER_HZ * 30u) / 1000u)

#define RAW_TRACK_SIZE 6250

#define FDC_EVENT_NONE   0
#define FDC_EVENT_TYPE1  1
#define FDC_EVENT_START  2
#define FDC_EVENT_BYTE   3
#define FDC_EVENT_ERROR  4

typedef struct {
    uint8_t *image;
    unsigned imageSize;
    unsigned tracks;
    unsigned sides;
    unsigned sectorsPerTrack;
    int present;
    int writable;
    int dirty;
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
    uint8_t trackBuffer[8192];
    unsigned pos;
    unsigned length;
    unsigned imageOffset;
    int dirty; /* combined A/B dirty cache; per-drive flags are authoritative */
    int timing;
    uint64_t now;
    uint64_t eventAt;
    unsigned eventType;
    unsigned lastElapsed;
    int stepTarget;
    uint8_t finalStatus;
    volatile int spinlock;
} MSX_FDC;

static void refresh_dirty_locked(MSX_FDC *fdc);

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

static uint16_t crc16_ccitt(const uint8_t *data, unsigned len)
{
    uint16_t crc = 0xFFFF;
    for (unsigned i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (unsigned bit = 0; bit < 8; bit++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021)
                                 : (uint16_t)(crc << 1);
    }
    return crc;
}

static void track_put(MSX_FDC *fdc, unsigned *pos, uint8_t value)
{
    if (*pos < sizeof fdc->trackBuffer) fdc->trackBuffer[(*pos)++] = value;
}

static void track_fill(MSX_FDC *fdc, unsigned *pos, unsigned count, uint8_t value)
{
    while (count--) track_put(fdc, pos, value);
}

static void track_put_crc(MSX_FDC *fdc, unsigned *pos, unsigned start)
{
    uint16_t crc = crc16_ccitt(fdc->trackBuffer + start, *pos - start);
    track_put(fdc, pos, (uint8_t)(crc >> 8));
    track_put(fdc, pos, (uint8_t)crc);
}

/* Build a standard IBM-style MFM track from the raw 512-byte sectors. Read
 * Track is used by disk utilities to inspect IDs and data; the exact gap
 * bytes are not a sector-image fidelity format, but the marks, IDs, data and
 * CRCs are valid for normal 128..1024-byte sector sizes. */
static void build_track(MSX_FDC *fdc)
{
    DiskDrive *d = &fdc->drive[fdc->selected & 1];
    unsigned pos = 0;

    track_fill(fdc, &pos, 80, 0x4E);
    track_fill(fdc, &pos, 12, 0x00);
    track_fill(fdc, &pos, 3, 0xC2);
    track_put(fdc, &pos, 0xFC);
    track_fill(fdc, &pos, 50, 0x4E);

    unsigned sectors = d->sectorsPerTrack;
    if (sectors > 9) sectors = 9; /* keep the standard track within 6250 B */
    for (unsigned sector = 1; sector <= sectors; sector++) {
        unsigned offset = 0;
        int valid = locate_sector(fdc, d, d->track, (unsigned)fdc->side,
                                  sector, &offset);

        track_fill(fdc, &pos, 12, 0x00);
        unsigned idStart = pos;
        track_fill(fdc, &pos, 3, 0xA1);
        track_put(fdc, &pos, 0xFE);
        track_put(fdc, &pos, d->track);
        track_put(fdc, &pos, (uint8_t)fdc->side);
        track_put(fdc, &pos, (uint8_t)sector);
        track_put(fdc, &pos, 2);
        track_put_crc(fdc, &pos, idStart);

        track_fill(fdc, &pos, 22, 0x4E);
        track_fill(fdc, &pos, 12, 0x00);
        unsigned dataStart = pos;
        track_fill(fdc, &pos, 3, 0xA1);
        track_put(fdc, &pos, 0xFB);
        for (unsigned i = 0; i < SECTOR_SIZE; i++)
            track_put(fdc, &pos, valid ? d->image[offset + i] : 0x00);
        track_put_crc(fdc, &pos, dataStart);
        track_fill(fdc, &pos, 84, 0x4E);
    }

    if (pos < RAW_TRACK_SIZE) track_fill(fdc, &pos, RAW_TRACK_SIZE - pos, 0x4E);
}

typedef struct {
    MSX_FDC *fdc;
    unsigned src;
    int pendingCrc;
} RawTrackReader;

static int raw_track_get(RawTrackReader *reader, uint8_t *value)
{
    if (reader->pendingCrc) {
        reader->pendingCrc = 0;
        *value = 0;
        return 1;
    }
    if (reader->src >= RAW_TRACK_SIZE) return 0;

    uint8_t b = reader->fdc->trackBuffer[reader->src++];
    if (b == 0xF5) b = 0xA1;
    else if (b == 0xF6) b = 0xC2;
    else if (b == 0xF7) {
        /* F7 writes two CRC bytes. Their values are not needed by the
         * sector-image parser, but both logical positions must be consumed. */
        reader->pendingCrc = 1;
        b = 0;
    }
    *value = b;
    return 1;
}

static uint8_t parse_track(MSX_FDC *fdc)
{
    RawTrackReader reader = { fdc, 0, 0 };
    unsigned sectors = 0;
    int haveId = 0;
    unsigned idOffset = 0;
    unsigned idSize = 0;
    uint8_t b;

    while (raw_track_get(&reader, &b)) {
        if (b != 0xA1) continue;
        if (!raw_track_get(&reader, &b) || b != 0xA1) continue;
        if (!raw_track_get(&reader, &b) || b != 0xA1) continue;
        if (!raw_track_get(&reader, &b)) break;

        if (b == 0xFE) {
            uint8_t id[4];
            for (unsigned i = 0; i < 4; i++) {
                if (!raw_track_get(&reader, &id[i])) return ST_RNF;
            }
            uint8_t crc[2];
            if (!raw_track_get(&reader, &crc[0]) ||
                !raw_track_get(&reader, &crc[1])) return ST_RNF;

            idSize = id[3] <= 6 ? 128u << id[3] : 0;
            haveId = idSize == SECTOR_SIZE &&
                     locate_sector(fdc, &fdc->drive[fdc->selected & 1],
                                   id[0], id[1], id[2], &idOffset);
        } else if ((b == 0xFB || b == 0xF8) && haveId) {
            DiskDrive *d = &fdc->drive[fdc->selected & 1];
            for (unsigned i = 0; i < idSize; i++) {
                if (!raw_track_get(&reader, &b)) break;
                if (idOffset + i < d->imageSize) d->image[idOffset + i] = b;
            }
            uint8_t crc[2];
            if (!raw_track_get(&reader, &crc[0]) ||
                !raw_track_get(&reader, &crc[1])) break;
            d->dirty = 1;
            refresh_dirty_locked(fdc);
            sectors++;
            haveId = 0;
        } else {
            haveId = 0;
        }
    }

    return sectors ? 0 : ST_RNF;
}

static void finish_command(MSX_FDC *fdc, uint8_t status)
{
    fdc->statusBase = status;
    fdc->busy = 0;
    fdc->drq = 0;
    fdc->irq = 1;
    fdc->eventType = FDC_EVENT_NONE;
}

static void schedule_event(MSX_FDC *fdc, unsigned type, unsigned delay)
{
    fdc->eventAt = fdc->now + delay;
    fdc->eventType = type;
}

static unsigned step_rate_ticks(uint8_t command)
{
    static const unsigned rates[4] = { 6, 12, 20, 30 };
    return (FDC_MASTER_HZ * rates[command & 3]) / 1000u;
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
    int target = d->track;
    int steps = 0;

    if (op == CMD_STEP || op == CMD_STEP_IN || op == CMD_STEP_OUT) {
        int direction = (op == CMD_STEP_OUT) ? -1 : 1;
        if (command & 0x01) {
            target = (int)d->track + direction;
            if (target < 0) target = 0;
            if (target > 255) target = 255;
            steps = 1;
        }
    } else if (op == CMD_SEEK) {
        target = fdc->dataReg;
        steps = target > (int)d->track ? target - (int)d->track
                                       : (int)d->track - target;
    } else { /* restore */
        target = 0;
        steps = d->track;
    }

    if (fdc->timing) {
        fdc->type = 1;
        fdc->irq = 0;
        fdc->statusBase = 0;
        fdc->busy = 1;
        fdc->drq = 0;
        fdc->stepTarget = target;
        unsigned delay = steps ? step_rate_ticks(command) * (unsigned)steps
                               + FDC_SETTLE_TICKS
                               : FDC_COMMAND_TICKS;
        schedule_event(fdc, FDC_EVENT_TYPE1, delay);
        return;
    }

    if (op == CMD_STEP || op == CMD_STEP_IN || op == CMD_STEP_OUT) {
        if (command & 0x01) d->track = (uint8_t)target;
    } else {
        d->track = (uint8_t)target;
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

static void start_type2_timed(MSX_FDC *fdc, uint8_t command)
{
    DiskDrive *d = &fdc->drive[fdc->selected & 1];
    unsigned offset = 0;

    fdc->type = 2;
    fdc->irq = 0;
    fdc->statusBase = 0;
    fdc->pos = 0;
    fdc->length = SECTOR_SIZE;
    fdc->drq = 0;

    int noSectorCommand = (command & 0xF0) == CMD_READ_TRK ||
                          (command & 0xF0) == CMD_WRITE_TRK ||
                          (command & 0xF0) == CMD_READ_ADDR;
    if (noSectorCommand) {
        if (!drive_ready(fdc)) {
            fdc->busy = 1;
            fdc->finalStatus = ST_NOTREADY;
            schedule_event(fdc, FDC_EVENT_ERROR, FDC_COMMAND_TICKS);
            return;
        }
    } else {
        int target = valid_type2_target(fdc, &offset);
        if (target < 0) {
            fdc->busy = 1;
            fdc->finalStatus = ST_NOTREADY;
            schedule_event(fdc, FDC_EVENT_ERROR, FDC_COMMAND_TICKS);
            return;
        }
        if (!target) {
            fdc->busy = 1;
            fdc->finalStatus = ST_RNF;
            schedule_event(fdc, FDC_EVENT_ERROR, FDC_COMMAND_TICKS);
            return;
        }
    }

    if ((command & 0xE0) == CMD_WRITE) {
        if (!d->writable) {
            fdc->busy = 1;
            fdc->finalStatus = ST_WP;
            schedule_event(fdc, FDC_EVENT_ERROR, FDC_COMMAND_TICKS);
            return;
        }
        fdc->imageOffset = offset;
    } else if ((command & 0xE0) == CMD_READ) {
        memcpy(fdc->buffer, d->image + offset, SECTOR_SIZE);
    } else if ((command & 0xF0) == CMD_READ_ADDR) {
        /* ID field: C/H/R/N plus two CRC bytes. */
        static const uint8_t id[6] = { 0, 0, 1, 2, 0, 0 };
        memcpy(fdc->buffer, id, sizeof id);
        fdc->buffer[0] = d->track;
        fdc->buffer[1] = (uint8_t)fdc->side;
        fdc->length = sizeof id;
    } else if ((command & 0xF0) == CMD_READ_TRK) {
        build_track(fdc);
        fdc->length = RAW_TRACK_SIZE;
    } else if ((command & 0xF0) == CMD_WRITE_TRK) {
        if (!d->writable) {
            fdc->busy = 1;
            fdc->finalStatus = ST_WP;
            schedule_event(fdc, FDC_EVENT_ERROR, FDC_COMMAND_TICKS);
            return;
        }
        fdc->length = RAW_TRACK_SIZE;
    } else {
        /* Unknown Type III command. */
        fdc->busy = 1;
        fdc->finalStatus = ST_RNF;
        schedule_event(fdc, FDC_EVENT_ERROR, FDC_COMMAND_TICKS);
        return;
    }

    fdc->busy = 1;
    schedule_event(fdc, FDC_EVENT_START, FDC_COMMAND_TICKS);
}

static void start_type2(MSX_FDC *fdc, uint8_t command)
{
    if (fdc->timing) {
        start_type2_timed(fdc, command);
        return;
    }

    DiskDrive *d = &fdc->drive[fdc->selected & 1];
    unsigned op = command & CMD_TYPE_MASK;
    unsigned offset = 0;
    int target = 0;

    fdc->type = 2;
    fdc->irq = 0;
    fdc->statusBase = 0;
    fdc->pos = 0;
    fdc->length = SECTOR_SIZE;
    if (op == CMD_READ_TRK || op == CMD_WRITE_TRK || op == CMD_READ_ADDR) {
        if (!drive_ready(fdc)) {
            finish_command(fdc, ST_NOTREADY);
            return;
        }
    } else {
        target = valid_type2_target(fdc, &offset);
        if (target < 0) {
            finish_command(fdc, ST_NOTREADY);
            return;
        }
        if (!target) {
            finish_command(fdc, ST_RNF);
            return;
        }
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

    if (op == CMD_READ_TRK) {
        build_track(fdc);
        fdc->length = RAW_TRACK_SIZE;
        fdc->busy = 1;
        fdc->drq = 1;
        return;
    }

    if (op == CMD_WRITE_TRK) {
        if (!d->writable) {
            finish_command(fdc, ST_WP);
            return;
        }
        fdc->length = RAW_TRACK_SIZE;
        fdc->busy = 1;
        fdc->drq = 1;
        return;
    }

    finish_command(fdc, ST_RNF);
}

static void commit_timed_write(MSX_FDC *fdc)
{
    DiskDrive *d = &fdc->drive[fdc->selected & 1];
    if (d->image && fdc->imageOffset + fdc->length <= d->imageSize) {
        memcpy(d->image + fdc->imageOffset, fdc->buffer, fdc->length);
        d->dirty = 1;
        refresh_dirty_locked(fdc);
    }
}

static void fdc_handle_event(MSX_FDC *fdc, unsigned eventType)
{
    switch (eventType) {
    case FDC_EVENT_TYPE1: {
        DiskDrive *d = &fdc->drive[fdc->selected & 1];
        d->track = (uint8_t)fdc->stepTarget;
        fdc->busy = 0;
        uint8_t status = type1_status(fdc);
        finish_command(fdc, status);
        break;
    }
    case FDC_EVENT_START:
        fdc->drq = 1;
        schedule_event(fdc, FDC_EVENT_BYTE, FDC_BYTE_TICKS);
        break;
    case FDC_EVENT_BYTE: {
        unsigned op = fdc->command & 0xE0;
        int trackWrite = (fdc->command & 0xF0) == CMD_WRITE_TRK;
        if (fdc->drq) {
            /* The CPU did not service the byte before the next one arrived. */
            fdc->drq = 0;
            fdc->statusBase |= ST_LOST;
            if (trackWrite) fdc->trackBuffer[fdc->pos] = 0;
            else if (op == CMD_WRITE) fdc->buffer[fdc->pos] = 0;
            fdc->pos++;
        }
        if (fdc->pos >= fdc->length) {
            if (trackWrite) {
                uint8_t status = parse_track(fdc);
                finish_command(fdc, status);
            } else {
                if (op == CMD_WRITE) commit_timed_write(fdc);
                finish_command(fdc, fdc->statusBase);
            }
        } else {
            fdc->drq = 1;
            schedule_event(fdc, FDC_EVENT_BYTE, FDC_BYTE_TICKS);
        }
        break;
    }
    case FDC_EVENT_ERROR:
        finish_command(fdc, fdc->finalStatus);
        break;
    default:
        break;
    }
}

static void fdc_advance_time(MSX_FDC *fdc, uint64_t target)
{
    while (fdc->eventType != FDC_EVENT_NONE && fdc->eventAt <= target) {
        fdc->now = fdc->eventAt;
        unsigned eventType = fdc->eventType;
        fdc->eventType = FDC_EVENT_NONE;
        fdc_handle_event(fdc, eventType);
    }
    fdc->now = target;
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
        int trackRead = (fdc->command & 0xF0) == CMD_READ_TRK;
        if (fdc->drq && fdc->type == 2 &&
            (trackRead ||
             (fdc->command & 0xE0) == CMD_READ ||
             (fdc->command & 0xE0) == CMD_READ_ADDR)) {
            value = trackRead ? fdc->trackBuffer[fdc->pos]
                              : fdc->buffer[fdc->pos];
            fdc->pos++;
            fdc->dataReg = value;
            if (fdc->timing) fdc->drq = 0;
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
                        if (fdc->timing)
                            schedule_event(fdc, FDC_EVENT_START,
                                           FDC_SECTOR_GAP_TICKS);
                        return value;
                    }
                }
                finish_command(fdc, fdc->timing ? fdc->statusBase : 0);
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
        fdc->eventType = FDC_EVENT_NONE;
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
        int trackWrite = (fdc->command & 0xF0) == CMD_WRITE_TRK;
        if (fdc->drq && fdc->type == 2 &&
            (trackWrite || (fdc->command & 0xE0) == CMD_WRITE)) {
            if (trackWrite) {
                fdc->trackBuffer[fdc->pos++] = value;
                if (fdc->timing) fdc->drq = 0;
                if (fdc->pos >= fdc->length) {
                    uint8_t status = parse_track(fdc);
                    finish_command(fdc, status);
                }
            } else {
                fdc->buffer[fdc->pos++] = value;
                if (fdc->timing) fdc->drq = 0;
                if (fdc->pos >= fdc->length) {
                    if (fdc->timing) {
                        commit_timed_write(fdc);
                        finish_command(fdc, fdc->statusBase);
                    } else {
                        DiskDrive *d = &fdc->drive[fdc->selected & 1];
                        memcpy(d->image + fdc->imageOffset, fdc->buffer,
                               SECTOR_SIZE);
                        d->dirty = 1;
                        refresh_dirty_locked(fdc);
                        finish_command(fdc, 0);
                    }
                }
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

static MSX_FDC *fdc_ensure(MSX_Machine *machine, int slot, int subslot)
{
    if (!machine || slot < 0 || slot >= NUM_SLOTS ||
        subslot < 0 || subslot >= NUM_SUBSLOTS) return NULL;
    if (machine->disk) {
        MSX_FDC *fdc = (MSX_FDC *)machine->disk;
        if (fdc->slot != slot || fdc->subslot != subslot) return NULL;
        return fdc;
    }

    MSX_FDC *fdc = (MSX_FDC *)calloc(1, sizeof *fdc);
    if (!fdc) return NULL;
    fdc->slot = slot;
    fdc->subslot = subslot;
    machine->disk = fdc;
    machine->diskSlot = slot;
    machine->diskSubSlot = subslot;
    return fdc;
}

static void drive_clear(DiskDrive *d)
{
    free(d->image);
    memset(d, 0, sizeof *d);
}

static void refresh_dirty_locked(MSX_FDC *fdc)
{
    fdc->dirty = fdc->drive[0].dirty || fdc->drive[1].dirty;
}

int msx_disk_attach_drive(MSX_Machine *machine, int drive,
                          int slot, int subslot,
                          const uint8_t *image, unsigned image_size,
                          int writable)
{
    if (drive < 0 || drive > 1) return 0;
    MSX_FDC *fdc = fdc_ensure(machine, slot, subslot);
    if (!fdc) return 0;
    fdc->timing = machine->diskTiming;

    uint8_t *copy = NULL;
    if (image && image_size) {
        copy = (uint8_t *)malloc(image_size);
        if (!copy) return 0;
        memcpy(copy, image, image_size);
    }

    DiskDrive *d = &fdc->drive[drive];
    fdc_lock(fdc);
    drive_clear(d);
    if (copy) {
        d->image = copy;
        d->imageSize = image_size;
        d->present = 1;
        d->writable = writable;
        geometry_from_image(d);
    }
    d->track = 0;
    fdc->statusBase = type1_status(fdc);
    refresh_dirty_locked(fdc);
    fdc_unlock(fdc);
    return 1;
}

int msx_disk_attach(MSX_Machine *machine, int slot, int subslot,
                    const uint8_t *image, unsigned image_size, int writable)
{
    return msx_disk_attach_drive(machine, 0, slot, subslot,
                                 image, image_size, writable);
}

void msx_disk_detach_drive(MSX_Machine *machine, int drive)
{
    if (!machine || !machine->disk || drive < 0 || drive > 1) return;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    fdc_lock(fdc);
    drive_clear(&fdc->drive[drive]);
    fdc->statusBase = type1_status(fdc);
    refresh_dirty_locked(fdc);
    fdc_unlock(fdc);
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

int msx_disk_dirty_drive(const MSX_Machine *machine, int drive)
{
    if (!machine || !machine->disk || drive < 0 || drive > 1) return 0;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    fdc_lock(fdc);
    int dirty = fdc->drive[drive].dirty;
    fdc_unlock(fdc);
    return dirty;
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

void msx_disk_mark_clean_drive(MSX_Machine *machine, int drive)
{
    if (!machine || !machine->disk || drive < 0 || drive > 1) return;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    fdc_lock(fdc);
    fdc->drive[drive].dirty = 0;
    refresh_dirty_locked(fdc);
    fdc_unlock(fdc);
}

void msx_disk_mark_clean(MSX_Machine *machine)
{
    msx_disk_mark_clean_drive(machine, 0);
    msx_disk_mark_clean_drive(machine, 1);
}

unsigned msx_disk_image_size_drive(const MSX_Machine *machine, int drive)
{
    if (!machine || !machine->disk || drive < 0 || drive > 1) return 0;
    const MSX_FDC *fdc = (const MSX_FDC *)machine->disk;
    return fdc->drive[drive].imageSize;
}

unsigned msx_disk_image_size(const MSX_Machine *machine)
{
    return msx_disk_image_size_drive(machine, 0);
}

const uint8_t *msx_disk_image_drive(const MSX_Machine *machine, int drive)
{
    if (!machine || !machine->disk || drive < 0 || drive > 1) return NULL;
    const MSX_FDC *fdc = (const MSX_FDC *)machine->disk;
    return fdc->drive[drive].image;
}

const uint8_t *msx_disk_image(const MSX_Machine *machine)
{
    return msx_disk_image_drive(machine, 0);
}

const uint8_t *msx_disk_lock_image_drive(MSX_Machine *machine, int drive,
                                         unsigned *image_size, int *dirty)
{
    if (!machine || !machine->disk || drive < 0 || drive > 1) return NULL;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    DiskDrive *d = &fdc->drive[drive];
    if (!d->image) return NULL;
    fdc_lock(fdc);
    if (image_size) *image_size = d->imageSize;
    if (dirty) *dirty = d->dirty;
    return d->image;
}

const uint8_t *msx_disk_lock_image(MSX_Machine *machine,
                                   unsigned *image_size, int *dirty)
{
    return msx_disk_lock_image_drive(machine, 0, image_size, dirty);
}

void msx_disk_unlock_image_drive(MSX_Machine *machine, int drive, int mark_clean)
{
    if (!machine || !machine->disk || drive < 0 || drive > 1) return;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    if (mark_clean) fdc->drive[drive].dirty = 0;
    refresh_dirty_locked(fdc);
    fdc_unlock(fdc);
}

void msx_disk_unlock_image(MSX_Machine *machine, int mark_clean)
{
    msx_disk_unlock_image_drive(machine, 0, mark_clean);
}

void msx_disk_set_frame_time(MSX_Machine *machine, unsigned elapsed,
                             unsigned frame_ticks)
{
    (void)frame_ticks;
    if (!machine || !machine->disk) return;
    MSX_FDC *fdc = (MSX_FDC *)machine->disk;

    fdc_lock(fdc);
    if (!machine->diskTiming || !fdc->timing) {
        fdc->lastElapsed = elapsed;
        fdc_unlock(fdc);
        return;
    }
    if (elapsed < fdc->lastElapsed) fdc->lastElapsed = 0;
    unsigned delta = elapsed - fdc->lastElapsed;
    fdc->lastElapsed = elapsed;
    fdc_advance_time(fdc, fdc->now + delta);
    fdc_unlock(fdc);
}

void msx_disk_set_timing_mode(MSX_Machine *machine, int enabled)
{
    if (!machine) return;
    machine->diskTiming = enabled ? 1 : 0;
    if (!machine->disk) return;

    MSX_FDC *fdc = (MSX_FDC *)machine->disk;
    fdc_lock(fdc);
    fdc->timing = machine->diskTiming;
    fdc->eventType = FDC_EVENT_NONE;
    fdc->lastElapsed = 0;
    fdc->now = 0;
    if (!fdc->timing) {
        fdc->busy = 0;
        fdc->drq = 0;
    }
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