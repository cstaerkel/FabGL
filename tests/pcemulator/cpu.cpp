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
static void ramString(bool fast, int opcode, int count, int sourceOffset, int destOffset,
                      bool backwards = false, uint16_t sourceSegment = 0x2000, uint16_t destSegment = 0x2000) {
  for (unsigned i = 0x20000; i < 0x60000; ++i) ram[i] = uint8_t(i * 13 + i / 256);
  i8086::setMemory(ram); i8086::setCallbacks(nullptr, in, out, w8, w16, r8, r16, interrupt);
  i8086::setFastRAMStrings(fast); i8086::reset();
  const uint8_t code[] = { uint8_t(backwards ? 0xfd : 0xfc), 0xf9,
    0xbe, uint8_t(sourceOffset), uint8_t(sourceOffset >> 8), 0xf3, uint8_t(opcode), 0xf4 };
  memcpy(ram + 0x1000, code, sizeof(code));
  i8086::setCS(0x100); i8086::setIP(0); i8086::setDS(sourceSegment); i8086::setES(destSegment);
  i8086::setDI(destOffset); i8086::setAX(0x3c5a); i8086::setCX(count);
  for (unsigned i = 0; !i8086::halted() && i < 12; ++i) i8086::step();
  assert(i8086::halted() && i8086::CX() == 0 && i8086::flagCF());
  int width = opcode & 1 ? 2 : 1;
  if ((opcode & 0xfe) != 0xaa) assert(i8086::SI() == uint16_t(sourceOffset + (backwards ? -1 : 1) * width * count));
  if ((opcode & 0xfe) != 0xac) assert(i8086::DI() == uint16_t(destOffset + (backwards ? -1 : 1) * width * count));
}
static void testRAMStrings() {
  static uint8_t expected[0x40000];
  for (int opcode : {0xa4, 0xa5, 0xaa, 0xab, 0xac, 0xad})
    for (int count : {0, 1, 15, 16, 317, 32768})
      for (int source : {0, 1, 64, 0xfff0})
        for (int destination : {0, 1, 32, 0xfff0})
          for (bool back : {false, true}) {
            if (back && (count * (opcode & 1 ? 2 : 1) > source || count * (opcode & 1 ? 2 : 1) > destination)) continue;
            ramString(false, opcode, count, source, destination, back);
            memcpy(expected, ram + 0x20000, sizeof(expected));
            uint16_t ax = i8086::AX();
            ramString(true, opcode, count, source, destination, back);
            assert(memcmp(expected, ram + 0x20000, sizeof(expected)) == 0 && i8086::AX() == ax);
          }
  for (int opcode : {0xa4, 0xa5}) {
    ramString(false, opcode, 16000, 0, 0, false, 0x2000, 0x4000);
    memcpy(expected, ram + 0x20000, sizeof(expected));
    ramString(true, opcode, 16000, 0, 0, false, 0x2000, 0x4000);
    assert(memcmp(expected, ram + 0x20000, sizeof(expected)) == 0);
  }
  i8086::setFastRAMStrings(true);
  puts("RAM REP MOVS/STOS/LODS: byte/word, overlap propagation, segment wrap, DF, flags and registers: PASS");
}
int main() {
  testRAMStrings();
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
