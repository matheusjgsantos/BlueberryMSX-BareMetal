#!/usr/bin/env python3
"""Hardware-lab agent for BlueberryMSX-BareMetal.

Runs ON the lab host (currently lattepanda.local) next to the Waveshare
CM board. The local wrapper (tools/hwlab/hwlab) pushes this file over SSH,
invokes one command per run and pulls the artifacts back into the repository.

Commands:
  discover                 JSON inventory of serial/video devices and holders
  serial                   passive UART capture with boot-milestone oracle
  control                  send one command over the emulator's UART/CDC channel
  shot                     one HDMI frame via ffmpeg (V4L2 MJPG)
  record                   short HDMI recording (MJPEG copied into Matroska)
  flash                    Circle serial-bootloader transfer (R / stream / g)

Safety:
  - `serial` and `shot` never write to the device; they only observe.
  - `control` sends one bounded command line and does not access SD storage.
  - `flash` and `flash-ihex` require explicit image/port arguments; they do not
    touch SD cards or release directories.
  - A busy device is reported as a clear error, never forced open.

Requires: Python 3 (termios serial backend), ffmpeg, v4l2-ctl (discover).
"""

import argparse
import base64
import datetime
import hashlib
import json
import os
import re
import select
import shutil
import subprocess
import sys
import termios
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


class SerialPort:
    """Minimal pyserial-compatible port built on termios/select.

    The lab hosts do not always have pyserial installed, and this only needs
    raw 8N1 + a bounded read timeout. Methods mirror the pyserial calls used
    by this agent: read, write, flush, reset_input_buffer, close."""

    def __init__(self, path, baud=115200, timeout=0.1):
        self.path = path
        self.timeout = timeout
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            speed = getattr(termios, "B%d" % int(baud))
        except AttributeError:
            os.close(self.fd)
            raise ValueError("unsupported baud rate: %s" % baud)
        attrs = termios.tcgetattr(self.fd)
        attrs[0] = 0                                # iflag: raw
        attrs[1] = 0                                # oflag: raw
        attrs[2] = termios.CS8 | termios.CLOCAL | termios.CREAD
        attrs[3] = 0                                # lflag: raw
        attrs[4] = speed
        attrs[5] = speed
        attrs[6][termios.VMIN] = 0
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)

    def read(self, size=4096):
        r, _, _ = select.select([self.fd], [], [], self.timeout)
        if not r:
            return b""
        try:
            return os.read(self.fd, size)
        except BlockingIOError:
            return b""

    def write(self, data):
        view = memoryview(data)
        while view:
            try:
                n = os.write(self.fd, view)
            except BlockingIOError:
                select.select([], [self.fd], [], 1.0)
                continue
            view = view[n:]
        return len(data)

    def flush(self):
        termios.tcdrain(self.fd)

    def reset_input_buffer(self):
        termios.tcflush(self.fd, termios.TCIFLUSH)

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None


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
    for tool in ("screen", "ffmpeg", "v4l2-ctl", "python3", "node",
                 "mcopy", "mdir", "rpiboot"):
        inv["tools"][tool] = shutil.which(tool)
    try:
        import serial  # noqa: F401 - optional, agent has its own termios port
        inv["tools"]["pyserial"] = serial.__version__
    except ImportError:
        inv["tools"]["pyserial"] = None
    inv["tools"]["serial_backend"] = "termios (built-in)"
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
    inv["usb_disks"] = _usb_disks()
    if inv["usb_disks"]:
        d = inv["usb_disks"][0]
        inv["usb_partitions"] = [p for p in sorted(os.listdir("/sys/block/" + d))
                                 if p.startswith(d)]
        boot = _boot_dev(d)
        inv["boot_readable"] = os.access(boot, os.R_OK)
        inv["boot_writable"] = os.access(boot, os.W_OK)
        inv["boot_access"] = "mtools" if (_mtools() and inv["boot_readable"]) \
            else "mount"
    emit(inv)


def cmd_serial(args):
    try:
        ser = SerialPort(args.port, args.baud, timeout=0.1)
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


