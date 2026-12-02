# MicroDOS performance

## Scope

Optimizations target general RAM transfers, screen fills, palette updates and
idle FM processing. Their effect depends on the DOS workload. Faster copies do
not imply an equivalent increase in overall emulator speed, and arithmetic-only
8086 loops do not benefit from the RAM string fast paths.

## General CPU and memory improvements

* Forward, non-wrapping `REP MOVSB/MOVSW` in ordinary guest RAM use bulk copies.
* `REP STOSB/STOSW` use bulk RAM fills; `REP LODSB/LODSW` can read only the final
  value because earlier ordinary-RAM reads have no observable device effects.
* VGA/device memory, backwards operations, segment wrap, short runs and forward
  overlaps that propagate bytes keep the original per-element path. Flags and
  index/count registers retain their original semantics.
* The bulk RAM paths are independently switchable with
  `i8086::setFastRAMStrings(false)` for comparisons.

## Graphics improvements and costs

Mode 13h uses the original 64 KiB internal video allocation, indexed palette
updates and a four-pixel DMA decode loop. Large opaque video fills use a bulk
callback. Word accesses share a range check and safely handle boundary bytes.

Mode 12h uses four full 64 KiB PSRAM planes and an internal 153,600-byte packed
scanout mirror. It reuses 64,000 bytes of the legacy allocation and adds 89,600
internal display bytes in small blocks. VGA writes update only the affected
eight-pixel mirror group, using a precomputed bit-spread table. The ISR expands
packed pixels through a 512-byte pair lookup table and never accesses PSRAM.
Default opaque all-plane black/white fills update planes and mirror in bulk;
other planar writes retain all latch/mask/logical-operation behavior.

640×480 contains 4.8 times as many pixels as 320×200. Its additional scanout,
internal-memory traffic and plane processing can reduce the emulated PC's speed.
Memory headroom is checked before activation; availability and real-time output
still need verification on a physical TTGO.

## Audio improvements

OPL synthesis runs at its native clock and is averaged down to the output rate,
avoiding the sinc resampler. OPL2 construction skips Y8950-only 512 KiB allocation
attempts. Synthesis is skipped before the first note and after all released
operator envelopes are muted, provided no key or CSM source remains active.
Release tails and new key/rhythm/CSM triggers are tested. The silent interval
freezes internal FM phase, so this is not cycle-accurate OPL emulation.

The DAC interrupt consumes precomputed internal-RAM samples. FM, DMA reads and
PSRAM accesses remain on the emulator task. Long operations and SD access may
still cause counted underruns; buffering does not eliminate the cost of active
FM or guarantee stable simultaneous VGA/audio output.

## ESP32-target benchmark

`microdos-benchmark` is a separate headless ESP32 firmware that executes the
actual interpreter, memory helpers, mode-12 scanline decoder and audio core.
It does not initialize FabGL VGA/audio peripherals or boot a DOS workload.
The ordinary Homebrew QEMU lacks the `esp32` machine; use Espressif's fork.

```sh
pio run -e microdos-benchmark
python3 tools/run_esp32_benchmark.py --qemu /path/to/espressif/qemu-system-xtensa --runs 3
```

Run the script in the PlatformIO Python environment. It merges a flash image,
boots ESP32 with 4 MiB PSRAM, records UART output, validates completion, and
writes per-run logs plus `results.json` under `.build/esp-qemu/results/`.
The tested macOS release also needs its Homebrew runtime libraries, including
`libgcrypt`. QEMU is run with `-icount shift=0,align=off,sleep=off`.

The measured values and their source revision are recorded with the benchmark
results. They are **QEMU virtual, instruction-based times**, not physical clock
cycles, board timings or FPS. The model omits real cache/PSRAM latency, SRAM bus
contention, I2S DMA/interrupt scheduling and concurrent production tasks. ROM and
library copy behavior can produce very large synthetic speedups. Do not use
these ratios as predictions of real-board speed.

Espressif documents classic ESP32 I2S as unsupported in
[QEMU](https://github.com/espressif/esp-toolchain-docs/blob/main/qemu/README.md)
and in its [newer emulator](https://github.com/espressif/esp-emulator/blob/main/docs/guides/FEATURES.md).
That prevents validating the full FabGL VGA/audio path with these emulators.

## Recorded QEMU results — 2026-12-02

Three runs using Espressif QEMU `esp_develop_9.2.2_20261109`, native macOS ARM64,
with the instruction-based timer configuration above. The measured firmware
sources are commit `39151e47`; the [raw JSON](benchmarks/results/qemu-esp32-2026-12-02.json)
records all runs, a clean source snapshot and the firmware SHA-256 hash.

| Isolated workload | Reference QEMU µs | Optimized QEMU µs | Emulated ratio |
| --- | ---: | ---: | ---: |
| 32 × 64,000-byte video fills (`REP STOSB`) | 96,523 | 661 | 146.03× |
| 32 × 64,000-byte RAM copies (`REP MOVSB`) | 100,630 | 14,392 | 6.99× |
| 16 × 480 packed mode-12 scanline decodes | — | 17,294 | — |
| 16,000 active OPL2 samples, one keyed voice | — | 117,784 | — |
| 16,000 fully silent OPL2 samples, idle gate off/on | 114,593 | 400 | 286.48× |

Values are medians, with at most a 1 µs variation across the three runs.
The decoder workload repeats one internal packed input row: it measures the
conversion kernel, not complete frames or ISR deadlines. The silent audio
comparison produces zero samples on both paths; release tails are completed
before either measurement. Active synthesis still has its normal cost.

**These large ratios apply only to these isolated QEMU workloads.** They do not
establish real-board speedups, aggregate emulator performance, VGA refresh rate,
or stability with simultaneous video/audio/SD activity. No FPS is inferred.

## Physical-board comparison

Use `microdos-profile` and repeat the same DOS workload with `microdos-reference`.
The reference disables bulk video fills, bulk RAM strings and the FM idle gate.
Both expose interpreter steps/s, audio underruns/s and free/largest internal
memory blocks on UART. A REP operation still counts as one step, so workload
completion time and audio/video stability matter more than the step count alone.
No physical-board performance measurements are currently available.
