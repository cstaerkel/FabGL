#include "pcvideo.h"
#include "pcaudio.h"
#include "emudevs/vgapixels.h"
#include <assert.h>
#include <stdio.h>
#include <thread>
#include <atomic>
#include <vector>

static uint8_t memory[0x100000];
static void out(PCAudio & a, uint16_t p, uint8_t v) { a.write(p, v, 0); }
static void dsp(PCAudio & a, uint8_t v) { out(a, 0x22c, v); }
static void dma(PCAudio & a, uint32_t address, uint16_t count, bool loop = false) {
  out(a, 0x0a, 5);
  out(a, 0x0c, 0);
  out(a, 2, address); out(a, 2, address >> 8);
  out(a, 3, count); out(a, 3, count >> 8);
  out(a, 0x83, address >> 16);
  out(a, 0x0b, loop ? 0x59 : 0x49);
  out(a, 0x0a, 1);
}
static void single(PCAudio & a, uint16_t count) {
  dsp(a, 0x14); dsp(a, count); dsp(a, count >> 8);
}

static void testVGA() {
  PCVideo v;
  assert(!v.mode13());
  v.write(0x3ce, 5); v.write(0x3cf, 0x40); assert(v.mode13());
  assert(v.read(0x3cf) == 0x40);
  v.write(0x3c8, 255);
  for (int c = 1; c <= 6; ++c) v.write(0x3c9, c + 64);
  assert(v.read(0x3c8) == 1); // DAC wrap 255 -> 0
  v.write(0x3c7, 255); assert(v.read(0x3c7) == 3);
  for (int c = 1; c <= 6; ++c) assert(v.read(0x3c9) == c);
  v.write(0x3c6, 15); assert(v.color(255) == v.color(15));
  v.write(0x3c0, 0x30); v.write(0x3c0, 0x41);
  assert(v.read(0x3c1) == 0x41);
  v.read(0x3da); v.write(0x3c0, 0x11); v.write(0x3c0, 7);
  assert(v.read(0x3c1) == 7);
  // Invalid sequencer/GC selectors are safe and readable.
  v.write(0x3c4, 255); v.write(0x3c5, 0x82); assert(v.read(0x3c5) == 0x82);
  v.reset(); assert(v.read(0x3c6) == 255);
  assert(v.color(1)[2] == 42); // IBM default blue DAC
}

static void testVideoMemory() {
  uint8_t bytes[65536] = {};
  for (bool vga : {false, true}) {
    int base = vga ? 0xa0000 : 0xb0000;
    PCVideo::writeMemory16(bytes, vga, base + 1, 0x1234);
    assert(PCVideo::readMemory8(bytes, vga, base + 1) == 0x34);
    assert(PCVideo::readMemory16(bytes, vga, base + 1) == 0x1234);
    PCVideo::writeMemory16(bytes, vga, base - 1, 0x5678);
    assert(bytes[0] == 0x56 && PCVideo::readMemory16(bytes, vga, base - 1) == 0x56ff);
    PCVideo::writeMemory16(bytes, vga, base + 65535, 0x9abc);
    assert(PCVideo::readMemory16(bytes, vga, base + 65535) == 0xffbc);
    assert(PCVideo::readMemory16(bytes, vga, base + 65536) == 0xffff);
    PCVideo::writeMemory8(bytes, vga, base + 65536, 0);
    assert(PCVideo::fillMemory(bytes, vga, base, 0x5a5a, 2, 32768));
    for (uint8_t b : bytes) assert(b == 0x5a);
    assert(PCVideo::fillMemory(bytes, vga, base + 1, 0x4321, 2, 317));
    assert(bytes[0] == 0x5a && bytes[1] == 0x21 && bytes[2] == 0x43 && bytes[635] == 0x5a);
    assert(!PCVideo::fillMemory(bytes, vga, base + 65535, 0, 2, 1));
    assert(!PCVideo::fillMemory(bytes, vga, base - 1, 0, 1, 1));
    assert(!PCVideo::fillMemory(bytes, vga, base, 0, 0, 1));
    assert(!PCVideo::fillMemory(bytes, vga, base, 0, 1, -1));
    assert(!PCVideo::fillMemory(bytes, vga, base, 0, 2, 0x7fffffff));
  }
}

