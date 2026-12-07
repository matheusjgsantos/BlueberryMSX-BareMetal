#!/usr/bin/env python3
"""Hardware-lab agent for BlueberryMSX-BareMetal.

Runs ON the lab host (raspberrypi3b.local) next to the Waveshare CM board.
The local wrapper (tools/hwlab/hwlab) pushes this file over SSH, invokes one
command per run and pulls the artifacts back into the repository.

Commands:
  discover                 JSON inventory of serial/video devices and holders
  serial                   passive UART capture with boot-milestone oracle
  shot                     one HDMI frame via ffmpeg (V4L2 MJPG)
  record                   short HDMI recording (MJPEG copied into Matroska)
  flash                    Circle serial-bootloader transfer (R / stream / g)

Safety:
  - `serial` and `shot` never write to the device; they only observe.
  - `flash` is the only command that transmits, and it requires an explicit
    --port and --image. It never touches SD cards or release directories.
  - A busy device is reported as a clear error, never forced open.

Requires: python3, python3-serial (pyserial), ffmpeg, v4l2-ctl (discover).
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time

# Boot milestones in expected order, matched against UART log lines.
# Sources: src/app/kernel.cpp BootStatus()/LogLine(), src/app/msx_task.cpp.
MILESTONES = [
    ("boot_banner",     r"Circle \d+ started"),
    ("video_ready",     r"boot: video boot status ready"),
    ("machine_created", r"boot: machine created"),
    ("cbios_loaded",    r"boot: C-BIOS loaded"),
    ("cartridge_ready", r"boot: cartridge ready"),
    ("core_released",   r"boot: releasing emulation core"),
    ("first_frame",     r"BOOT: MSX task produced first frame"),
    ("capture_written", r"UI: capture files written"),
]
FATALS = [r"FATAL", r"Kernel panic", r"kernel halted"]


def emit(obj):
    print(json.dumps(obj, indent=2, sort_keys=True))


def die(msg, **extra):
    emit(dict(ok=False, error=msg, **extra))
    sys.exit(2)


def cmd_discover(_args):
    inv = {
        "ok": True,
        "host": os.uname().nodename,
        "kernel": os.uname().release,
        "time": datetime.datetime.now().isoformat(timespec="seconds"),
        "serial_links": {},
        "video_devices": [],
        "holders": {},
        "tools": {},
    }
    for base in ("/dev/serial/by-id", "/dev/serial/by-path"):
        if os.path.isdir(base):
            for name in sorted(os.listdir(base)):
                p = os.path.join(base, name)
                inv["serial_links"][p] = os.path.realpath(p)
    for tool in ("screen", "ffmpeg", "v4l2-ctl", "python3", "node"):
        inv["tools"][tool] = shutil.which(tool)
    try:
        import serial
        inv["tools"]["pyserial"] = serial.__version__
    except ImportError:
        inv["tools"]["pyserial"] = None
    if shutil.which("v4l2-ctl"):
        out = subprocess.run(["v4l2-ctl", "--list-devices"],
                             capture_output=True, text=True, timeout=15)
        inv["video_devices"] = out.stdout.strip().splitlines()
    for dev in sorted(
        ["/dev/" + n for n in os.listdir("/dev")
         if n.startswith(("ttyUSB", "ttyACM"))] + ["/dev/video0"]
    ):
        if not os.path.exists(dev):
            continue
        f = subprocess.run(["fuser", dev], capture_output=True, text=True,
                           timeout=10)
        pids = (f.stdout + f.stderr).split()
        inv["holders"][dev] = [p for p in pids if p.isdigit()]
    emit(inv)


def cmd_serial(args):
    try:
        import serial
    except ImportError:
        die("pyserial is not installed on the lab host")
    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.1)
    except Exception as exc:
        die("cannot open serial port (busy or missing?): %s" % exc,
            port=args.port)
    raw_path = args.out + ".bin"
    log_path = args.out + ".log"
    json_path = args.out + ".json"
    until = re.compile(args.until) if args.until else None
    fatal_res = [re.compile(p) for p in FATALS]
    milestone_res = [(n, re.compile(p)) for n, p in MILESTONES]
    found = {}
    fatals = []
    nbytes = 0
    nlines = 0
    buf = b""
    start = time.monotonic()
    deadline = start + args.seconds
    matched = False
    with open(raw_path, "wb") as raw, open(log_path, "w") as log:
        while time.monotonic() < deadline:
            data = ser.read(4096)
            if not data:
                if matched:
                    break
                continue
            raw.write(data)
            raw.flush()
            nbytes += len(data)
            buf += data
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                text = line.decode("utf-8", "replace").rstrip("\r")
                elapsed = time.monotonic() - start
                log.write("%8.3f %s\n" % (elapsed, text))
                log.flush()
                nlines += 1
                for name, rx in milestone_res:
                    if name not in found and rx.search(text):
                        found[name] = round(elapsed, 3)
                for rx in fatal_res:
                    if rx.search(text):
                        fatals.append(text)
                if until and until.search(text):
                    matched = True
            if matched:
                break
        if buf:
            text = buf.decode("utf-8", "replace").rstrip("\r")
            log.write("%8.3f %s\n" % (time.monotonic() - start, text))
            nlines += 1
            for name, rx in milestone_res:
                if name not in found and rx.search(text):
                    found[name] = round(time.monotonic() - start, 3)
            if until and until.search(text):
                matched = True
    ser.close()
    summary = {
        "ok": True,
        "port": args.port,
        "baud": args.baud,
        "seconds_requested": args.seconds,
        "duration_s": round(time.monotonic() - start, 3),
        "bytes": nbytes,
        "lines": nlines,
        "until": args.until,
        "until_matched": matched,
        "exit": "until" if matched else "timeout",
        "milestones": found,
        "fatals": fatals,
        "raw": raw_path,
        "log": log_path,
    }
    with open(json_path, "w") as f:
        json.dump(summary, f, indent=2, sort_keys=True)
    emit(summary)


def _ffmpeg(args, extra):
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error",
           "-f", "v4l2", "-input_format", "mjpeg",
           "-video_size", args.size, "-framerate", "30",
           "-i", args.device] + extra + ["-y", args.out]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    if proc.returncode != 0:
        die("ffmpeg failed (device busy?): %s" % proc.stderr.strip(),
            device=args.device)
    return os.path.getsize(args.out)


def cmd_shot(args):
    size = _ffmpeg(args, ["-frames:v", "1"])
    emit(dict(ok=True, device=args.device, size=args.size,
              out=args.out, bytes=size))


def cmd_record(args):
    size = _ffmpeg(args, ["-t", str(args.seconds), "-c:v", "copy"])
    emit(dict(ok=True, device=args.device, seconds=args.seconds,
              out=args.out, bytes=size))


def cmd_flash(args):
    """Circle legacy serial-bootloader protocol (circle/tools/flasher.py):
    send 'R', stream the raw kernel image, then 'g' to launch it.
    The target must already be running the Circle bootloader from its SD
    card. This does NOT work against a board running the emulator; reset
    into the bootloader first."""
    try:
        import serial
    except ImportError:
        die("pyserial is not installed on the lab host")
    if not os.path.isfile(args.image):
        die("image not found: %s" % args.image)
    size = os.path.getsize(args.image)
    try:
        ser = serial.Serial(args.port, args.baud, timeout=1)
    except Exception as exc:
        die("cannot open serial port (busy or missing?): %s" % exc,
            port=args.port)
    start = time.monotonic()
    block = max(1, args.baud // 5)
    sent = 0
    try:
        with open(args.image, "rb") as f:
            ser.write(b"R")
            while True:
                data = f.read(block)
                if not data:
                    break
                ser.write(data)
                sent += len(data)
            ser.flush()
            time.sleep(args.go_delay)
            ser.write(b"g")
            ser.flush()
    except Exception as exc:
        ser.close()
        die("transfer failed after %d bytes: %s" % (sent, exc))
    ser.close()
    emit(dict(ok=True, image=args.image, port=args.port, baud=args.baud,
              bytes=sent, expected=size,
              duration_s=round(time.monotonic() - start, 3)))


def _usb_disks():
    """Block devices behind USB (the rpiboot-exposed target SD card).
    NEVER returns the host's own mmcblk0: only sd* with a USB sysfs path."""
    disks = []
    for name in sorted(os.listdir("/sys/block")):
        if not name.startswith("sd"):
            continue
        try:
            link = os.readlink("/sys/block/" + name)
        except OSError:
            continue
        if "/usb" in link:
            disks.append(name)
    return disks


