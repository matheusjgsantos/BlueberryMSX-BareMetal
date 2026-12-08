#!/usr/bin/env python3
"""Slow, chunked reimplementation of the raspberrypi/usbboot protocol.

The stock rpiboot writes files in back-to-back 16 KiB bulk URBs. On a
Raspberry Pi 3 host (dwc_otg) sustained full-speed bulk transfers through
the onboard hub can wedge the controller ("Timed out waiting for FSM NP
transfer to complete"), failing start.elf while small bootcode.bin passes.

This server speaks the same protocol but sends bulk data in small chunks
with an inter-chunk delay, giving the host FSM time to complete:

  stage 1 (boot ROM, iSerialNumber 0/3):
    control(vendor OUT, len=24) + bulk[24-byte boot_message]
    control(vendor OUT, len=N)  + bulk[bootcode.bin in chunks]
    sleep 1; control(vendor IN, 4) -> retcode (0 = ok)
  stage 2 (bootcode file server, other iSerialNumber):
    control(vendor IN, 260) -> {int command; char fname[256]}
      0 GetFileSize: control(vendor OUT, len=size) or len=0 if missing
      1 ReadFile:    control(vendor OUT, len=size) + bulk[file in chunks]
      2 Done / empty fname: exit

After the server finishes, the mass-storage firmware enumerates the target
SD card as /dev/sdX. Runs on the lab host; requires python3-usb and root
(or plugdev access to the boot device).
"""

import argparse
import json
import os
import struct
import sys
import time

import usb.core
import usb.util

VID = 0x0A5C
PIDS = (0x2763, 0x2764, 0x2711, 0x2712)
MAX_PATH = 256


def log(msg):
    print(msg, flush=True)


def find_device():
    for dev in usb.core.find(find_all=True, idVendor=VID):
        if dev.idProduct in PIDS:
            return dev
    return None


def ep_write(dev, out_ep, data, chunk, delay):
    data = data or b""
    n = len(data)
    dev.ctrl_transfer(0x40, 0, n & 0xFFFF, n >> 16, 0, 1000)
    sent = 0
    while sent < n:
        piece = data[sent:sent + chunk]
        try:
            wrote = dev.write(out_ep, piece, 5000)
        except usb.core.USBError as exc:
            log("bulk write failed at offset %d/%d (chunk=%d): %s"
                % (sent, n, chunk, exc))
            raise
        if wrote != len(piece):
            raise IOError("short bulk write at %d: %d != %d"
                          % (sent, wrote, len(piece)))
        sent += wrote
        if sent % 4096 < chunk:
            log("  ...%d/%d bytes" % (sent, n))
        if delay:
            time.sleep(delay)
    return sent


def ep_read(dev, n, timeout=20000):
    return bytes(dev.ctrl_transfer(0xC0, 0, n & 0xFFFF, n >> 16, n, timeout))


def open_dev(dev):
    cfg = dev.get_active_configuration()
    if cfg.bNumInterfaces == 1:
        interface, out_ep = 0, 1
    else:
        interface, out_ep = 1, 3
    if dev.is_kernel_driver_active(interface):
        dev.detach_kernel_driver(interface)
    usb.util.claim_interface(dev, interface)
    return out_ep, interface


def check_file(directory, fname):
    if ".." in fname:
        return None
    for path in (os.path.join(directory, "2710", fname),
                 os.path.join(directory, fname)):
        if os.path.isfile(path):
            return path
    return None


def stage1(dev, out_ep, directory, chunk, delay):
    path = check_file(directory, "bootcode.bin")
    if not path:
        raise IOError("bootcode.bin not found in %s" % directory)
    with open(path, "rb") as f:
        code = f.read()
    msg = struct.pack("<i", len(code)) + b"\x00" * 20
    ep_write(dev, out_ep, msg, chunk, delay)
    log("bootcode.bin: %d bytes" % len(code))
    ep_write(dev, out_ep, code, chunk, delay)
    time.sleep(1)
    try:
        ret = ep_read(dev, 4)
    except usb.core.USBError:
        log("device disconnected after bootcode (normal)")
        return 0
    if len(ret) != 4:
        raise IOError("bad bootloader status (%d bytes)" % len(ret))
    code_ret = struct.unpack("<i", ret)[0]
    log("bootcode status: 0x%x" % code_ret)
    return code_ret


