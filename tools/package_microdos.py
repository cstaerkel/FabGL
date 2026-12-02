#!/usr/bin/env python3
"""Package the built firmware, a merged flash image and the DOS diagnostic."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

root = Path(__file__).resolve().parents[1]
build = root / ".pio/build/microdos"
output = root / ".build/microdos-ttgo-vga32-v14"
output.mkdir(parents=True, exist_ok=True)
core = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
esptool = core / "packages/tool-esptoolpy/esptool.py"
boot_app = core / "packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"
for name in ("firmware.bin", "bootloader.bin", "partitions.bin"):
    shutil.copyfile(build / name, output / name)
shutil.copyfile(boot_app, output / "boot_app0.bin")
example = root / "examples/VGA/PCEmulator"
shutil.copyfile(example / "benchmarks/results/qemu-esp32-2026-12-02.json", output / "qemu-benchmark-results.json")
for source, name in (
    (root / "COPYING", "COPYING.GPL-3.0.txt"),
    (root / "LICENSE", "NOTICE.FabGL.txt"),
    (example / "LICENSE.palette", "COPYING.LGPL-3.0.txt"),
    (example / "src/emu8950/LICENSE", "LICENSE.emu8950.txt"),
):
    shutil.copyfile(source, output / name)
(output / "NOTICE.i8086.txt").write_text("""The 8086 interpreter is based on:
8086tiny, Copyright 2013-14 Adrian Cable (adrian.cable@gmail.com)
8086tiny plus Revision 1.34, Copyright 2014 Julian Olds
Changes by Fabrizio Di Vittorio and this fork; see corresponding source files.
Original portions are MIT licensed:

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
""", encoding="utf-8")
subprocess.run([
    sys.executable, str(esptool), "--chip", "esp32", "merge_bin",
    "-o", str(output / "microdos-flash.bin"),
    "--flash_mode", "dio", "--flash_freq", "40m", "--flash_size", "4MB",
    "0x1000", str(output / "bootloader.bin"),
    "0x8000", str(output / "partitions.bin"),
    "0xe000", str(output / "boot_app0.bin"),
    "0x10000", str(output / "firmware.bin"),
], check=True)
subprocess.run([
    "nasm", "-f", "bin", str(root / "examples/VGA/PCEmulator/diagnostics/microdos.asm"),
    "-o", str(output / "MICRODOS.COM"),
], check=True)
commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()
# Remove the previous generated German instructions from this output folder.
(output / "ANLEITUNG.txt").unlink(missing_ok=True)
subprocess.run(["nasm", "-f", "bin", str(example / "diagnostics/vga12.asm"), "-o", str(output / "VGA12.COM")], check=True)
(output / "README.txt").write_text(f"""MicroDOS - TTGO VGA32 1.4 (classic ESP32 with PSRAM)

Source: https://github.com/cstaerkel/FabGL/tree/{commit}
Guide: https://github.com/cstaerkel/FabGL/blob/{commit}/examples/VGA/PCEmulator/README.md
License: GPL-3.0-or-later; bundled third-party notices are included.

Firmware builds and software tests passed. Physical-board validation is pending.
VGA: mode 12h (640x480, 16 colors) and mode 13h (320x200, 256 palette entries).
The physical RGB222 output supports 64 distinct colors.
Audio: AdLib/OPL2 and basic SB2 8-bit mono, A220 I5 D1, DAC GPIO25.

Recommended: build and upload using 'pio run -e microdos -t upload'.
Alternatively, use esptool 4.x to write the combined image:
esptool.py --chip esp32 --port YOUR_USB_PORT write_flash 0x0 microdos-flash.bin

Writing the combined image replaces firmware and stored device settings.
The program requires an SD card with a bootable DOS disk image.
DOS and games are not included.

Copy MICRODOS.COM and VGA12.COM into the DOS disk image and run them.
Check the mode-13 pattern, FM tone, PCM tone, and mode-12 16-color stripes/text.
Press a key to return to text mode and read the diagnostic status.
SET BLASTER=A220 I5 D1 T3

firmware.bin is the application only, for offset 0x10000.
microdos-flash.bin is the combined image, for offset 0x0.
Mode 12h needs an additional 89,600 internal display bytes plus metadata.
An allocation failure falls back to text mode and logs the reason.
QEMU benchmark times are not real-board FPS or timing measurements.
""", encoding="utf-8")
checksums = "".join(
    f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n"
    for path in sorted(output.iterdir()) if path.is_file() and path.name != "SHA256SUMS.txt"
)
(output / "SHA256SUMS.txt").write_text(checksums)
archive = output.with_suffix(".zip")
with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as bundle:
    for path in sorted(output.iterdir()):
        if path.is_file():
            bundle.write(path, path.name)
print(archive)