def cmd_control(args):
    """Send one line-protocol command over the SLAVE CDC-ACM serial port."""
    command = args.command
    if args.command_b64:
        try:
            command = base64.b64decode(args.command_b64, validate=True).decode("utf-8")
        except Exception as exc:
            die("invalid base64 command: %s" % exc)
    if not command or len(command.encode("utf-8")) >= 256:
        die("command must be 1..255 UTF-8 bytes")
    if "\n" in command or "\r" in command:
        die("command must be a single line")
    try:
        ser = SerialPort(args.port, args.baud, timeout=0.1)
    except Exception as exc:
        die("cannot open control port (busy, missing, or not enumerated?): %s" % exc,
            port=args.port)
    try:
        parts = command.split()
        read_only = bool(parts) and parts[0].upper() in {
            "PING", "STATUS", "VDP", "PERF", "VIDEO", "PEEK", "HELP"
        }
        attempts = 3 if read_only else 1
        line = ""
        response = b""
        for attempt in range(1, attempts + 1):
            ser.reset_input_buffer()
            ser.write(command.encode("utf-8") + b"\r\n")
            ser.flush()
            response = b""
            line = b""
            deadline = time.monotonic() + args.timeout
            while time.monotonic() < deadline:
                chunk = ser.read(256)
                if chunk:
                    response += chunk
                    while b"\n" in response:
                        candidate, response = response.split(b"\n", 1)
                        candidate = candidate.rstrip(b"\r")
                        # Boot logs share the UART with the control protocol;
                        # command replies are the lines beginning with + or -ERR.
                        if candidate.startswith(b"+") or candidate.startswith(b"-ERR") \
                               or candidate.startswith(b"VIDEO:"):
                            line = candidate.decode("utf-8", "replace")
                            break
                    if line:
                        break
            if line or attempt == attempts:
                break
            # A read-only command is safe to repeat after a lost reply. Never
            # retry ROM/key/UI/reset actions: the first copy may have run even
            # though its response was lost.
            time.sleep(0.1)
        if not line:
            die("no protocol response before timeout", port=args.port,
                command=command, timeout_s=args.timeout, attempts=attempts,
                received=response.decode("utf-8", "replace")[-200:])
        emit({"ok": not line.startswith("-ERR"), "port": args.port,
              "command": command, "response": line, "attempts": attempt})
    finally:
        ser.close()


def cmd_relay(args):
    """Send one command to the lattepanda Arduino relay controller."""
    command = args.command or "STATUS"
    if args.command_b64:
        try:
            command = base64.b64decode(args.command_b64, validate=True).decode("ascii")
        except Exception as exc:
            die("invalid base64 relay command: %s" % exc)
    command = command.strip().upper()
    if not re.fullmatch(r"[A-Z0-9 ]{1,31}", command):
        die("relay command must be 1..31 ASCII letters, digits or spaces",
            command=command)
    try:
        # Opening the Arduino USB CDC port resets the board; give the sketch
        # time to come back and discard its unsolicited READY line.
        ser = SerialPort(args.port, args.baud, timeout=0.1)
    except Exception as exc:
        die("cannot open relay port (busy, missing, or not enumerated?): %s" % exc,
            port=args.port)
    try:
        time.sleep(0.6)
        ser.reset_input_buffer()
        ser.write(command.encode("ascii") + b"\r\n")
        ser.flush()
        response = b""
        line = ""
        deadline = time.monotonic() + args.timeout
        while time.monotonic() < deadline:
            chunk = ser.read(256)
            if not chunk:
                continue
            response += chunk
            while b"\n" in response:
                candidate, response = response.split(b"\n", 1)
                candidate = candidate.rstrip(b"\r")
                if candidate.startswith(b"+") or candidate.startswith(b"-ERR"):
                    line = candidate.decode("utf-8", "replace")
                    break
            if line:
                break
        if not line:
            die("no relay response before timeout", port=args.port,
                command=command, timeout_s=args.timeout,
                received=response.decode("utf-8", "replace")[-200:])
        emit({"ok": not line.startswith("-"), "port": args.port,
              "command": command, "response": line})
    finally:
        ser.close()