def file_server(dev, out_ep, directory, chunk, delay, deadline):
    fp = None
    while time.monotonic() < deadline:
        try:
            raw = ep_read(dev, 4 + MAX_PATH)
        except usb.core.USBError as exc:
            log("read error: %s" % exc)
            if exc.errno in (5, 19):
                log("device gone; will reopen")
                return
            time.sleep(1)
            continue
        if len(raw) != 4 + MAX_PATH:
            raise IOError("incomplete file server message (%d)" % len(raw))
        command, fname = struct.unpack("<i%ds" % MAX_PATH, raw)
        fname = fname.split(b"\x00", 1)[0].decode("utf-8", "replace")
        if not fname:
            ep_write(dev, out_ep, b"", chunk, delay)
            return "done"
        if command == 0:
            if fp:
                fp.close()
            path = check_file(directory, fname)
            fp = open(path, "rb") if path else None
            if fp:
                size = os.path.getsize(path)
                log("GetFileSize %s = %d" % (fname, size))
                dev.ctrl_transfer(0x40, 0, size & 0xFFFF, size >> 16, 0, 1000)
            else:
                log("Cannot open file %s" % fname)
                ep_write(dev, out_ep, b"", chunk, delay)
        elif command == 1:
            if fp:
                data = fp.read()
                fp.close()
                fp = None
                log("ReadFile %s: %d bytes (chunk=%d delay=%.3fs)"
                    % (fname, len(data), chunk, delay))
                sent = ep_write(dev, out_ep, data, chunk, delay)
                if sent != len(data):
                    raise IOError("incomplete file write")
                log("sent %s ok" % fname)
            else:
                ep_write(dev, out_ep, b"", chunk, delay)
        elif command == 2:
            log("Done")
            return "done"
        else:
            raise IOError("unknown command %d" % command)
    if fp:
        fp.close()
    return "timeout"


def wait_msd(seconds=20):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        for name in sorted(os.listdir("/sys/block")):
            if name.startswith("sd"):
                link = os.readlink("/sys/block/" + name)
                if "/usb" in link:
                    return name
        time.sleep(0.5)
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dir", default="/usr/share/rpiboot/msd")
    ap.add_argument("--chunk", type=int, default=1024)
    ap.add_argument("--delay", type=float, default=0.002)
    ap.add_argument("--timeout", type=float, default=120.0)
    args = ap.parse_args()
    deadline = time.monotonic() + args.timeout
    last_serial = None
    while time.monotonic() < deadline:
        dev = find_device()
        if dev is None:
            time.sleep(0.5)
            continue
        serial_idx = dev.iSerialNumber
        if serial_idx == last_serial:
            time.sleep(0.5)
            continue
        out_ep, iface = open_dev(dev)
        try:
            if serial_idx in (0, 3):
                log("stage 1: sending bootcode.bin")
                ret = stage1(dev, out_ep, args.dir, args.chunk, args.delay)
                if ret != 0:
                    raise IOError("bootcode rejected: 0x%x" % ret)
            else:
                log("stage 2: file server")
                status = file_server(dev, out_ep, args.dir, args.chunk,
                                     args.delay, deadline)
                if status != "done":
                    log("file server ended: %s; reopening" % status)
                    last_serial = None
                    continue
                log("file server done; waiting for mass storage")
                disk = wait_msd()
                print(json.dumps(dict(ok=bool(disk), disk=disk)))
                return 0 if disk else 2
        except (usb.core.USBError, IOError) as exc:
            log("ERROR: %s" % exc)
            print(json.dumps(dict(ok=False, error=str(exc))))
            return 2
        finally:
            try:
                usb.util.release_interface(dev, iface)
            except usb.core.USBError:
                pass
            usb.util.dispose_resources(dev)
        last_serial = serial_idx
        time.sleep(1)
    log("timeout waiting for device")
    print(json.dumps(dict(ok=False, error="timeout")))
    return 2


if __name__ == "__main__":
    sys.exit(main())