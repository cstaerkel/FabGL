// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string.h>
#include "vgapalette.h"

// VGA modes 12h (planar) and 13h (packed pixels). Mode X is not emulated.
class PCVideo {
public:
  PCVideo() : planes(nullptr), rows(nullptr) {
    for (unsigned b = 0; b < 256; ++b) {
      uint32_t v = 0;
      for (unsigned pixel = 0; pixel < 8; ++pixel)
        if (b & (0x80 >> pixel)) v |= 1u << (8 * (pixel / 2) + (pixel & 1 ? 0 : 4));
      spread[b] = v;
    }
    reset();
  }
  void reset() {
    memset(seq, 0, sizeof(seq));
    memset(gc, 0, sizeof(gc));
    memset(attr, 0, sizeof(attr));
    memset(crtc, 0, sizeof(crtc)); crtcIndex = 0;
    seqIndex = gcIndex = attrIndex = readIndex = writeIndex = 0;
    readComponent = writeComponent = 0;
    attrData = false;
    planar = false;
    memset(latch, 0, sizeof(latch));
    mask = 255;
    dacState = 0;
    misc = 0x63;
    memcpy(palette, defaultVGAPalette, sizeof(palette));
  }
  bool mode13() const { return (gc[5] & 0x40) != 0; }
  bool mode12() const { return planar; }
  void prepareMode12(uint8_t * planeMemory, uint8_t * const * displayRows) {
    // Display rows must be internal RAM and aligned to four bytes.
    reset();
    planes = planeMemory;
    rows = displayRows;
    planar = true;
    seq[2] = 15;
    gc[6] = 5; gc[7] = 15; gc[8] = 255;
    attr[0x10] = 1; attr[0x12] = 15;
    static const uint8_t mode12CRTC[25] = {
      0x5f,0x4f,0x50,0x82,0x54,0x80,0x0b,0x3e,0x00,0x40,0,0,0,0,0,0,
      0xea,0x8c,0xdf,0x28,0,0xe7,0x04,0xe3,0xff
    };
    memcpy(crtc, mode12CRTC, sizeof(mode12CRTC));
    for (unsigned i = 0; i < 16; ++i)
      attr[i] = i < 6 ? i : i == 6 ? 20 : i == 7 ? 7 : i + 48;
    // EGA-compatible 64-entry DAC palette used by VGA mode 12h.
    for (unsigned i = 0; i < 64; ++i) {
      palette[i * 3] = (i & 4 ? 42 : 0) + (i & 32 ? 21 : 0);
      palette[i * 3 + 1] = (i & 2 ? 42 : 0) + (i & 16 ? 21 : 0);
      palette[i * 3 + 2] = (i & 1 ? 42 : 0) + (i & 8 ? 21 : 0);
    }
  }
  bool planarReady() const { return planar && (gc[6] & 0x0d) == 5 && !(gc[5] & 0x50); }
  // Returns the changed palette index, or -1. -2 means mask changed.
  int write(uint16_t port, uint8_t value) {
    switch (port) {
      case 0x3c0:
        if (attrData) { attr[attrIndex & 31] = value; attrData = false; return -3; }
        else attrIndex = value;
        attrData = !attrData;
        break;
      case 0x3c2: misc = value; break;
      case 0x3c4: seqIndex = value; break;
      case 0x3c5: seq[seqIndex] = value; break;
      case 0x3c6: mask = value; return -2;
      case 0x3c7: readIndex = value; readComponent = 0; dacState = 3; break;
      case 0x3c8: writeIndex = value; writeComponent = 0; dacState = 0; break;
      case 0x3c9: {
        unsigned index = writeIndex;
        palette[index * 3 + writeComponent] = value & 63;
        if (++writeComponent == 3) { writeComponent = 0; ++writeIndex; }
        return index;
      }
      case 0x3ce: gcIndex = value; break;
      case 0x3cf: gc[gcIndex] = value; if (gcIndex == 5 && (value & 0x40)) planar = false; break;
      case 0x3d4: crtcIndex = value; break;
      case 0x3d5: crtc[crtcIndex] = value; break;
    }
    return -1;
  }
  uint8_t read(uint16_t port) {
    switch (port) {
      case 0x3c0: return attrIndex;
      case 0x3c1: return attr[attrIndex & 31];
      case 0x3c4: return seqIndex;
      case 0x3c5: return seq[seqIndex];
      case 0x3c6: return mask;
      case 0x3c7: return dacState;
      case 0x3c8: return writeIndex;
      case 0x3c9: {
        uint8_t value = palette[readIndex * 3 + readComponent];
        if (++readComponent == 3) { readComponent = 0; ++readIndex; }
        return value;
      }
      case 0x3cc: return misc;
      case 0x3ce: return gcIndex;
      case 0x3cf: return gc[gcIndex];
      case 0x3d4: return crtcIndex;
      case 0x3d5: return crtc[crtcIndex];
      case 0x3da: attrData = false; return 0;
      default: return 0xff;
    }
  }
  uint8_t const * color(unsigned index) const { return palette + 3 * (index & mask); }
  uint8_t const * displayColor(unsigned index) const {
    unsigned dac = attr[index & attr[0x12] & 15] & 63;
    if (attr[0x10] & 0x80) dac = (dac & 15) | ((attr[0x14] & 3) << 4);
    return color(dac | ((attr[0x14] & 12) << 4));
  }