static void testPlanar() {
  static uint8_t planes[4 * 65536];
  alignas(4) static uint8_t packed[480 * 320];
  static uint8_t * rows[480];
  for (unsigned y = 0; y < 480; ++y) rows[y] = packed + y * 320;
  PCVideo v; v.prepareMode12(planes, rows);
  auto gc = [&](unsigned r, unsigned d) { v.write(0x3ce, r); v.write(0x3cf, d); };
  auto map = [&](unsigned d) { v.write(0x3c4, 2); v.write(0x3c5, d); };
  assert(v.mode12() && v.planarReady());
  assert(v.displayColor(6)[0] == 42 && v.displayColor(6)[1] == 21);
  assert(v.displayColor(15)[0] == 63 && v.displayColor(15)[2] == 63);
  v.writePlanar(0xa0000, 0x80);
  assert(v.pixel(0, 0) == 15 && v.pixel(1, 0) == 0 && packed[0] == 0xf0);
  map(1); v.writePlanar(0xa0000, 255);
  assert(v.pixel(1, 0) == 1 && packed[0] == 0xf1);
  gc(4, 3); assert(v.readPlanar(0xa0000) == 0x80); // Load all four latches.
  map(15); gc(8, 15); v.writePlanar(0xa0000, 0);
  assert(planes[0] == 0xf0 && planes[65536] == 0x80);
  gc(5, 1); v.writePlanar(0xa0001, 0); // Mode 1 ignores CPU data/bit mask.
  assert(planes[1] == 255 && planes[65537] == 0x80); // Writes did not reload latches.
  gc(5, 2); gc(8, 255); v.writePlanar(0xa0002, 5);
  for (unsigned x = 16; x < 24; ++x) assert(v.pixel(x, 0) == 5);
  gc(5, 8); gc(2, 5); assert(v.readPlanar(0xa0002) == 255);
  gc(2, 4); assert(v.readPlanar(0xa0002) == 0);
  gc(7, 14); assert(v.readPlanar(0xa0002) == 255);
  gc(5, 3); gc(0, 10); gc(3, 0x19); gc(8, 0xf0);
  v.writePlanar(0xa0003, 1); // Mode 3 rotates mask, bypasses XOR/enable-set-reset.
  assert(v.pixel(24, 0) == 10 && v.pixel(25, 0) == 5);
  gc(5, 0); gc(3, 0); gc(8, 255); gc(1, 15); gc(0, 3);
  v.writePlanar(0xa0004, 0);
  assert(v.pixel(32, 0) == 3);
  gc(1, 0); gc(3, 0x18); v.readPlanar(0xa0002); v.writePlanar(0xa0005, 255);
  assert(v.pixel(40, 0) == 10); // XOR with color-5 latches.
  map(1); gc(3, 0); gc(8, 255); v.writePlanar(0xa0008, 0x55);
  v.readPlanar(0xa0008); gc(3, 8); v.writePlanar(0xa0008, 0xf0); assert(planes[8] == 0x50);
  v.readPlanar(0xa0008); gc(3, 16); v.writePlanar(0xa0008, 15); assert(planes[8] == 0x5f);
  gc(3, 1); v.writePlanar(0xa0008, 1); assert(planes[8] == 0x80);
  map(0); v.writePlanar(0xa0008, 255); assert(planes[8] == 0x80); map(15);
  v.writePlanar(0xaffff, 0x55); v.writePlanar(0xb0000, 0x99);
  assert(v.readPlanar(0xb0000) == 255);
  gc(3, 0); gc(5, 0); gc(1, 0); gc(8, 255);
  assert(v.fillPlanar(0xa0000, 0, 2, 32768));
  for (uint8_t b : packed) assert(b == 0);
  map(1); assert(!v.fillPlanar(0xa0000, 0, 2, 32768)); map(15);
  for (unsigned c = 0; c < 16; ++c) {
    v.pixel(c, 479, c);
    assert(v.pixel(c, 479) == c);
    assert(((rows[479][c / 2] >> (c & 1 ? 0 : 4)) & 15) == c);
  }
  v.pixel(639, 479, 15); assert(v.pixel(639, 479) == 15 && rows[479][319] % 16 == 15);
  v.pixel(640, 480, 15); assert(v.pixel(640, 480) == 0);
  v.pixel(639, 479, 3, true); assert(v.pixel(639, 479) == 12);
  uint8_t glyph[16]; memset(glyph, 0xaa, sizeof(glyph)); v.glyph(2, 1, glyph, 6);
  assert(v.pixel(16, 16) == 6 && v.pixel(17, 16) == 0);
  v.scroll(2, 16, 1, 32, 16, 4, true);
  assert(v.pixel(16, 16) == 4 && v.pixel(16, 32) == 6);
  v.scroll(2, 16, 1, 32, 16, 3, false);
  assert(v.pixel(16, 16) == 6 && v.pixel(16, 32) == 3);
  alignas(4) uint8_t output[640], source[320]; uint16_t pairs[256];
  for (unsigned i = 0; i < 256; ++i) pairs[i] = (i >> 4) | ((i & 15) << 8);
  for (unsigned i = 0; i < 320; ++i) source[i] = uint8_t(i);
  fabgl::decodeVGA16Line(source, output, pairs);
  for (unsigned i = 0; i < 640; ++i)
    assert(output[i ^ 2] == ((source[i / 2] >> (i & 1 ? 0 : 4)) & 15));
  puts("VGA mode 12h: four planes, latches, write modes 0-3/read modes 0-1, masks, mirror, BIOS helpers and scanline decode: PASS");
}

