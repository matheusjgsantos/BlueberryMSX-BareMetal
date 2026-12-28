#!/usr/bin/env python3
"""Add a stale-LFN + deleted-short + short-only file case to a FAT image.

Usage: lfn_stale_test.py <image> <directory>

The directory must already exist. The resulting layout in that directory is:
  LFN chain for "Old Long File.dsk"
  deleted short entry (short name left as 0xE5)
  WRTEST.DSK (short-only entry with a 16-byte test pattern)

Before the Circle fix, the deleted short entry did not clear the pending LFN
state, so the following short-only WRTEST.DSK was skipped by FileOpen.
"""
import sys

from fatimg import FatImage, ATTR_LONG_NAME


def checksum(short_name):
    total = 0
    for byte in short_name:
        total = (((total & 1) << 7) + (total >> 1) + byte) & 0xFF
    return total


def lfn_entries(long_name, short_entry):
    units = [c for c in long_name.encode("utf-16le")]
    units += [0]
    while len(units) % 13:
        units.append(0xFF)
    chunks = [units[i:i + 13] for i in range(0, len(units), 13)]
    count = len(chunks)
    check = checksum(short_entry[:11])
    entries = []
    for seq in range(count, 0, -1):
        chunk = chunks[seq - 1]
        entry = bytearray(32)
        entry[0] = seq | (0x40 if seq == count else 0)
        for i, value in enumerate(chunk[:5]):
            entry[1 + i * 2] = value
            entry[2 + i * 2] = 0
        entry[11] = ATTR_LONG_NAME
        entry[12] = 0
        entry[13] = check
        for i, value in enumerate(chunk[5:11]):
            entry[14 + i * 2] = value
            entry[15 + i * 2] = 0
        for i, value in enumerate(chunk[11:13]):
            entry[28 + i * 2] = value
            entry[29 + i * 2] = 0
        entries.append(entry)
    return entries


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: lfn_stale_test.py <image> <directory>")
    image = FatImage(sys.argv[1])
    directory = sys.argv[2]
    entry = image.lookup(directory)
    if entry is None or not entry["attr"] & 0x10:
        raise SystemExit("directory not found")
    slots = image.dir_slots(entry["cluster"])

    def free_slots():
        return [off for off in slots if image.data[off] in (0x00, 0xE5)]

    free = free_slots()
    if len(free) < 5:
        raise SystemExit("not enough directory slots")

    old_short = image.make_entry("OLD.DSK", 0x20, 0, 0)
    entries = lfn_entries("Old Long File.dsk", old_short)
    entries.append(old_short)
    for off, item in zip(free, entries):
        image.data[off:off + 32] = item
    # Delete only the short entry, leaving the LFN chain orphaned.
    deleted_off = free[len(entries) - 1]
    image.data[deleted_off] = 0xE5

    data_cluster = image.allocate_cluster()
    start = image.cluster_offset(data_cluster)
    for i in range(16):
        image.data[start + i] = (i * 3 + 1) & 0xFF
    write_off = free[len(entries)]
    image.data[write_off:write_off + 32] = image.make_entry(
        "WRTEST.DSK", 0x20, data_cluster, 16)
    image.data[write_off + 32:write_off + 64] = b"\0" * 32

    with open(image.path, "wb") as fp:
        fp.write(image.data)
    print("stale-LFN case written")


if __name__ == "__main__":
    main()