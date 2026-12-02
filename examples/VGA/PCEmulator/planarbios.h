// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pcvideo.h"
#include "emudevs/i8086.h"
using fabgl::i8086;

// Mode 12h BIOS services operate on the plane backing store and update the
// internal packed scanout mirror without disturbing guest GC/SEQ/latch state.
inline bool handlePlanarBIOS(PCVideo * v, uint8_t * m_memory)
{
  uint8_t ah = i8086::AH(), al = i8086::AL();
  auto cursor = m_memory + 0x450;
  if (ah == 0x0c) { v->pixel(i8086::CX(), i8086::DX(), al & 15, al & 128); return false; }
  if (ah == 0x0d) { i8086::setAL(v->pixel(i8086::CX(), i8086::DX())); return false; }
  if (ah == 6 || ah == 7) {
    unsigned l = i8086::CL(), t = i8086::CH(), r = i8086::DL(), b = i8086::DH();
    if (r > 79) r = 79;
    if (b > 29) b = 29;
    if (l > r || t > b) return false;
    v->scroll(l, t * 16, r - l + 1, (b - t + 1) * 16, al * 16, i8086::BH() & 15, ah == 7);
    return false;
  }
  if (ah == 0x10) {
    auto attrWrite = [&](unsigned index, uint8_t value) {
      v->read(0x3da); v->write(0x3c0, index); v->write(0x3c0, value);
    };
    auto attrRead = [&](unsigned index) {
      v->read(0x3da); v->write(0x3c0, index); return v->read(0x3c1);
    };
    uint32_t table = i8086::ES() * 16 + i8086::DX();
    switch (al) {
      case 0: if (i8086::BL() < 16) attrWrite(i8086::BL(), i8086::BH()); break;
      case 1: attrWrite(0x11, i8086::BH()); break;
      case 2:
        for (unsigned i = 0; i < 17; ++i) attrWrite(i == 16 ? 0x11 : i, m_memory[(table + i) & 0xfffff]);
        break;
      case 3: attrWrite(0x10, (attrRead(0x10) & ~8) | ((i8086::BL() & 1) << 3)); break;
      case 7: if (i8086::BL() < 16) i8086::setBH(attrRead(i8086::BL())); break;
      case 8: i8086::setBH(attrRead(0x11)); break;
      case 9:
        for (unsigned i = 0; i < 17; ++i) m_memory[(table + i) & 0xfffff] = attrRead(i == 16 ? 0x11 : i);
        break;
      case 0x10:
        v->write(0x3c8, i8086::BL());
        v->write(0x3c9, i8086::DH()); v->write(0x3c9, i8086::CH()); v->write(0x3c9, i8086::CL());
        break;
      case 0x12:
        v->write(0x3c8, i8086::BL());
        for (unsigned i = 0; i < unsigned(i8086::CX()) * 3; ++i) v->write(0x3c9, m_memory[(table + i) & 0xfffff]);
        break;
      case 0x15:
        v->write(0x3c7, i8086::BL());
        i8086::setDH(v->read(0x3c9)); i8086::setCH(v->read(0x3c9)); i8086::setCL(v->read(0x3c9));
        break;
      case 0x17:
        v->write(0x3c7, i8086::BL());
        for (unsigned i = 0; i < unsigned(i8086::CX()) * 3; ++i) m_memory[(table + i) & 0xfffff] = v->read(0x3c9);
        break;
      default: break;
    }
    return true;
  }
  if (ah == 8) { i8086::setAX(0); return false; } // Graphics glyph recognition is not implemented.
  if ((ah != 9 && ah != 0x0a && ah != 0x0e) || i8086::BH()) return false;
  unsigned col = cursor[0], row = cursor[1];
  uint8_t color = i8086::BL();
  uint32_t font = (m_memory[0x10c] | (uint32_t(m_memory[0x10d]) << 8))
                + ((m_memory[0x10e] | (uint32_t(m_memory[0x10f]) << 8)) << 4);
  if (font + unsigned(al) * 16 + 16 > 0x100000) return false;
  if (ah == 9 || ah == 0x0a) {
    unsigned position = row * 80 + col;
    for (unsigned i = 0; i < i8086::CX() && position + i < 2400; ++i)
      v->glyph((position + i) % 80, (position + i) / 80, m_memory + font + unsigned(al) * 16, color);
    return false;
  }
  switch (al) {
    case 7: break;
    case 8: if (col) --col; break;
    case 13: col = 0; break;
    case 10: ++row; break;
    default: v->glyph(col, row, m_memory + font + unsigned(al) * 16, color & 15); ++col; break;
  }
  if (col >= 80) { col = 0; ++row; }
  if (row >= 30) { v->scroll(0, 0, 80, 480, 16, 0); row = 29; }
  cursor[0] = col; cursor[1] = row;
  return false;
}