def _ffmpeg(args, extra):
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error",
           "-f", "v4l2", "-input_format", "mjpeg",
           "-video_size", args.size, "-framerate", "30",
           "-i", args.device] + extra + ["-y", args.out]
    # The recorder also uses this helper; allow the requested duration to
    # elapse before the subprocess watchdog fires (it used to time out at
    # exactly 120 s for a 120 s recording).
    timeout = max(120, int(getattr(args, "seconds", 0)) + 30)
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    if proc.returncode != 0:
        die("ffmpeg failed (device busy?): %s" % proc.stderr.strip(),
            device=args.device)
    return os.path.getsize(args.out)


def cmd_shot(args):
    # The UVC bridge emits black frames until it locks onto the HDMI signal,
    # so a plain single-frame grab always saves the black first frame. Decode
    # and discard --warmup frames (default 20) first, then keep the next one.
    warmup = max(0, args.warmup)
    extra = []
    if warmup:
        extra = ["-vf", "select=gte(n\\,%d)" % warmup]
    size = _ffmpeg(args, extra + ["-frames:v", "1"])
    emit(dict(ok=True, device=args.device, size=args.size,
              out=args.out, bytes=size, warmup=warmup))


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
    if not os.path.isfile(args.image):
        die("image not found: %s" % args.image)
    size = os.path.getsize(args.image)
    try:
        ser = SerialPort(args.port, args.baud, timeout=1.0)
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


def _ihex_records(data, base=0x8000, per=16):
    """Intel HEX records for a flat binary loaded at `base`.
    Emits an extended-linear-address record whenever the upper 16 bits
    change, then 16-byte data records, then the EOF record."""
    out = []
    cur_ela = None
    off = 0
    while off < len(data):
        addr = base + off
        ela = (addr >> 16) & 0xFFFF
        if ela != cur_ela:
            rec = bytes([2, 0, 0, 4, (ela >> 8) & 0xFF, ela & 0xFF])
            out.append(b":" + rec.hex().upper().encode()
                       + ("%02X" % ((-sum(rec)) & 0xFF)).encode() + b"\r\n")
            cur_ela = ela
        chunk = data[off:off + per]
        a16 = addr & 0xFFFF
        rec = bytes([len(chunk), (a16 >> 8) & 0xFF, a16 & 0xFF, 0]) + chunk
        out.append(b":" + rec.hex().upper().encode()
                   + ("%02X" % ((-sum(rec)) & 0xFF)).encode() + b"\r\n")
        off += len(chunk)
    out.append(b":00000001FF\r\n")
    return out