static void testDSP() {
  PCAudio a;
  assert(a.begin(10000));
  out(a, 0x226, 1); assert(a.read(0x22c, 0) == 0x80);
  out(a, 0x226, 0); assert(a.read(0x22e, 0) == 0x80);
  assert(a.read(0x22a, 0) == 0xaa); assert(a.read(0x22e, 0) == 0);
  dsp(a, 0xe1); assert(a.read(0x22a, 0) == 2); assert(a.read(0x22a, 0) == 1);
  dsp(a, 0xe0); dsp(a, 0x53); assert(a.read(0x22a, 0) == 0xac);
  dsp(a, 0xe4); dsp(a, 0x47); dsp(a, 0xe8); assert(a.read(0x22a, 0) == 0x47);
  dsp(a, 0xd1); dsp(a, 0x10); dsp(a, 255); assert(a.renderSample(memory) == 127);
  dsp(a, 0xd3); assert(a.renderSample(memory) == 0);
  // Reset discards a half-written command and queued replies.
  dsp(a, 0x14); dsp(a, 3); out(a, 0x226, 1); out(a, 0x226, 0);
  assert(a.read(0x22a, 0) == 0xaa); dsp(a, 0xe1); assert(a.read(0x22a, 0) == 2);
  dsp(a, 0xf2); assert(a.irqRequested()); a.irqDelivered();
  assert(!a.irqRequested()); a.read(0x22e, 0);
  dsp(a, 0xf2); assert(a.irqRequested());
}

static void testDMA() {
  PCAudio a; assert(a.begin(10000));
  dsp(a, 0x40); dsp(a, 156); // 10 kHz, exactly one byte per output sample
  dsp(a, 0xd1);
  memory[0x10000] = 128; memory[0x10001] = 160; memory[0x10002] = 96; memory[0x10003] = 192;
  dma(a, 0x10000, 3); single(a, 3);
  assert(a.renderSample(memory) == 0); assert(!a.irqRequested());
  assert(a.renderSample(memory) == 32);
  assert(a.renderSample(memory) == -32); assert(!a.irqRequested());
  assert(a.renderSample(memory) == 64); assert(a.irqRequested());
  assert(a.read(8, 0) == 2); assert(a.read(8, 0) == 0); // TC clears on read
  out(a, 0x0c, 0); assert(a.read(2, 0) == 4); assert(a.read(2, 0) == 0);
  a.read(0x22e, 0);
  // DSP auto-init block is shorter than the DMA buffer: IRQ each half-buffer.
  dma(a, 0x10000, 3, true);
  dsp(a, 0x48); dsp(a, 1); dsp(a, 0); dsp(a, 0x1c);
  a.renderSample(memory); a.renderSample(memory); assert(a.irqRequested()); a.read(0x22e, 0);
  a.renderSample(memory); a.renderSample(memory); assert(a.irqRequested()); a.read(0x22e, 0);
  assert(a.renderSample(memory) == 0); // DMA reload
  dsp(a, 0xd0); assert(a.renderSample(memory) == 0);
  dsp(a, 0xd4); assert(a.renderSample(memory) == 32); assert(a.irqRequested()); a.read(0x22e, 0);
  dsp(a, 0xda); a.renderSample(memory); a.renderSample(memory);
  assert(a.irqRequested()); a.read(0x22e, 0);
  a.renderSample(memory); assert(!a.irqRequested());
  // A 64 KiB DMA boundary wraps the address within the same page.
  memory[0x1ffff] = 160;
  dma(a, 0x1ffff, 1); single(a, 1);
  assert(a.renderSample(memory) == 32); assert(a.renderSample(memory) == 0);
  // Masked DMA does not consume any byte and cannot signal completion.
  a.read(0x22e, 0); dma(a, 0x10001, 0); out(a, 0x0a, 5); single(a, 0);
  a.renderSample(memory); assert(!a.irqRequested()); out(a, 0x0a, 1);
  assert(a.renderSample(memory) == 32); assert(a.irqRequested());
  // 24-bit ISA DMA addresses must never index beyond the 1 MiB allocation.
  a.read(0x22e, 0); dma(a, 0xffffff, 0); single(a, 0);
  assert(a.renderSample(memory) == 0); assert(a.irqRequested());
}

