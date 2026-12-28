#ifndef MSX_DISK_H
#define MSX_DISK_H

#include "msx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MSX_Machine;

/* National-style memory-mapped WD2793 floppy controller plus raw disk image.
 * The image is owned by the disk device; callers can inspect it through
 * msx_disk_image() and persist it when msx_disk_dirty() reports writes. */
int msx_disk_attach(struct MSX_Machine *machine, int slot, int subslot,
                    const uint8_t *image, unsigned image_size, int writable);
void msx_disk_detach(struct MSX_Machine *machine);
int msx_disk_present(const struct MSX_Machine *machine);
int msx_disk_dirty(const struct MSX_Machine *machine);
void msx_disk_mark_clean(struct MSX_Machine *machine);
unsigned msx_disk_image_size(const struct MSX_Machine *machine);
const uint8_t *msx_disk_image(const struct MSX_Machine *machine);

/* Cross-core-safe whole-image handoff for host persistence. The image is
 * locked until msx_disk_unlock_image(); mark_clean is applied atomically
 * before releasing it so a concurrent sector write cannot lose its dirty
 * state. */
const uint8_t *msx_disk_lock_image(struct MSX_Machine *machine,
                                   unsigned *image_size, int *dirty);
void msx_disk_unlock_image(struct MSX_Machine *machine, int mark_clean);

/* Memory decode hooks used by the MSX slot bus. Return non-zero when the
 * access is consumed by the controller's register window. */
int msx_disk_read_memory(struct MSX_Machine *machine, int slot, int subslot,
                         UInt16 addr, uint8_t *value);
int msx_disk_write_memory(struct MSX_Machine *machine, int slot, int subslot,
                          UInt16 addr, uint8_t value);

#ifdef __cplusplus
}
#endif

#endif /* MSX_DISK_H */