def cmd_flash_ihex(args):
    """Flash a raw kernel image to the Circle serial bootloader (IHEX-F).
    The board must already be running the bootloader from its SD card.
    Protocol: 256x0x80 + 'R' reset, wait for 'IHEX' banner, stream Intel
    HEX records, wait '#EOF:ok', send 'g' to launch. Uses ASCII hex mode
    (robust); the bootloader runs at --baud (must match its build)."""
    if not os.path.isfile(args.image):
        die("image not found: %s" % args.image)
    with open(args.image, "rb") as f:
        data = f.read()
    try:
        ser = SerialPort(args.port, args.baud, timeout=0.2)
    except Exception as exc:
        die("cannot open serial port (busy or missing?): %s" % exc,
            port=args.port)
    start = time.monotonic()

    def read_until(token, timeout):
        buf = b""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            chunk = ser.read(256)
            if chunk:
                buf += chunk
                if token in buf:
                    return buf
                if b"#ERR:" in buf:
                    die("bootloader error: %r" % buf.decode("utf-8", "replace"))
        die("timeout waiting for %r (got %r)"
            % (token, buf.decode("utf-8", "replace")))

    try:
        ser.reset_input_buffer()
        ser.write(b"\x80" * 256 + b"R")
        ser.flush()
        banner = read_until(b"IHEX", args.ready_timeout)
        fast = b"IHEX-F" in banner
        records = _ihex_records(data, args.base, args.record_size)
        for rec in records:
            ser.write(rec)
        ser.flush()
        read_until(b"#EOF:ok", args.eof_timeout)
        time.sleep(args.go_delay)
        ser.write(b"g")
        ser.flush()
    except Exception as exc:
        ser.close()
        die("flash failed: %s" % exc)
    ser.close()
    emit(dict(ok=True, image=args.image, port=args.port, baud=args.baud,
              bytes=len(data), records=len(records), fast_bootloader=fast,
              base="0x%X" % args.base,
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


def _mtools():
    """True when mtools is available for direct FAT access (no root)."""
    return bool(shutil.which("mcopy") and shutil.which("mdir"))


def _boot_dev(disk):
    return "/dev/%s1" % disk


def _mounts():
    try:
        with open("/proc/mounts") as f:
            return {line.split()[0] for line in f if line.split()}
    except OSError:
        return set()


def _card_disks_or_die():
    disks = _usb_disks()
    if len(disks) != 1:
        die("expected exactly one USB mass-storage disk (rpiboot), found %r"
            % disks)
    return disks[0], [p for p in sorted(os.listdir("/sys/block/" + disks[0]))
                      if p.startswith(disks[0])]


def _inspect_mtools(disk, boot):
    parts = [p for p in sorted(os.listdir("/sys/block/" + disk))
             if p.startswith(disk)]
    r = subprocess.run(["mdir", "-i", boot, "-b", "::"],
                       capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        die("mdir failed on %s: %s" % (boot, r.stderr.strip()))
    files = [ln.strip().replace("\\", "/") for ln in r.stdout.splitlines()
             if ln.strip()]
    config = None
    c = subprocess.run(["mcopy", "-i", boot, "::config.txt", "-"],
                       capture_output=True, timeout=60)
    if c.returncode == 0:
        config = c.stdout.decode("utf-8", "replace")
    emit(dict(ok=True, disk=disk, partitions=parts, boot_files=files,
              config_txt=config, access="mtools"))


def _inspect_mount(disk, boot):
    parts = [p for p in sorted(os.listdir("/sys/block/" + disk))
             if p.startswith(disk)]
    mnt = "/tmp/hwlab-card-inspect"
    os.makedirs(mnt, exist_ok=True)
    m = _sudo("mount", "-o", "ro", boot, mnt)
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
              config_txt=config, access="mount"))


def cmd_card_inspect(_args):
    disk, _parts = _card_disks_or_die()
    boot = _boot_dev(disk)
    if _mtools() and os.access(boot, os.R_OK):
        _inspect_mtools(disk, boot)
    else:
        _inspect_mount(disk, boot)


def _sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _deploy_mtools(boot, pairs):
    import tempfile
    results = []
    for src, dst in pairs:
        r = subprocess.run(["mcopy", "-i", boot, "-o", "-p", src, "::" + dst],
                           capture_output=True, text=True, timeout=300)
        if r.returncode != 0:
            die("mcopy failed for %s: %s" % (dst, r.stderr.strip()))
        with tempfile.TemporaryDirectory(prefix="hwlab-verify") as td:
            back = os.path.join(td, dst)
            b = subprocess.run(["mcopy", "-i", boot, "::" + dst, back],
                               capture_output=True, text=True, timeout=300)
            if b.returncode != 0:
                die("verify read-back failed for %s: %s"
                    % (dst, b.stderr.strip()))
            h_src = _sha256_file(src)
            h_dst = _sha256_file(back)
            nbytes = os.path.getsize(back)
        if h_src != h_dst:
            die("verify failed for %s" % dst)
        results.append(dict(dst=dst, bytes=nbytes, sha256=h_dst))
    os.sync()
    return results


def _deploy_mount(boot, pairs):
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
    return results


def cmd_card_provision(args):
    """Explicitly provision both card partitions for a development boot.

    Unlike card-deploy (which is boot-partition-only), this command may write
    the data partition. It is limited to plain file names in the root of each
    partition, refuses mounted targets, and verifies every file by SHA-256.
    """
    disk, parts = _card_disks_or_die()
    boot = _boot_dev(disk)
    data = "/dev/%s2" % disk
    if (disk + "2") not in parts:
        die("data partition not found on %s" % disk)
    if boot in _mounts() or data in _mounts():
        die("card partitions are mounted; unmount before provisioning")

    def pairs(specs, label):
        result = []
        for spec in specs:
            src, _, dst = spec.partition(":")
            if not dst:
                dst = os.path.basename(src)
            if not os.path.isfile(src):
                die("%s source file not found: %s" % (label, src))
            if not dst or "/" in dst or dst in (".", "..", "BIOS"):
                die("%s destination must be a plain file name: %s" % (label, dst))
            result.append((src, dst))
        return result

    boot_pairs = pairs(args.boot_pair, "boot")
    data_pairs = pairs(args.data_pair, "data")
    use_mtools = _mtools() and os.access(boot, os.R_OK | os.W_OK) \
        and os.access(data, os.R_OK | os.W_OK)
    if use_mtools:
        boot_results = _deploy_mtools(boot, boot_pairs)
        data_results = _deploy_mtools(data, data_pairs)
        access = "mtools"
    else:
        boot_results = _deploy_mount(boot, boot_pairs)
        data_results = _deploy_mount(data, data_pairs)
        access = "mount"
    emit(dict(ok=True, disk=disk, access=access,
              boot=boot_results, data=data_results))


def cmd_card_deploy(args):
    disk, _parts = _card_disks_or_die()
    boot = _boot_dev(disk)
    if boot in _mounts():
        die("boot partition already mounted: %s" % boot)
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
    if _mtools() and os.access(boot, os.R_OK | os.W_OK):
        results = _deploy_mtools(boot, pairs)
        emit(dict(ok=True, disk=disk, written=results, access="mtools"))
    else:
        results = _deploy_mount(boot, pairs)
        emit(dict(ok=True, disk=disk, written=results, access="mount"))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("discover")
    sub.add_parser("card-inspect")

    p = sub.add_parser("card-deploy")
    p.add_argument("--pair", action="append", required=True,
                   metavar="SRC:DST", help="host file : card boot-partition name")

    p = sub.add_parser("card-provision")
    p.add_argument("--boot-pair", action="append", required=True,
                   metavar="SRC:DST", help="host file : boot-partition file name")
    p.add_argument("--data-pair", action="append", required=True,
                   metavar="SRC:DST", help="host file : data-partition file name")

    p = sub.add_parser("serial")
    p.add_argument("--port", required=True)
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--seconds", type=float, default=30.0)
    p.add_argument("--until", default=None,
                   help="stop early when a log line matches this regex")
    p.add_argument("--out", required=True, help="output basename")

    p = sub.add_parser("control")
    p.add_argument("--port", default="/dev/ttyACM0")
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--timeout", type=float, default=3.0)
    p.add_argument("--command")
    p.add_argument("--command-b64")

    p = sub.add_parser("relay")
    p.add_argument("--port",
                   default="/dev/serial/by-id/usb-Arduino_LLC_Arduino_Micro-if00")
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--timeout", type=float, default=3.0)
    p.add_argument("--command")
    p.add_argument("--command-b64")

    p = sub.add_parser("shot")
    p.add_argument("--device", default="/dev/video0")
    p.add_argument("--size", default="1280x720")
    p.add_argument("--warmup", type=int, default=20,
                   help="frames to decode and discard before saving")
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

    p = sub.add_parser("flash-ihex")
    p.add_argument("--image", required=True)
    p.add_argument("--port", required=True)
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--base", type=lambda x: int(x, 0), default=0x8000)
    p.add_argument("--record-size", type=int, default=16)
    p.add_argument("--ready-timeout", type=float, default=15.0)
    p.add_argument("--eof-timeout", type=float, default=120.0)
    p.add_argument("--go-delay", type=float, default=0.2)

    args = ap.parse_args()
    {"discover": cmd_discover, "serial": cmd_serial, "control": cmd_control,
     "relay": cmd_relay, "shot": cmd_shot,
     "record": cmd_record, "flash": cmd_flash, "flash-ihex": cmd_flash_ihex,
     "card-inspect": cmd_card_inspect, "card-deploy": cmd_card_deploy,
     "card-provision": cmd_card_provision}[args.cmd](args)


if __name__ == "__main__":
    main()
