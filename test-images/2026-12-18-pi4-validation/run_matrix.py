#!/usr/bin/env python3
"""Pi 4 hardware smoke matrix; records UART state and FPS per workload."""
import json
import re
import subprocess
import time

ROOT = "/home/opencode/MSX/BlueberryMSX-BareMetal"
HWLAB = ["bash", "tools/hwlab/hwlab"]


def control(command, timeout=6):
    out = subprocess.check_output(
        HWLAB + ["control", "--command", command, "--timeout", str(timeout)],
        cwd=ROOT, text=True)
    data = json.loads(out)
    return data.get("response", "")


def perf():
    return control("PERF")


def shot(label):
    out = subprocess.check_output(
        HWLAB + ["shot", "--device", "/dev/video0", "--size", "640x480",
                 "--warmup", "30", "--label", label],
        cwd=ROOT, text=True)
    obj, _ = json.JSONDecoder().raw_decode(out[out.index("{"):])
    return obj


def measure_fps(seconds=8):
    perf()
    start = time.monotonic()
    time.sleep(seconds)
    result = perf()
    elapsed = time.monotonic() - start
    frames = int(re.search(r"frames=(\d+)", result).group(1))
    return round(frames / elapsed, 2), result


workloads = [
    ("vdp512", "VDP_512.ROM", ["C100"]),
    ("vdpinterlace", "VDP_INTERLACE.ROM", ["C100", "C101", "C103"]),
    ("vdpcommand", "VDP_COMMAND.ROM", ["C100"]),
    ("vdpregsplit", "VDP_REG_SPLIT.ROM", []),
    ("zanacex", "zanacex.rom", []),
    ("spmanbow", "SPMANBOW.ROM", []),
    ("aleste", "ALESTE.ROM", []),
    ("xevious", "XEVIOUS.ROM", []),
    ("xgr1trial", "XGR1Trial.rom", []),
    ("brunilda", "brunilda.rom", []),
    ("gradius", "GRADIUS.ROM", []),
    ("nemesis3", "NEMESIS3.ROM", []),
]

results = []
with open(ROOT + "/test-images/2026-12-18-pi4-validation/matrix-results.jsonl", "w") as f:
    pass
for label, rom, markers in workloads:
    print("===", label, rom, flush=True)
    entry = {"label": label, "rom": rom}
    entry["load"] = control("ROM " + rom)
    time.sleep(6)
    entry["status"] = control("STATUS")
    entry["video"] = control("VIDEO")
    entry["vdp"] = control("VDP")
    entry["markers"] = {m: control("PEEK " + m) for m in markers}
    fps, perf_line = measure_fps()
    entry["fps"] = fps
    entry["perf"] = perf_line
    entry["shot"] = shot("pi4-" + label)
    print(json.dumps(entry, indent=2), flush=True)
    results.append(entry)
    with open(ROOT + "/test-images/2026-12-18-pi4-validation/matrix-results.jsonl", "a") as f:
        f.write(json.dumps(entry) + "\n")

with open(ROOT + "/test-images/2026-12-18-pi4-validation/matrix-results.json", "w") as f:
    json.dump(results, f, indent=2)
print("matrix complete", len(results))