def _sudo(*cmd):
    return subprocess.run(["sudo", "-n"] + list(cmd),
                          capture_output=True, text=True, timeout=60)


def cmd_card_inspect(_args):
    disks = _usb_disks()
    if len(disks) != 1:
        die("expected exactly one USB mass-storage disk (rpiboot), found %r"
            % disks)
    disk = disks[0]
    parts = [p for p in sorted(os.listdir("/sys/block/" + disk))
             if p.startswith(disk)]
    mnt = "/tmp/hwlab-card-inspect"
    os.makedirs(mnt, exist_ok=True)
    m = _sudo("mount", "-o", "ro", "/dev/%s1" % disk, mnt)
    if m.returncode != 0:
        die("cannot mount boot partition read-only: %s" % m.stderr.strip())
    files = []
    config = None
    try:
        for root, dirs, names in os.walk(mnt):
            dirs[:] = [d for d in dirs if d not in ("BIOS", "MSX", "capture")]
            for n in sorted(names):
                rel = os.path.relpath(os.path.join(root, n), mnt)
                files.append(rel)
        cfg = os.path.join(mnt, "config.txt")
        if os.path.isfile(cfg):
            with open(cfg) as f:
                config = f.read()
    finally:
        _sudo("umount", mnt)
        os.rmdir(mnt)
    emit(dict(ok=True, disk=disk, partitions=parts, boot_files=files,
              config_txt=config))