  uint8_t readPlanar(int address) {
    uint32_t offset = uint32_t(address) - 0xa0000u;
    if (!planes || offset >= 65536) return 255;
    for (unsigned p = 0; p < 4; ++p) latch[p] = planes[p * 65536 + offset];
    if (!(gc[5] & 8)) return latch[gc[4] & 3];
    uint8_t result = 255;
    for (unsigned p = 0; p < 4; ++p)
      if (gc[7] & (1 << p)) result &= uint8_t(~(latch[p] ^ (gc[2] & (1 << p) ? 255 : 0)));
    return result;
  }
  void writePlanar(int address, uint8_t value) {
    uint32_t offset = uint32_t(address) - 0xa0000u;
    if (!planes || offset >= 65536) return;
    unsigned mode = gc[5] & 3, rotate = gc[3] & 7;
    uint8_t rotated = uint8_t((uint16_t(value) >> rotate) | (uint16_t(value) << (8 - rotate)));
    uint8_t bits = mode == 3 ? rotated & gc[8] : gc[8];
    for (unsigned p = 0; p < 4; ++p) {
      if (!(seq[2] & (1 << p))) continue;
      uint8_t data;
      if (mode == 1) data = latch[p];
      else {
        if (mode == 2) data = value & (1 << p) ? 255 : 0;
        else if (mode == 3 || (gc[1] & (1 << p))) data = gc[0] & (1 << p) ? 255 : 0;
        else data = rotated;
        if (mode != 3) switch ((gc[3] >> 3) & 3) {
          case 1: data &= latch[p]; break;
          case 2: data |= latch[p]; break;
          case 3: data ^= latch[p]; break;
        }
        data = (data & bits) | (latch[p] & uint8_t(~bits));
      }
      planes[p * 65536 + offset] = data;
    }
    mirror(offset);
  }
  void rebuildMirror() { for (unsigned i = 0; i < 38400; ++i) mirror(i); }
  bool fillPlanar(int address, uint16_t value, int width, int count) {
    uint32_t offset = uint32_t(address) - 0xa0000u;
    if (!planes || (width != 1 && width != 2) || count < 0 || offset >= 65536
        || unsigned(count) > (65536 - offset) / width || (gc[5] & 3)
        || (gc[3] & 31) || gc[1] || gc[8] != 255 || (seq[2] & 15) != 15
        || (uint8_t(value) != 0 && uint8_t(value) != 255)
        || (width == 2 && uint8_t(value) != uint8_t(value >> 8))) return false;
    unsigned size = width * count;
    for (unsigned p = 0; p < 4; ++p) memset(planes + p * 65536 + offset, uint8_t(value), size);
    // Opaque all-plane black/white fills can update the packed mirror directly.
    unsigned end = offset + size < 38400 ? offset + size : 38400;
    while (offset < end) {
      unsigned y = offset / 80, x = offset % 80;
      unsigned run = end - offset < 80 - x ? end - offset : 80 - x;
      memset(rows[y] + x * 4, uint8_t(value), run * 4);
      offset += run;
    }
    return true;
  }
  uint8_t pixel(unsigned x, unsigned y) const {
    if (x >= 640 || y >= 480 || !planes) return 0;
    unsigned offset = y * 80 + x / 8;
    uint8_t result = 0, bit = 0x80 >> (x & 7);
    for (unsigned p = 0; p < 4; ++p) if (planes[p * 65536 + offset] & bit) result |= 1 << p;
    return result;
  }
  void pixel(unsigned x, unsigned y, uint8_t color, bool xored = false) {
    if (x >= 640 || y >= 480 || !planes) return;
    unsigned offset = y * 80 + x / 8;
    uint8_t bit = 0x80 >> (x & 7);
    for (unsigned p = 0; p < 4; ++p) {
      auto dst = planes + p * 65536 + offset;
      if (xored) { if (color & (1 << p)) *dst ^= bit; }
      else *dst = (*dst & ~bit) | (color & (1 << p) ? bit : 0);
    }
    mirror(offset);
  }
  void glyph(unsigned col, unsigned row, uint8_t const * font, uint8_t color) {
    if (col >= 80 || row >= 30 || !planes) return;
    for (unsigned y = 0; y < 16; ++y) {
      unsigned offset = (row * 16 + y) * 80 + col;
      for (unsigned p = 0; p < 4; ++p) {
        auto dst = planes + p * 65536 + offset;
        if (color & 0x80) { if (color & (1 << p)) *dst ^= font[y]; }
        else *dst = color & (1 << p) ? font[y] : 0;
      }
      mirror(offset);
    }
  }
  void scroll(unsigned left, unsigned top, unsigned width, unsigned height,
              unsigned lines, uint8_t color, bool down = false) {
    if (!planes || left >= 80 || top >= 480 || width > 80 - left || height > 480 - top) return;
    if (!lines || lines > height) lines = height;
    for (unsigned i = 0; i < height; ++i) {
      unsigned y = down ? height - 1 - i : i;
      bool copy = down ? y >= lines : y + lines < height;
      unsigned dst = (top + y) * 80 + left;
      unsigned src = (top + (down ? y - lines : y + lines)) * 80 + left;
      for (unsigned x = 0; x < width; ++x) {
        for (unsigned p = 0; p < 4; ++p)
          planes[p * 65536 + dst + x] = copy ? planes[p * 65536 + src + x] : color & (1 << p) ? 255 : 0;
        mirror(dst + x);
      }
    }
  }

