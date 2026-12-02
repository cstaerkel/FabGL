# MicroDOS for TTGO VGA32 1.4

A fork of the [FabGL PCEmulator](https://github.com/fdivitto/FabGL/tree/master/examples/VGA/PCEmulator),
based on commit `484eeac5`, for the classic ESP32 with PSRAM. The original setup
interface, SD disk images, PS/2 input, CGA and Hercules modes remain available.

**Validation:** automated CPU, device, BIOS and rendering tests plus ESP32
firmware builds. An isolated ESP32-target benchmark runs in Espressif QEMU.
Physical VGA output, audio stability, runtime memory availability and performance
on a real TTGO have not been verified. See [performance notes](PERFORMANCE.md).

## Graphics

| BIOS mode | Resolution | Colors | Guest memory |
| --- | --- | --- | --- |
| 12h | 640×480 | 16 simultaneous colors | Four 64 KiB VGA planes, A0000h aperture |
| 13h | 320×200 | 256 palette entries | Linear A000:0000 framebuffer |
| Original modes | CGA text/graphics and Hercules | As in upstream | Legacy B0000h/B8000h |

The TTGO outputs RGB222: at most 64 distinct physical colors. VGA DAC components
are reduced from 6 bits to 2 bits each. Mode 12h can therefore display all 16
standard VGA colors simultaneously; mode 13h retains 256 programmable indices.

Mode 12h implements sequencer plane masks, graphics-controller write modes 0–3,
read modes 0–1, four latches, set/reset, rotate, AND/OR/XOR, bit masks, color
compare and color-don't-care. Attribute palette mapping, color select, plane
enable and the PEL mask feed the display palette. CRTC registers are readable
and writable, but changing them does not reprogram display geometry.

BIOS services include setting/clearing a mode, pixel read/write, mode-12 XOR
pixels, 8×16 glyph output, teletype/cursor updates, scrolling windows, attribute
palettes and DAC palettes. Only display page 0 is supported in mode 12h.
Graphics glyph recognition (INT 10h/AH=08h) is not implemented and returns zero.
`AL=92h`/`93h` preserve their respective video memory when setting a mode.

This remains a partial VGA implementation: other EGA/VGA resolutions, mode 11h,
Mode X, custom CRTC geometry, start-address scrolling, line compare/split screens
and exact raster timing are unsupported. VSync polling remains synthetic.
The BIOS reports the VGA color-display identifier `08h`.

### Memory layout

The existing 64 KiB internal allocation serves CGA/Hercules, mode 13h, or the
first 200 packed scanlines of mode 12h. Mode 12h allocates another **89,600
internal bytes** in seven 40-line blocks, plus a small row table and lookup
metadata. The complete packed scanout image is 153,600 bytes. Small blocks avoid
requiring one contiguous 150 KiB allocation; they are retained after leaving
mode 12h to make subsequent switches predictable.

The four complete VGA planes occupy **256 KiB of PSRAM** in the emulator core's
reserved 2 MiB region, after the 1 MiB guest RAM allocation. Guest writes update
an internal packed mirror; the VGA interrupt never reads PSRAM. Wi-Fi is stopped
before emulation to release internal memory. If the extra internal blocks cannot
be allocated, or there is insufficient headroom for DMA/driver allocations, a mode-12 request falls back to text mode 03h and logs the reason.
A physical-board memory check is still necessary.

## Audio

AdLib/OPL2 uses `388h/389h`, with Sound Blaster aliases at `220h/221h` and
`228h/229h`. The MIT-licensed emu8950 core supplies YM3812 synthesis and rhythm
voices. Detection timers use host time, and identification bits report OPL2.

Basic Sound Blaster output uses **A220 I5 D1**, reports DSP 2.01, and supports:

* DSP reset/AA response, version/test queries, direct 8-bit DAC output.
* Time constants, single-cycle DMA (`14h`), auto-init (`48h`/`1Ch`).
* Pause/resume, exit auto-init, speaker control, IRQ5 and DMA channel 1.
* DMA masking, counters, terminal count, auto-reload and 64 KiB address wrapping.

```dos
SET BLASTER=A220 I5 D1 T3
```

Recording, compressed ADPCM, high-speed commands, SB Pro stereo/mixer, SB16,
16-bit DMA, MPU-401 and OPL3 are unsupported. FM, PCM and the original PC speaker
mix into FabGL's mono DAC output, normally GPIO25, at 16 kHz. Higher guest sample
rates are downsampled. FM synthesis pauses only after all released envelopes are
muted, and resumes on a new key/rhythm/CSM trigger. The idle pause is not a
cycle-accurate reproduction of a free-running silent OPL chip.

## Build and flash

Use Python, PlatformIO Core 6.1.18, and a C/C++ host compiler plus NASM for tests
and BIOS/diagnostic changes. The project builds its own FabGL sources. The
configuration pins Espressif32 6.7.0 / Arduino-ESP32 2.0.16; Arduino-ESP32 3.x
is not supported by this FabGL version.

From the repository root:

```sh
python3 -m pip install platformio==6.1.18
pio run -e microdos
pio run -e microdos -t upload --upload-port /dev/cu.YOUR_USB_PORT
pio device monitor --baud 115200 --port /dev/cu.YOUR_USB_PORT
```

The profile uses 240 MHz, 4 MiB flash and Huge App partitions. Do not define
`BOARD_HAS_PSRAM`: the emulator initializes and manages physical PSRAM itself.
An SD card with a bootable DOS disk image, a compatible VGA monitor and a PS/2
keyboard are required. No DOS operating system or games are bundled.

The application is `.pio/build/microdos/firmware.bin` at offset `0x10000`.
Use PlatformIO upload for the first installation, or the combined image in the
firmware ZIP. The standalone application does not include the bootloader.

```sh
python3 tools/package_microdos.py
```

Run packaging in the PlatformIO/esptool Python environment. It creates a ZIP
under `.build/` containing the combined flash image, individual binaries, DOS
diagnostics, English instructions, license notices and SHA-256 checksums.
Writing the combined image replaces firmware and stored device settings.
GitHub Actions also publishes the ZIP as a build artifact.

After changing the assembly BIOS:

```sh
cd examples/VGA/PCEmulator
sh cbios.sh
```

## Tests and board diagnostics

```sh
python3 tests/pcemulator/run.py
python3 tests/pcemulator/run.py --sanitize
```

Tests exercise VGA modes, palettes, planar latches/logic/masks, packed scanline
ordering, DSP/DMA/IRQ, OPL2 samples and release/idle/retrigger behavior, concurrent
audio queues, guarded CPU string operations and the generated BIOS ROM.
The actual 8086 interpreter executes mode changes, preservation, glyph, pixel,
scroll and palette services. RAM tests compare optimized and original paths for
byte/word operations, overlaps, segment wrap, direction flags and register state.
Alignment checking is disabled for the upstream interpreter's intentional
unaligned little-endian accesses; other sanitizer checks remain enabled.

Copy `MICRODOS.COM` into a DOS image and run it to check the mode-13 pattern,
FM tone, PCM tone and DMA/IRQ status. Run `VGA12.COM` to inspect the 640×480
16-color pattern, plane operations, BIOS glyphs and mode switching. On-device
visual and audio checks are required; a software PASS does not prove a working
physical VGA/audio signal.

## Performance profiling

```sh
pio run -e microdos-profile -t upload
pio device monitor -b 115200
# Repeat the same DOS workload with bulk video/RAM paths and the FM idle gate disabled:
pio run -e microdos-reference -t upload
```

Profiles report interpreter steps/s, audio underruns/s and free/largest internal
memory blocks. REP still counts as one interpreter step, so this is not an
emulated clock frequency or a workload-independent speed score. See
[PERFORMANCE.md](PERFORMANCE.md) for measured workloads and QEMU limitations.

## Sources and licenses

FabGL and these extensions are GPL-3.0-or-later; original notices are retained.

* [emu8950](https://github.com/digital-sound-antiques/emu8950), commit
  `994824869af571414e75f2f6c17421f9df8e3d20`, Mitsutaka Okazaki, MIT.
  Local changes fix a negative signed shift and add `OPL_newWithType` to avoid
  unnecessary 512 KiB Y8950 ADPCM allocation attempts when creating OPL2.
* VGA palette and mode-register references:
  [SeaBIOS](https://github.com/coreboot/seabios/blob/28aa46349b97ef0ebf742ae4fb9f9fad03578670/vgasrc/stdvgamodes.c),
  Kevin O'Connor / LGPL VGABios developers, LGPL-3.0-or-later;
  see `vgapalette.h` and `LICENSE.palette`.
* [FreeVGA graphics registers](https://web.stanford.edu/class/cs140/projects/pintos/specs/freevga/vga/graphreg.htm)
  describes the planar read/write pipeline.
* [Creative Sound Blaster hardware programming reference](https://ardent-tool.com/sound/Dev_Kit_SB_Series_Hardware_Programming_Ref_DSA0085515.pdf)
  documents DSP/DMA commands.
