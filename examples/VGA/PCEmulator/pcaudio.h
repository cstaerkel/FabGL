// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "src/emu8950/emu8950.h"

#ifndef MICRODOS_AUDIO_RATE
#define MICRODOS_AUDIO_RATE 16000
#endif
#ifndef PC_AUDIO_IRAM
#define PC_AUDIO_IRAM
#endif

// All device state belongs to the emulator task. Only popSample() runs in the
// DAC ISR; the SPSC queue contains samples in internal RAM, never PSRAM.
class PCAudio {
public:
  PCAudio();
  ~PCAudio();
  PCAudio(PCAudio const &) = delete;
  PCAudio & operator=(PCAudio const &) = delete;
  bool begin(uint32_t outputRate);
  void reset();
  static bool handles(uint16_t port);
  void write(uint16_t port, uint8_t value, uint64_t now);
  uint8_t read(uint16_t port, uint64_t now);
  int renderSample(uint8_t const * memory);
  void service(uint8_t const * memory, unsigned budget = 32);
  int PC_AUDIO_IRAM popSample();
  bool irqRequested() const { return irqRequest; }
  void irqDelivered() { irqRequest = false; }
  uint32_t underruns() const { return __atomic_load_n(&underrunCount, __ATOMIC_RELAXED); }
  bool fmRunning() const { return opl && (fmActive || !fmIdleOptimization); }
  void setFMIdleOptimization(bool enabled) { fmIdleOptimization = enabled; }
private:
  void dspWrite(uint8_t value);
  void reply(uint8_t value);
  void raiseIRQ();
  void startDMA(bool autoInit, uint32_t count);
  bool dmaSample(uint8_t const * memory);
  void oplWrite(uint8_t value, uint64_t now);
  uint8_t oplStatus(uint64_t now);
  OPL * opl;
  uint32_t rate, fmPhase, pcmPhase;
  bool fmActive;
  uint32_t fmSilenceCheck;
  bool fmIdleOptimization = true;
  uint8_t oplIndex, timerValue[2], timerControl, timerFlags;
  uint64_t timerStart[2];
  uint16_t dmaAddress, dmaBaseAddress, dmaCount, dmaBaseCount;
  uint8_t dmaPage, dmaMode;
  bool dmaHigh, dmaMasked, dmaTerminal, dmaTC;
  bool dspReset, speaker, playing, autoPlaying, paused;
  bool irqRequest, irqStatus;
  uint8_t command, needed, received, args[2], testRegister;
  uint8_t responses[8], responseRead, responseWrite;
  uint32_t pcmRate, blockSize, blockLeft;
  int pcmValue;
  enum { QueueSize = 512, TargetFill = 256 };
  int8_t samples[QueueSize];
  uint32_t readPosition, writePosition, underrunCount;
};
