// Runs the shipped BIOS ROM in the real 8086 interpreter, without ESP32 drivers.
#include "emudevs/i8086.h"
#include "pcvideo.h"
#include "pcaudio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
using fabgl::i8086;
alignas(16) static uint8_t ram[0x110000];
static uint8_t vram[65536];
static const uint8_t rom[] = {
#include "biosrom.h"
};
static PCVideo video;
static bool active, bootRead;
static unsigned mode13Count;
static uint8_t windex, crtc[256], mode, syncCount;
static PCAudio audio;
static bool diagnostic, dosExit, dosSuccess;
static uint8_t picMask;
static uint64_t simulatedMicros;
static void out(void *, int port, uint8_t value) {
  if (diagnostic && PCAudio::handles(port)) { audio.write(port, value, simulatedMicros); return; }
  if (port == 0x21) picMask = value;
  if (port >= 0x3c0 && port <= 0x3cf) {
    bool was = video.mode13();
    video.write(port, value);
    if (!was && video.mode13()) { active = true; ++mode13Count; }
    if (was && !video.mode13()) active = false;
  }
  if (port == 0x3d4) windex = value;
  if (port == 0x3d5) crtc[windex] = value;
  if (port == 0x3d8) mode = value;
}
static uint8_t in(void *, int port) {
  if (diagnostic && PCAudio::handles(port)) return audio.read(port, simulatedMicros);
  if (port == 0x21) return picMask;
  if (port >= 0x3c0 && port <= 0x3cf) return video.read(port);
  if (port == 0x3da) { video.read(port); return (++syncCount & 7) ? 9 : 0; }
  if (port == 0x3d5) return crtc[windex];
  return 0;
}
static uint8_t r8(void *, int addr) {
  int base = active ? 0xa0000 : 0xb0000;
  return addr >= base && addr < base + 65536 ? vram[addr - base] : 0xff;
}
static void w8(void *, int addr, uint8_t value) {
  int base = active ? 0xa0000 : 0xb0000;
  if (addr >= base && addr < base + 65536) vram[addr - base] = value;
}
static uint16_t r16(void * c, int a) { return r8(c, a) | (uint16_t(r8(c, a + 1)) << 8); }
static void w16(void * c, int a, uint16_t v) { w8(c, a, v); w8(c, a + 1, v >> 8); }
static bool interrupt(void *, int num) {
  if (diagnostic && num == 0x16) { i8086::setAX(0x3920); return true; }
  if (diagnostic && num == 0x21) {
    auto vector = ram + i8086::AL() * 4;
    switch (i8086::AH()) {
      case 0x25:
        vector[0] = i8086::DL(); vector[1] = i8086::DH();
        vector[2] = i8086::DS(); vector[3] = i8086::DS() >> 8; break;
      case 0x35:
        i8086::setBX(vector[0] | (uint16_t(vector[1]) << 8));
        i8086::setES(vector[2] | (uint16_t(vector[3]) << 8)); break;
      case 0x09: {
        auto str = (char const *)(ram + i8086::DS() * 16 + i8086::DX());
        dosSuccess = strncmp(str, "SB DMA1/IRQ5: PASS", 17) == 0;
        break;
      }
      case 0x4c: dosExit = true; break;
      default: assert(false);
    }
    return true;
  }
  if (i8086::CS() != 0xf000) return false;
  switch (num) {
    case 0xf4: case 0xf5: return true;
    case 0xf6: {
      auto flags = ram + i8086::SS() * 16 + uint16_t(i8086::SP() + 4);
      *flags = (*flags & ~1) | i8086::flagCF(); return true;
    }
    case 0xfb: bootRead = true; return true;
    case 0xfc:
      if (i8086::AH() == 0) {
        if ((i8086::AL() & 0x7f) == 0x13) video.reset();
        active = false;
      }
      return true;
    default: return false;
  }
}
static void program(uint8_t const * bytes, unsigned size) {
  memcpy(ram + 0x7c00, bytes, size);
  i8086::reset();
  i8086::setCS(0); i8086::setIP(0x7c00); i8086::setSS(0); i8086::setSP(0x7000);
  for (int i = 0; !i8086::halted() && i < 200000; ++i) i8086::step();
  assert(i8086::halted());
}
int main(int argc, char ** argv) {
  memcpy(ram + 0xf0100, rom, sizeof(rom));
  const uint8_t jump[] = {0xea, 0x00, 0x01, 0x00, 0xf0};
  memcpy(ram + 0xffff0, jump, sizeof(jump));
  i8086::setMemory(ram); i8086::setCallbacks(nullptr, in, out, w8, w16, r8, r16, interrupt);
  i8086::reset();
  for (int n = 0; !bootRead && n < 200000; ++n) i8086::step();
  assert(bootRead && ram[0x449] == 3 && !active);
  const uint8_t set13[] = {0xb8, 0x13, 0x00, 0xcd, 0x10, 0xf4};
  memset(vram, 0x5a, sizeof(vram));
  program(set13, sizeof(set13));
  assert(active && mode13Count == 1 && ram[0x449] == 0x13);
  assert(ram[0x44a] == 40 && ram[0x44c] == 0 && ram[0x44d] == 0xfa);
  for (int i = 0; i < 64000; ++i) assert(vram[i] == 0);
  vram[17] = 0x77;
  const uint8_t preserve13[] = {0xb8, 0x93, 0x00, 0xcd, 0x10, 0xf4};
  program(preserve13, sizeof(preserve13));
  assert(active && vram[17] == 0x77 && mode13Count == 2);
  // INT 10h AX=1010h writes a DAC entry, AX=1015h reads it back via ports.
  const uint8_t palette[] = {
    0xbb, 0x2a, 0x00, 0xb9, 0x03, 0x02, 0xba, 0x00, 0x01,
    0xb8, 0x10, 0x10, 0xcd, 0x10,
    0x31, 0xc9, 0x31, 0xd2, 0xb8, 0x15, 0x10, 0xcd, 0x10, 0xf4};
  program(palette, sizeof(palette));
  assert(i8086::DH() == 1 && i8086::CH() == 2 && i8086::CL() == 3);
  const uint8_t set3[] = {0xb8, 0x03, 0x00, 0xcd, 0x10, 0xf4};
  program(set3, sizeof(set3));
  assert(!active && ram[0x449] == 3 && mode == 0x29);
  for (int i = 0x8000; i < 0x8000 + 4000; i += 2) assert(vram[i] == 0 && vram[i + 1] == 7);
  const uint8_t identify[] = {0xb8, 0x00, 0x1a, 0xcd, 0x10, 0xf4};
  program(identify, sizeof(identify));
  assert(i8086::AL() == 0x1a && i8086::BL() == 0x0c);
  puts("BIOS ROM: boot initialization, 13h/93h/03h transitions, DAC services and MCGA identification: PASS");
  if (argc > 1) {
    auto file = fopen(argv[1], "rb"); assert(file);
    size_t size = fread(ram + 0x10100, 1, 0xff00, file); fclose(file); assert(size > 0);
    diagnostic = true;
    assert(audio.begin(10000));
    i8086::reset();
    i8086::setCS(0x1000); i8086::setIP(0x100); i8086::setSS(0x1000); i8086::setSP(0xfffe);
    for (unsigned i = 0; !dosExit && i < 500000; ++i) {
      simulatedMicros += 100;
      if (i % 555 == 0) {
        uint16_t tick = ram[0x46c] | (uint16_t(ram[0x46d]) << 8);
        ++tick; ram[0x46c] = tick; ram[0x46d] = tick >> 8;
      }
      audio.renderSample(ram);
      if (audio.irqRequested() && !(picMask & 32) && i8086::IRQ(13)) audio.irqDelivered();
      i8086::step();
    }
    assert(dosExit && dosSuccess);
    puts("MICRODOS.COM: executed with real CPU/BIOS and emulated DSP, DMA and IRQ5: PASS");
  }
}
