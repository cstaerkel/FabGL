#!/usr/bin/env python3
"""Run isolated Xtensa firmware under Espressif QEMU; never report board FPS."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import sys
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--qemu", required=True, help="Espressif qemu-system-xtensa executable")
parser.add_argument("--runs", type=int, default=3)
parser.add_argument("--output", type=Path, default=Path(".build/esp-qemu/results"))
args = parser.parse_args()
if not 1 <= args.runs <= 10:
    parser.error("--runs must be between 1 and 10")
root = Path(__file__).resolve().parents[1]
source_commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()
source_dirty = bool(subprocess.check_output(["git", "status", "--porcelain"], cwd=root))
output = args.output.resolve()
output.mkdir(parents=True, exist_ok=True)
qemu = str(Path(args.qemu).resolve())
version = subprocess.check_output([qemu, "--version"], text=True).splitlines()[0]
machines = subprocess.check_output([qemu, "-machine", "help"], text=True)
if not any(line.startswith("esp32 ") for line in machines.splitlines()):
    raise SystemExit("Use Espressif's QEMU fork: this QEMU has no esp32 machine.")
pio = shutil.which("pio") or str(Path(sys.executable).with_name("pio"))
subprocess.run([pio, "run", "-e", "microdos-benchmark"], cwd=root, check=True)
core = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
build = root / ".pio/build/microdos-benchmark"
base = output / "benchmark-flash.bin"
subprocess.run([
    sys.executable, str(core / "packages/tool-esptoolpy/esptool.py"), "--chip", "esp32", "merge_bin",
    "-o", str(base), "--fill-flash-size", "4MB",
    "0x1000", str(build / "bootloader.bin"), "0x8000", str(build / "partitions.bin"),
    "0xe000", str(core / "packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"),
    "0x10000", str(build / "firmware.bin"),
], check=True)
records = []
for run in range(args.runs):
    flash = output / "run-flash.bin"
    serial = output / f"run-{run + 1}.log"
    serial.write_bytes(b"")
    shutil.copyfile(base, flash)
    command = [qemu, "-M", "esp32", "-m", "4M", "-drive", f"file={flash},if=mtd,format=raw",
               "-display", "none", "-serial", f"file:{serial}", "-monitor", "none", "-nic", "none",
               "-icount", "shift=0,align=off,sleep=off"]
    with (output / f"qemu-{run + 1}.log").open("wb") as diagnostics:
        process = subprocess.Popen(command, stdout=diagnostics, stderr=subprocess.STDOUT)
        deadline = time.monotonic() + 55
        try:
            while process.poll() is None and time.monotonic() < deadline:
                text = serial.read_text(errors="replace")
                if "MICRODOS_QEMU_BENCH_END" in text or "BENCH_ERROR" in text:
                    break
                time.sleep(0.1)
        finally:
            process.terminate()
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
    text = serial.read_text(errors="replace")
    if "MICRODOS_QEMU_BENCH_END" not in text or "BENCH_ERROR" in text:
        raise SystemExit(f"Benchmark failed or timed out; inspect {serial}")
    measurements = {}
    for line in text.splitlines():
        if not line.startswith(("rep_", "mode12_decode_", "opl2_")):
            continue
        parts = line.split(",")
        measurements[parts[0]] = {parts[i]: float(parts[i + 1]) for i in range(1, len(parts), 2)}
    if len(measurements) != 5:
        raise SystemExit(f"Missing benchmark records in {serial}")
    records.append(measurements)
    print(f"QEMU run {run + 1}: {json.dumps(measurements)}", flush=True)
medians = {workload: {key: statistics.median(run[workload][key] for run in records)
                      for key in values} for workload, values in records[0].items()}
report = {
    "scope": "Isolated ESP32/Xtensa CPU code; not full MicroDOS and not real hardware timing/FPS",
    "qemu": version, "timer_model": "-icount shift=0,align=off,sleep=off; virtual instruction-based time",
    "host": platform.platform(), "source_commit": source_commit,
    "source_tree_dirty": source_dirty,
    "firmware_sha256": hashlib.sha256((build / "firmware.bin").read_bytes()).hexdigest(),
    "runs": records, "medians": medians,
}
(output / "results.json").write_text(json.dumps(report, indent=2) + "\n")
print(f"Results: {output / 'results.json'}")
