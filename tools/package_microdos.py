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
(output / "ANLEITUNG.txt").write_text(f"""MicroDOS - TTGO VGA32 1.4 (klassischer ESP32 mit PSRAM)

Quellcode: https://github.com/cstaerkel/FabGL/tree/{commit}
Anleitung: https://github.com/cstaerkel/FabGL/blob/{commit}/examples/VGA/PCEmulator/README.md
Lizenz: GPL-3.0-or-later; enthaltene Drittanbieter siehe Quellcode.

Softwaretests und Firmware-Build bestanden. Noch kein Nachweis am echten Board.
VGA: Modus 13h, 256 Palettenindizes auf physischem RGB222 (64 Farben).
Audio: AdLib/OPL2 und grundlegendes SB2 8-Bit-Mono, A220 I5 D1, DAC GPIO25.

Am einfachsten aus dem Quellcode mit 'pio run -e microdos -t upload' aufspielen.
Alternativ mit esptool (Version 4.x) das zusammengefasste Image schreiben:
esptool.py --chip esp32 --port DEIN_USB_PORT write_flash 0x0 microdos-flash.bin

Das Image belegt Bootloader-, Partitionstabellen-, OTA- und Anwendungsbereiche.
Vorhandene Firmware und gespeicherte Geraeteeinstellungen werden ersetzt.
Das Programm benoetigt eine SD-Karte mit
bootfaehigem DOS-Abbild; DOS und Spiele sind nicht im Paket enthalten.

MICRODOS.COM in das DOS-Abbild kopieren und starten. Farbmuster, FM-Ton und
PCM-Ton pruefen. Eine Taste kehrt zum Textmodus mit DMA/IRQ-Status zurueck.
SET BLASTER=A220 I5 D1 T3

firmware.bin ist nur die Anwendung fuer Offset 0x10000.
microdos-flash.bin ist das kombinierte Image fuer Offset 0x0.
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
