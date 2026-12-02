// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string.h>
#include "vgapalette.h"

// Register subset for packed-pixel mode 13h. No planar/Mode X emulation.
class PCVideo {
public:
  PCVideo() { reset(); }
  void reset() {
    memset(seq, 0, sizeof(seq));
    memset(gc, 0, sizeof(gc));
    memset(attr, 0, sizeof(attr));
    seqIndex = gcIndex = attrIndex = readIndex = writeIndex = 0;
    readComponent = writeComponent = 0;
    attrData = false;
    mask = 255;
    dacState = 0;
    misc = 0x63;
    memcpy(palette, defaultVGAPalette, sizeof(palette));
  }
  bool mode13() const { return (gc[5] & 0x40) != 0; }
  // Returns the changed palette index, or -1. -2 means mask changed.
  int write(uint16_t port, uint8_t value) {
    switch (port) {
      case 0x3c0:
        if (attrData) attr[attrIndex & 31] = value;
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
      case 0x3cf: gc[gcIndex] = value; break;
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
      case 0x3da: attrData = false; return 0;
      default: return 0xff;
    }
  }
  uint8_t const * color(unsigned index) const { return palette + 3 * (index & mask); }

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
  uint8_t seq[256], gc[256], attr[32], palette[768];
  uint8_t seqIndex, gcIndex, attrIndex, readIndex, writeIndex;
  uint8_t readComponent, writeComponent, mask, dacState, misc;
  bool attrData;
};