  // Shared 64 KiB backing store: packed VGA at A0000h or legacy at B0000h.
  // One offset check per word, including safe odd-address accesses. Open-bus
  // bytes at either edge must not overrun the internal allocation.
  static uint8_t readMemory8(uint8_t const * memory, bool vga, int address) {
    uint32_t offset = uint32_t(address) - (vga ? 0xa0000u : 0xb0000u);
    return offset < 65536 ? memory[offset] : 0xff;
  }
  static uint16_t readMemory16(uint8_t const * memory, bool vga, int address) {
    uint32_t offset = uint32_t(address) - (vga ? 0xa0000u : 0xb0000u);
    if (offset < 65535) return memory[offset] | (uint16_t(memory[offset + 1]) << 8);
    if (offset == 65535) return memory[offset] | 0xff00;
    if (offset == UINT32_MAX) return 0xff | (uint16_t(memory[0]) << 8);
    return 0xffff;
  }
  static void writeMemory8(uint8_t * memory, bool vga, int address, uint8_t value) {
    uint32_t offset = uint32_t(address) - (vga ? 0xa0000u : 0xb0000u);
    if (offset < 65536) memory[offset] = value;
  }
  static void writeMemory16(uint8_t * memory, bool vga, int address, uint16_t value) {
    uint32_t offset = uint32_t(address) - (vga ? 0xa0000u : 0xb0000u);
    if (offset < 65535) { memory[offset] = value; memory[offset + 1] = value >> 8; }
    else if (offset == 65535) memory[offset] = value;
    else if (offset == UINT32_MAX) memory[0] = value >> 8;
  }
  static bool fillMemory(uint8_t * memory, bool vga, int address, uint16_t value, int width, int count) {
    uint32_t offset = uint32_t(address) - (vga ? 0xa0000u : 0xb0000u);
    if ((width != 1 && width != 2) || count < 0 || offset >= 65536
        || uint32_t(count) > (65536 - offset) / width) return false;
    unsigned bytes = width * count;
    auto dst = memory + offset;
    if (width == 1 || uint8_t(value) == uint8_t(value >> 8)) memset(dst, uint8_t(value), bytes);
    else for (unsigned i = 0; i < bytes; i += 2) { dst[i] = value; dst[i + 1] = value >> 8; }
    return true;
  }
private:
  void mirror(unsigned offset) {
    if (!rows || offset >= 38400) return;
    uint32_t pixels = spread[planes[offset]] | (spread[planes[65536 + offset]] << 1)
                    | (spread[planes[131072 + offset]] << 2) | (spread[planes[196608 + offset]] << 3);
    auto dst = rows[offset / 80] + (offset % 80) * 4;
    *(uint32_t*)dst = pixels;
  }
  uint8_t * planes;
  uint8_t * const * rows;
  uint32_t spread[256];
  uint8_t latch[4];
  uint8_t crtc[256], crtcIndex;
  bool planar;
  uint8_t seq[256], gc[256], attr[32], palette[768];
  uint8_t seqIndex, gcIndex, attrIndex, readIndex, writeIndex;
  uint8_t readComponent, writeComponent, mask, dacState, misc;
  bool attrData;
};
