#include "emudevs/i8086.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <initializer_list>
using fabgl::i8086;
alignas(16) static uint8_t ram[0x110000];
static uint8_t video[0x20000];
static unsigned fillCalls, byteCalls, wordCalls;
static uint8_t in(void *, int) { return 0xff; }
static void out(void *, int, uint8_t) { }
static bool interrupt(void *, int) { return false; }
static void w8(void *, int addr, uint8_t value) { ++byteCalls; if (addr < 0xc0000) video[addr - 0xa0000] = value; }
static void w16(void * ctx, int addr, uint16_t value) { ++wordCalls; w8(ctx, addr, value); w8(ctx, addr + 1, value >> 8); }
static uint8_t r8(void *, int addr) { return video[addr - 0xa0000]; }
static uint16_t r16(void * ctx, int addr) { return r8(ctx, addr) | (uint16_t(r8(ctx, addr + 1)) << 8); }
static bool fill(void *, int addr, uint16_t value, int width, int count) {
  ++fillCalls;
  for (int i = 0; i < width * count; ++i) video[addr - 0xa0000 + i] = value >> (width == 2 && (i & 1) ? 8 : 0);
  return true;
}
static void run(bool fast, int width, int count, int offset, bool backwards = false) {
  memset(video, 0x91, sizeof(video));
  i8086::setMemory(ram); i8086::setCallbacks(nullptr, in, out, w8, w16, r8, r16, interrupt);
  i8086::setVideoMemoryFill(fast ? fill : nullptr);
  i8086::reset();
  const uint8_t code[] = { uint8_t(backwards ? 0xfd : 0xfc), 0xf3, uint8_t(width == 2 ? 0xab : 0xaa), 0xf4 };
  memcpy(ram + 0x1000, code, sizeof(code));
  i8086::setCS(0x100); i8086::setIP(0); i8086::setES(0xa000);
  i8086::setDI(offset); i8086::setAX(0x3c5a); i8086::setCX(count);
  fillCalls = byteCalls = wordCalls = 0;
  for (int step = 0; !i8086::halted() && step < 10; ++step) i8086::step();
  assert(i8086::halted()); assert(i8086::CX() == 0);
  assert(i8086::DI() == uint16_t(offset + (backwards ? -1 : 1) * width * count));
}
int main() {
  static uint8_t expected[sizeof(video)];
  for (int width : {1, 2}) for (int count : {0, 1, 15, 16, 317, 32768})
    for (int offset : {0, 1, 0x10, 0xfff0}) for (bool back : {false, true}) {
      // Avoid accesses outside the emulated video aperture in this comparison.
      if (back && count * width > offset) continue;
      run(false, width, count, offset, back); memcpy(expected, video, sizeof(video));
      run(true, width, count, offset, back); assert(memcmp(expected, video, sizeof(video)) == 0);
      bool eligible = !back && count >= 16 && offset + width * count <= 0x10000;
      assert(fillCalls == unsigned(eligible));
    }
  run(true, 1, 64000, 0);
  assert(fillCalls == 1 && byteCalls == 0 && wordCalls == 0);
  printf("REP STOS: byte/word, odd offset, empty/short, backwards and segment wrap: PASS\n");
  double times[2];
  for (int fast = 0; fast < 2; ++fast) {
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i) run(fast, 1, 64000, 0);
    times[fast] = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  }
  printf("Host-only REP STOSB benchmark (1000 x 64000 bytes): %.4fs -> %.4fs (%.2fx)\n", times[0], times[1], times[0] / times[1]);
}
