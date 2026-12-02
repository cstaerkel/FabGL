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
private:
  uint8_t seq[256], gc[256], attr[32], palette[768];
  uint8_t seqIndex, gcIndex, attrIndex, readIndex, writeIndex;
  uint8_t readComponent, writeComponent, mask, dacState, misc;
  bool attrData;
};
