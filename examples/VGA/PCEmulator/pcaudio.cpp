// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define PC_AUDIO_IRAM IRAM_ATTR
#endif
#include "pcaudio.h"
#include <string.h>

PCAudio::PCAudio() : opl(nullptr), rate(MICRODOS_AUDIO_RATE),
    readPosition(0), writePosition(0), underrunCount(0) { reset(); }
PCAudio::~PCAudio() { if (opl) OPL_delete(opl); }

bool PCAudio::begin(uint32_t outputRate) {
  if (!outputRate) return false;
  rate = outputRate;
  // Synthesize at the native OPL clock. Average/decimate here to avoid the
  // library's expensive sinc resampler on the ESP32.
  if (!opl) opl = OPL_newWithType(3579545, 49716, 2); // YM3812 / OPL2
  if (!opl) return false;
  reset();
  return true;
}

void PCAudio::reset() {
  if (opl) OPL_reset(opl);
  fmActive = false;
  fmSilenceCheck = 0;
  fmPhase = pcmPhase = 0;
  oplIndex = timerControl = timerFlags = 0;
  memset(timerValue, 0, sizeof(timerValue));
  memset(timerStart, 0, sizeof(timerStart));
  dmaAddress = dmaBaseAddress = dmaCount = dmaBaseCount = 0;
  dmaPage = dmaMode = 0;
  dmaHigh = dmaTerminal = dmaTC = false;
  dmaMasked = true;
  dspReset = speaker = playing = autoPlaying = paused = false;
  irqRequest = irqStatus = false;
  command = needed = received = testRegister = 0;
  responseRead = responseWrite = 0;
  pcmRate = 11025;
  blockSize = 1;
  blockLeft = 0;
  pcmValue = 0;
  // Do not change queue positions here: the consumer may be in an ISR.
  // Already queued audio drains in at most TargetFill / rate seconds.
}

bool PCAudio::handles(uint16_t p) {
  return p <= 0x0f || p == 0x83 || (p >= 0x220 && p <= 0x22f)
      || p == 0x388 || p == 0x389;
}

void PCAudio::reply(uint8_t value) {
  if (uint8_t(responseWrite - responseRead) < sizeof(responses))
    responses[responseWrite++ & 7] = value;
}
void PCAudio::raiseIRQ() {
  if (!irqStatus) irqRequest = true;
  irqStatus = true;
}
void PCAudio::startDMA(bool autoInit, uint32_t count) {
  autoPlaying = autoInit;
  blockLeft = count;
  playing = true;
  paused = false;
  pcmPhase = 0;
}

void PCAudio::dspWrite(uint8_t value) {
  if (needed) {
    args[received++] = value;
    if (--needed) return;
    switch (command) {
      case 0x10: pcmValue = int(args[0]) - 128; break;
      case 0x40: pcmRate = 1000000u / (256u - args[0]); break;
      case 0x14: startDMA(false, 1u + args[0] + (uint32_t(args[1]) << 8)); break;
      case 0x48: blockSize = 1u + args[0] + (uint32_t(args[1]) << 8); break;
      case 0xe0: reply(~args[0]); break;
      case 0xe4: testRegister = args[0]; break;
    }
    return;
  }
  command = value;
  received = 0;
  switch (value) {
    case 0x10: case 0x40: case 0xe0: case 0xe4: needed = 1; break;
    case 0x14: case 0x48: needed = 2; break;
    case 0x1c: startDMA(true, blockSize); break;
    case 0xd0: paused = true; break;
    case 0xd4: paused = false; break;
    case 0xda: autoPlaying = false; break;
    case 0xd1: speaker = true; break;
    case 0xd3: speaker = false; break;
    case 0xd8: reply(speaker ? 0xff : 0); break;
    case 0xe1: reply(2); reply(1); break; // DSP 2.01: basic SB2, no SB16
    case 0xe8: reply(testRegister); break;
    case 0xf2: raiseIRQ(); break;
    default: break; // Recording, ADPCM, high-speed and SB16 are unsupported.
  }
}

void PCAudio::oplWrite(uint8_t value, uint64_t now) {
  if (oplIndex == 2 || oplIndex == 3) timerValue[oplIndex - 2] = value;
  if (oplIndex == 4) {
    if (value & 0x80) timerFlags = 0;
    else {
      for (int i = 0; i < 2; ++i)
        if ((value & (1 << i)) && !(timerControl & (1 << i))) timerStart[i] = now;
      timerControl = value;
      timerFlags &= ~((value & 0x60));
    }
  }
  if (opl) OPL_writeReg(opl, oplIndex, value);
  if ((oplIndex >= 0xb0 && oplIndex <= 0xb8 && (value & 0x20))
      || (oplIndex == 0xbd && (value & 0x1f)) || (oplIndex == 8 && (value & 0x80))) {
    fmActive = true;
    fmSilenceCheck = 0;
  }
}

uint8_t PCAudio::oplStatus(uint64_t now) {
  for (int i = 0; i < 2; ++i) {
    uint8_t flag = 0x40 >> i;
    if ((timerControl & (1 << i)) && !(timerControl & flag)
        && now - timerStart[i] >= (256u - timerValue[i]) * (i ? 320u : 80u))
      timerFlags |= flag;
  }
  // YM3812 identification bits distinguish OPL2 from OPL3 in DOS drivers.
  return 0x06 | timerFlags | (timerFlags ? 0x80 : 0x00);
}

