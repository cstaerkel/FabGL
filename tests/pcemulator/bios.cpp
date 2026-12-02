// Runs the shipped BIOS ROM in the real 8086 interpreter, without ESP32 drivers.
#include "emudevs/i8086.h"
#include "pcvideo.h"
#include "pcaudio.h"
#include "planarbios.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
using fabgl::i8086;
alignas(16) static uint8_t ram[0x110000];
alignas(4) static uint8_t vram[65536];
static uint8_t planes[4 * 65536];
alignas(4) static uint8_t highFrame[280 * 320];
static uint8_t * rows[480];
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
static char const * previewPath;
static void out(void *, int port, uint8_t value) {
  if (diagnostic && PCAudio::handles(port)) { audio.write(port, value, simulatedMicros); return; }
  if (port == 0x21) picMask = value;
  if (active && (port == 0x3d4 || port == 0x3d5)) { video.write(port, value); return; }
  if (port >= 0x3c0 && port <= 0x3cf) {
    bool was = video.mode13();
    video.write(port, value);
    if (!was && video.mode13()) { active = true; ++mode13Count; }
    if (video.planarReady() && !active) active = true;
    if (was && !video.mode13()) active = false;
  }
  if (port == 0x3d4) windex = value;
  if (port == 0x3d5) crtc[windex] = value;
  if (port == 0x3d8) mode = value;
}
static uint8_t in(void *, int port) {
  if (diagnostic && PCAudio::handles(port)) return audio.read(port, simulatedMicros);
  if (port == 0x21) return picMask;
  if (active && (port == 0x3d4 || port == 0x3d5)) return video.read(port);
  if (port >= 0x3c0 && port <= 0x3cf) return video.read(port);
  if (port == 0x3da) { video.read(port); return (++syncCount & 7) ? 9 : 0; }
  if (port == 0x3d5) return crtc[windex];
  return 0;
}
static uint8_t r8(void *, int addr) { return active && video.mode12() ? video.readPlanar(addr) : PCVideo::readMemory8(vram, active, addr); }
static void w8(void *, int addr, uint8_t value) { if (active && video.mode12()) video.writePlanar(addr, value); else PCVideo::writeMemory8(vram, active, addr, value); }
static uint16_t r16(void * c, int addr) { uint16_t lo = r8(c, addr); return lo | (uint16_t(r8(c, addr + 1)) << 8); }
static void w16(void * c, int addr, uint16_t value) { w8(c, addr, value); w8(c, addr + 1, value >> 8); }
static bool fill(void *, int addr, uint16_t value, int width, int count) {
  return active && video.mode12() ? video.fillPlanar(addr, value, width, count) : PCVideo::fillMemory(vram, active, addr, value, width, count);
}
static bool interrupt(void *, int num) {
  if (diagnostic && num == 0x16) {
    if (previewPath && active && video.mode12()) {
      auto file = fopen(previewPath, "wb"); assert(file);
      fprintf(file, "P6\n640 480\n255\n");
      for (unsigned y = 0; y < 480; ++y) for (unsigned x = 0; x < 640; ++x) {
        auto rgb = video.displayColor(video.pixel(x, y));
        uint8_t physical[3] = {uint8_t((rgb[0] >> 4) * 85), uint8_t((rgb[1] >> 4) * 85), uint8_t((rgb[2] >> 4) * 85)};
        fwrite(physical, 1, 3, file);
      }
      fclose(file);
    }
    i8086::setAX(0x3920); return true;
  }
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
        dosSuccess = strncmp(str, "SB DMA1/IRQ5: PASS", 17) == 0 || strncmp(str, "VGA12: PASS", 11) == 0;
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
        video.reset();
        if ((i8086::AL() & 0x7f) == 0x12) { video.prepareMode12(planes, rows); video.rebuildMirror(); }
        active = false;
      } else if (active && video.mode12()) handlePlanarBIOS(&video, ram);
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
  if (argc > 2) previewPath = argv[2];
  for (unsigned y = 0; y < 480; ++y) rows[y] = y < 200 ? vram + y * 320 : highFrame + (y - 200) * 320;
  memcpy(ram + 0xf0100, rom, sizeof(rom));
  const uint8_t jump[] = {0xea, 0x00, 0x01, 0x00, 0xf0};
  memcpy(ram + 0xffff0, jump, sizeof(jump));
  i8086::setMemory(ram); i8086::setCallbacks(nullptr, in, out, w8, w16, r8, r16, interrupt);
  i8086::setVideoMemoryFill(fill);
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
  assert(i8086::AL() == 0x1a && i8086::BL() == 0x08);
  puts("BIOS ROM: boot initialization, 13h/93h/03h transitions, DAC services and VGA identification: PASS");
  const uint8_t set12[] = {0xb8, 0x12, 0, 0xcd, 0x10, 0xf4};
  program(set12, sizeof(set12));
  assert(active && video.mode12() && ram[0x449] == 0x12 && ram[0x44a] == 80 && ram[0x484] == 29);
  for (unsigned i = 0; i < sizeof(planes); ++i) assert(planes[i] == 0);
  const uint8_t pixel12[] = {0xb9,0x7f,2, 0xba,0xdf,1, 0xb8,15,12, 0xcd,0x10, 0xb4,13, 0xcd,0x10, 0xf4};
  program(pixel12, sizeof(pixel12));
  assert(i8086::AL() == 15 && video.pixel(639,479) == 15 && (rows[479][319] & 15) == 15);
  const uint8_t preserve12[] = {0xb8,0x92,0,0xcd,0x10,0xf4};
  program(set13, sizeof(set13)); // Packed scanout reuses (and clears) the first 64 KiB.
  program(preserve12, sizeof(preserve12));
  assert(video.pixel(639,479) == 15 && (rows[479][319] & 15) == 15);
  program(set12, sizeof(set12)); assert(video.pixel(639,479) == 0);
  const uint8_t glyph12[] = {0xbb,14,0, 0xb9,1,0, 0xb8,'A',9, 0xcd,0x10, 0xf4};
  program(glyph12, sizeof(glyph12));
  unsigned font = (ram[0x10c] | (unsigned(ram[0x10d]) << 8)) + ((ram[0x10e] | (unsigned(ram[0x10f]) << 8)) << 4);
  unsigned lit = 0;
  for (unsigned y = 0; y < 16; ++y) for (unsigned x = 0; x < 8; ++x) {
    unsigned expected = ram[font + 'A' * 16 + y] & (0x80 >> x) ? 14 : 0;
    assert(video.pixel(x,y) == expected); if (expected) ++lit;
  }
  assert(lit > 0);
  const uint8_t scroll12[] = {0xb8,1,6, 0xbb,0,2, 0xb9,0,0, 0xba,79,29, 0xcd,0x10, 0xf4};
  program(scroll12, sizeof(scroll12)); assert(video.pixel(0,0) == 0 && video.pixel(0,479) == 2);
  const uint8_t attr12[] = {0xb8,0,0x10, 0xbb,4,63, 0xcd,0x10, 0xb8,7,0x10, 0xcd,0x10, 0xf4};
  program(attr12, sizeof(attr12)); assert(i8086::BH() == 63 && video.displayColor(4)[0] == 63);
  program(set3, sizeof(set3)); assert(!active && ram[0x449] == 3);
  puts("BIOS mode 12h: mode switch/preservation, last pixel, font, scroll and attribute palette: PASS");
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
    printf("DOS diagnostic %s: executed with real CPU/BIOS/devices: PASS\n", argv[1]);
  }
}