static void testAdLib() {
  PCAudio a; assert(a.begin(16000));
  assert((a.read(0x388, 0) & 6) == 6); // Report OPL2, never OPL3.
  auto reg = [&](int r, int v, uint64_t t = 0) { a.write(0x388, r, t); a.write(0x389, v, t); };
  reg(4, 0x60); reg(4, 0x80); assert((a.read(0x388, 0) & 0xe0) == 0);
  reg(2, 255); reg(4, 0x21, 1000);
  assert(a.read(0x388, 1079) == 6); assert(a.read(0x388, 1080) == 0xc6);
  reg(4, 0x60, 1100); reg(4, 0x80, 1100); assert(a.read(0x388, 1200) == 6);
  reg(3, 255); reg(4, 0x42, 2000);
  assert(a.read(0x388, 2319) == 6); assert(a.read(0x388, 2320) == 0xa6);
  // A complete two-operator voice must produce a varying, nonzero waveform.
  reg(0x20, 1); reg(0x23, 1); reg(0x40, 0x10); reg(0x43, 0);
  reg(0x60, 0xf0); reg(0x63, 0xf0); reg(0x80, 0x77); reg(0x83, 0x77);
  reg(0xc0, 0); reg(0xa0, 0x98); reg(0xb0, 0x31);
  int lo = 0, hi = 0;
  for (int i = 0; i < 16000; ++i) { int s = a.renderSample(memory); if (s < lo) lo = s; if (s > hi) hi = s; }
  assert(lo < -2 && hi > 2);
  printf("OPL2 waveform range: %d..%d\n", lo, hi);
  reg(0xb0, 0x11);
  for (int i = 0; i < 16000 * 10 && a.fmRunning(); ++i) a.renderSample(memory);
  assert(!a.fmRunning());
  for (int i = 0; i < 1000; ++i) assert(a.renderSample(memory) == 0);
  a.setFMIdleOptimization(false); assert(a.fmRunning());
  for (int i = 0; i < 1000; ++i) assert(a.renderSample(memory) == 0);
  a.setFMIdleOptimization(true); assert(!a.fmRunning());
  reg(0xb0, 0x31); assert(a.fmRunning());
  bool restarted = false;
  for (int i = 0; i < 16000; ++i) if (a.renderSample(memory)) restarted = true;
  assert(restarted);
}

static void testQueue() {
  PCAudio a;
  assert(a.popSample() == 0 && a.underruns() == 1);
  dsp(a, 0xd1); dsp(a, 0x10); dsp(a, 160);
  // Exercise wrapping producer/consumer indices across many buffer cycles.
  for (int j = 0; j < 1000; ++j) {
    a.service(memory, 256);
    for (int i = 0; i < 256; ++i) assert(a.popSample() == 32);
  }
  assert(a.underruns() == 1);
  std::atomic<bool> done { false };
  std::thread consumer([&] {
    for (int i = 0; i < 200000; ++i) {
      int sample = a.popSample(); assert(sample == 0 || sample == 32);
    }
    done.store(true);
  });
  while (!done.load()) a.service(memory);
  consumer.join();
}

int main() {
  testVGA(); testVideoMemory(); testPlanar(); testDSP(); testDMA(); testAdLib(); testQueue();
  puts("VGA DAC/registers, DSP, DMA/IRQ, OPL2 and concurrent audio queue: PASS");
}
