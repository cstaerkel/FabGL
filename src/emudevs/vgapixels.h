// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

namespace fabgl {
// Packed 4bpp -> raw RGB222 DMA bytes, including ESP32 I2S word ordering.
// Kept inline so the scanline ISR never calls a flash-resident helper.
static inline __attribute__((always_inline)) void decodeVGA16Line(
    uint8_t const * src, uint8_t * dest, uint16_t const * pairs)
{
  auto out = (uint32_t*) dest;
  for (int x = 0; x < 320; x += 2)
    *out++ = uint32_t(pairs[src[x + 1]]) | (uint32_t(pairs[src[x]]) << 16);
}
}
