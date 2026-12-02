#!/usr/bin/env python3
"""Build and run device/CPU tests with host compilers; no ESP32 required."""
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
test = root / "tests/pcemulator"
example = root / "examples/VGA/PCEmulator"
build = root / ".build/pcemulator"
build.mkdir(parents=True, exist_ok=True)
cc, cxx = os.environ.get("CC", "cc"), os.environ.get("CXX", "c++")
sanitize = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if "--sanitize" in sys.argv else []
os.environ.setdefault("UBSAN_OPTIONS", "halt_on_error=1")

def run(args):
    subprocess.run([str(x) for x in args], cwd=root, check=True)

objects = []
for source in (example / "src/emu8950").glob("*.c"):
    obj = build / (source.stem + ".o")
    run([cc, "-std=c99", "-O2", *sanitize, "-c", source, "-o", obj])
    objects.append(obj)
run([cxx, "-std=c++17", "-O2", "-pthread", *sanitize, "-I", example, "-I", root / "src",
     test / "devices.cpp", example / "pcaudio.cpp", *objects, "-o", build / "devices"])
run([build / "devices"])
# The upstream 8086 uses unaligned little-endian word accesses by design.
run([cxx, "-std=c++17", "-O2", *sanitize, "-fno-sanitize=alignment",
     "-Wno-unknown-pragmas", "-I", test / "stubs", "-I", root / "src",
     test / "cpu.cpp", root / "src/emudevs/i8086.cpp", "-o", build / "cpu"])
run([build / "cpu"])
run([cxx, "-std=c++17", "-O2", *sanitize, "-fno-sanitize=alignment",
     "-Wno-unknown-pragmas", "-I", test / "stubs", "-I", root / "src", "-I", example,
     test / "bios.cpp", root / "src/emudevs/i8086.cpp", example / "pcaudio.cpp",
     *objects, "-o", build / "bios"])
run(["nasm", "-f", "bin", example / "diagnostics/microdos.asm", "-o", build / "MICRODOS.COM"])
run([build / "bios", build / "MICRODOS.COM"])

run(["nasm", "-f", "bin", example / "diagnostics/vga12.asm", "-o", build / "VGA12.COM"])
run([build / "bios", build / "VGA12.COM"])