void PCAudio::write(uint16_t p, uint8_t value, uint64_t now) {
  if (p <= 7) {
    if (p == 2 || p == 3) {
      uint16_t & current = p == 2 ? dmaAddress : dmaCount;
      current = dmaHigh ? (current & 255) | (uint16_t(value) << 8) : (current & 0xff00) | value;
      if (p == 2) dmaBaseAddress = current; else dmaBaseCount = current;
      dmaTerminal = false;
    }
    dmaHigh = !dmaHigh;
  } else switch (p) {
    case 0x0a: if ((value & 3) == 1) dmaMasked = value & 4; break;
    case 0x0b: if ((value & 3) == 1) dmaMode = value; break;
    case 0x0c: dmaHigh = false; break;
    case 0x0d: dmaHigh = dmaTC = false; dmaMasked = true; break;
    case 0x0e: dmaMasked = false; break;
    case 0x0f: dmaMasked = value & 2; break;
    case 0x83: dmaPage = value; break;
    case 0x220: case 0x228: case 0x388: oplIndex = value; break;
    case 0x221: case 0x229: case 0x389: oplWrite(value, now); break;
    case 0x226:
      if (value & 1) {
        playing = paused = autoPlaying = false;
        pcmValue = 0;
        speaker = false;
        irqRequest = irqStatus = false;
        needed = received = 0;
        responseRead = responseWrite = 0;
      } else if (dspReset) reply(0xaa);
      dspReset = value & 1;
      break;
    case 0x22c: if (!dspReset) dspWrite(value); break;
  }
}

uint8_t PCAudio::read(uint16_t p, uint64_t now) {
  if (p <= 7) {
    uint16_t value = p == 2 ? dmaAddress : p == 3 ? dmaCount : 0xffff;
    uint8_t result = dmaHigh ? value >> 8 : value;
    dmaHigh = !dmaHigh;
    return result;
  }
  switch (p) {
    case 8: { uint8_t status = dmaTC ? 2 : 0; dmaTC = false; return status; }
    case 0x83: return dmaPage;
    case 0x220: case 0x228: case 0x388: return oplStatus(now);
    case 0x221: case 0x229: case 0x389: return 0xff;
    case 0x22a: return responseRead != responseWrite ? responses[responseRead++ & 7] : 0xff;
    case 0x22c: return dspReset ? 0x80 : 0;
    case 0x22e:
      irqStatus = irqRequest = false;
      return responseRead != responseWrite ? 0x80 : 0;
    default: return 0xff;
  }
}

bool PCAudio::dmaSample(uint8_t const * memory) {
  if (dmaMasked || dmaTerminal || (dmaMode & 0x0c) != 8) return false;
  uint32_t address = (uint32_t(dmaPage) << 16) | dmaAddress;
  // DMA may only read conventional RAM. Never read beyond the 1 MiB allocation
  // or use the unmapped VGA hole in the PSRAM backing store.
  pcmValue = address < 0xa0000 ? int(memory[address]) - 128 : 0;
  dmaAddress += (dmaMode & 0x20) ? -1 : 1;
  if (dmaCount-- == 0) {
    dmaTC = true;
    if (dmaMode & 0x10) { dmaAddress = dmaBaseAddress; dmaCount = dmaBaseCount; }
    else dmaTerminal = true;
  }
  if (--blockLeft == 0) {
    raiseIRQ();
    if (autoPlaying) blockLeft = blockSize;
    else playing = false;
  }
  return true;
}

int PCAudio::renderSample(uint8_t const * memory) {
  int fm = 0;
  if ((fmActive || !fmIdleOptimization) && opl) {
    fmPhase += 49716;
    unsigned n = 0;
    while (fmPhase >= rate) { fmPhase -= rate; fm += OPL_calc(opl); ++n; }
    if (n) fm /= int(n * 256); // 16-bit OPL mix -> signed 8-bit
    // Keep every release tail. Once all 18 envelopes are fully muted and no
    // key/CSM source can retrigger them, stop the expensive idle synthesis.
    if (fmIdleOptimization && !opl->slot_key_status && !opl->csm_mode && (++fmSilenceCheck & 255) == 0) {
      bool silent = true;
      for (unsigned i = 0; i < 18; ++i) if (opl->slot[i].eg_out < 0x1f0) silent = false;
      if (silent) { fmActive = false; fmPhase = 0; }
    }
  }
  if (playing && !paused) {
    pcmPhase += pcmRate;
    while (pcmPhase >= rate && playing) {
      pcmPhase -= rate;
      if (!dmaSample(memory)) { pcmPhase = 0; break; }
    }
  }
  int mixed = fm + (speaker && !paused ? pcmValue : 0);
  return mixed < -127 ? -127 : mixed > 127 ? 127 : mixed;
}

void PCAudio::service(uint8_t const * memory, unsigned budget) {
  uint32_t out = __atomic_load_n(&writePosition, __ATOMIC_RELAXED);
  uint32_t in = __atomic_load_n(&readPosition, __ATOMIC_ACQUIRE);
  while (budget-- && out - in < TargetFill) {
    samples[out++ & (QueueSize - 1)] = renderSample(memory);
  }
  __atomic_store_n(&writePosition, out, __ATOMIC_RELEASE);
}

int PC_AUDIO_IRAM PCAudio::popSample() {
  uint32_t in = __atomic_load_n(&readPosition, __ATOMIC_RELAXED);
  uint32_t out = __atomic_load_n(&writePosition, __ATOMIC_ACQUIRE);
  if (in == out) {
    __atomic_fetch_add(&underrunCount, 1u, __ATOMIC_RELAXED);
    return 0;
  }
  int value = samples[in & (QueueSize - 1)];
  __atomic_store_n(&readPosition, in + 1, __ATOMIC_RELEASE);
  return value;
}
