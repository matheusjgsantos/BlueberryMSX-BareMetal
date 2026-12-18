#!/usr/bin/env python3
"""Pi 4 input, audio, ALT+F10 capture and serial telemetry checks."""
import json
import re
import subprocess
import time

ROOT = "/home/opencode/MSX/BlueberryMSX-BareMetal"
HWLAB = ["bash", "tools/hwlab/hwlab"]
OUT = ROOT + "/test-images/2026-12-18-pi4-validation"


def control(command, timeout=6):
    out = subprocess.check_output(
        HWLAB + ["control", "--command", command, "--timeout", str(timeout)],
        cwd=ROOT, text=True)
    return json.loads(out).get("response", "")


def shot(label):
    out = subprocess.check_output(
        HWLAB + ["shot", "--device", "/dev/video0", "--size", "640x480",
                 "--warmup", "30", "--label", label],
        cwd=ROOT, text=True)
    obj, _ = json.JSONDecoder().raw_decode(out[out.index("{"):])
    return obj


results = {}
print("=== input", flush=True)
results["load_spmanbow"] = control("ROM ROMS/MSX2/SPMANBOW.ROM")
time.sleep(6)
results["input_before"] = control("VIDEO")
results["hold_space"] = control("HOLD SPACE 500")
time.sleep(2)
results["input_after"] = control("VIDEO")
results["input_shot"] = shot("pi4-input-spmanbow")

print("=== ALT+F10 capture", flush=True)
results["capture_request"] = control("SHOT")
time.sleep(4)
results["capture_video"] = control("VIDEO")

print("=== audio", flush=True)
results["load_zanac"] = control("ROM ROMS/MSX2/zanacex.rom")
time.sleep(6)
results["audio_video"] = control("VIDEO")
subprocess.run([
    "ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15",
    "matheusjgsantos@lattepanda.local",
    "sudo ffmpeg -hide_banner -loglevel error -f alsa -i hw:1,0 -t 5 "
    "-ac 2 -ar 48000 -y /tmp/pi4-game-audio.wav"
], check=True)
volume = subprocess.check_output([
    "ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15",
    "matheusjgsantos@lattepanda.local",
    "ffmpeg -hide_banner -i /tmp/pi4-game-audio.wav -af volumedetect -f null - 2>&1"
], text=True)
results["audio_volume"] = volume
print(volume, flush=True)

print("=== serial telemetry", flush=True)
results["reset"] = control("RESET")
out = subprocess.check_output(
    HWLAB + ["serial", "--seconds", "36", "--label", "pi4-audio-serial"],
    cwd=ROOT, text=True)
telemetry, _ = json.JSONDecoder().raw_decode(out[out.index("{"):])
results["serial_capture"] = telemetry
print(json.dumps(telemetry, indent=2), flush=True)

with open(OUT + "/post-check-results.json", "w") as f:
    json.dump(results, f, indent=2)
print("post checks complete", flush=True)