def cmd_card_deploy(args):
    disks = _usb_disks()
    if len(disks) != 1:
        die("expected exactly one USB mass-storage disk (rpiboot), found %r"
            % disks)
    disk = disks[0]
    boot = "/dev/%s1" % disk
    with open("/proc/mounts") as f:
        for line in f:
            if line.split()[0] == boot:
                die("boot partition already mounted: %s" % line.strip())
    pairs = []
    for spec in args.pair:
        src, _, dst = spec.partition(":")
        if not dst:
            dst = os.path.basename(src)
        if not os.path.isfile(src):
            die("source file not found: %s" % src)
        if "/" in dst or dst in (".", ".."):
            die("destination must be a plain file name: %s" % dst)
        pairs.append((src, dst))
    mnt = "/tmp/hwlab-card-deploy"
    os.makedirs(mnt, exist_ok=True)
    m = _sudo("mount", boot, mnt)
    if m.returncode != 0:
        die("cannot mount boot partition: %s" % m.stderr.strip())
    results = []
    try:
        for src, dst in pairs:
            target = os.path.join(mnt, dst)
            shutil.copyfile(src, target)
            h_src = hashlib.sha256(open(src, "rb").read()).hexdigest()
            h_dst = hashlib.sha256(open(target, "rb").read()).hexdigest()
            if h_src != h_dst:
                die("verify failed for %s" % dst)
            results.append(dict(dst=dst, bytes=os.path.getsize(target),
                                sha256=h_dst))
        s = _sudo("sync")
        if s.returncode != 0:
            die("sync failed: %s" % s.stderr.strip())
    finally:
        _sudo("umount", mnt)
        os.rmdir(mnt)
    emit(dict(ok=True, disk=disk, written=results))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("discover")
    sub.add_parser("card-inspect")

    p = sub.add_parser("card-deploy")
    p.add_argument("--pair", action="append", required=True,
                   metavar="SRC:DST", help="host file : card boot-partition name")

    p = sub.add_parser("serial")
    p.add_argument("--port", required=True)
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--seconds", type=float, default=30.0)
    p.add_argument("--until", default=None,
                   help="stop early when a log line matches this regex")
    p.add_argument("--out", required=True, help="output basename")

    p = sub.add_parser("shot")
    p.add_argument("--device", default="/dev/video0")
    p.add_argument("--size", default="1280x720")
    p.add_argument("--out", required=True)

    p = sub.add_parser("record")
    p.add_argument("--device", default="/dev/video0")
    p.add_argument("--size", default="1280x720")
    p.add_argument("--seconds", type=float, default=10.0)
    p.add_argument("--out", required=True)

    p = sub.add_parser("flash")
    p.add_argument("--image", required=True)
    p.add_argument("--port", required=True)
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--go-delay", type=float, default=1.0)

    args = ap.parse_args()
    {"discover": cmd_discover, "serial": cmd_serial, "shot": cmd_shot,
     "record": cmd_record, "flash": cmd_flash,
     "card-inspect": cmd_card_inspect, "card-deploy": cmd_card_deploy}[args.cmd](args)


if __name__ == "__main__":
    main()