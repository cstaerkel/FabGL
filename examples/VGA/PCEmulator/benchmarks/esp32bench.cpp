// SPDX-License-Identifier: GPL-3.0-or-later
// CPU-only ESP32/QEMU benchmark. No FabGL VGA/audio peripherals are started.
#include <Arduino.h>
#include "esp32-hal-psram.h"
extern "C" {
#include "esp_spiram.h"
}
#include "emudevs/i8086.h"
#include "emudevs/vgapixels.h"
#include "../pcvideo.h"
#include "../pcaudio.h"
using fabgl::i8086;
static uint8_t * ram;
static uint8_t * video;
static PCAudio audio;
static uint8_t in(void *, int) { return 255; }
static void out(void *, int, uint8_t) { }
static bool intr(void *, int) { return false; }
static uint8_t r8(void *, int a) { return PCVideo::readMemory8(video, true, a); }
static uint16_t r16(void *, int a) { return PCVideo::readMemory16(video, true, a); }
static void w8(void *, int a, uint8_t v) { PCVideo::writeMemory8(video, true, a, v); }
static void w16(void *, int a, uint16_t v) { PCVideo::writeMemory16(video, true, a, v); }
static bool fill(void *, int a, uint16_t v, int width, int count) { return PCVideo::fillMemory(video, true, a, v, width, count); }
static void fills(bool fast) {
  i8086::setCallbacks(nullptr, in, out, w8, w16, r8, r16, intr);
  i8086::setVideoMemoryFill(fast ? fill : nullptr);
  for (int i = 0; i < 32; ++i) {
    i8086::reset();
    i8086::setCS(0x100); i8086::setIP(0); i8086::setES(0xa000);
    i8086::setDI(0); i8086::setCX(64000); i8086::setAX(0x5a5a);
    for (int n = 0; n < 8 && !i8086::halted(); ++n) i8086::step();
  }
}
static void ramcopies(bool fast) {
  i8086::setCallbacks(nullptr, in, out, w8, w16, r8, r16, intr);
  i8086::setFastRAMStrings(fast);
  const uint8_t code[] = {0xfc, 0xbe, 0, 0, 0xf3, 0xa4, 0xf4};
  memcpy(ram + 0x1000, code, sizeof(code));
  for (int i = 0; i < 32; ++i) {
    i8086::reset();
    i8086::setCS(0x100); i8086::setIP(0); i8086::setDS(0x2000); i8086::setES(0x4000);
    i8086::setDI(0); i8086::setCX(64000);
    for (int n = 0; n < 8 && !i8086::halted(); ++n) i8086::step();
  }
}
static uint16_t pairs[256];
alignas(4) static uint8_t packed[320], decoded[640];
void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println("MICRODOS_QEMU_BENCH_BEGIN");
  if (esp_spiram_init() != ESP_OK) { Serial.println("BENCH_ERROR: PSRAM init"); return; }
  esp_spiram_init_cache();
  ram = (uint8_t*)(SOC_EXTRAM_DATA_LOW + 2 * 1024 * 1024);
  video = (uint8_t*)heap_caps_malloc(65536, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!video) { Serial.println("BENCH_ERROR: internal video allocation"); return; }
  memset(ram, 0, 0x100000);
  const uint8_t code[] = {0xfc, 0xf3, 0xaa, 0xf4};
  memcpy(ram + 0x1000, code, sizeof(code));
  i8086::setMemory(ram);
  fills(true); // warm the code paths before measuring
  int64_t start = esp_timer_get_time();
  fills(false);
  int64_t original = esp_timer_get_time() - start;
  start = esp_timer_get_time();
  fills(true);
  int64_t optimized = esp_timer_get_time() - start;
  Serial.printf("rep_stosb_32x64000,reference_us,%lld,bulk_us,%lld,ratio,%.3f\n", original, optimized, double(original) / optimized);
  memset(ram + 0x20000, 0x5a, 64000);
  ramcopies(true);
  start = esp_timer_get_time(); ramcopies(false); original = esp_timer_get_time() - start;
  start = esp_timer_get_time(); ramcopies(true); optimized = esp_timer_get_time() - start;
  Serial.printf("rep_movsb_ram_32x64000,reference_us,%lld,bulk_us,%lld,ratio,%.3f\n", original, optimized, double(original) / optimized);
  for (unsigned i = 0; i < 256; ++i) pairs[i] = (i >> 4) | ((i & 15) << 8);
  for (unsigned i = 0; i < 320; ++i) packed[i] = i;
  start = esp_timer_get_time();
  for (int frame = 0; frame < 16; ++frame)
    for (int y = 0; y < 480; ++y) {
      fabgl::decodeVGA16Line(packed, decoded, pairs);
      asm volatile("" : : "r"(decoded) : "memory");
    }
  int64_t decode = esp_timer_get_time() - start;
  Serial.printf("mode12_decode_16x480lines,us,%lld,us_per_frame,%.3f,checksum,%u\n", decode, double(decode) / 16, unsigned(decoded[0]));
  if (!audio.begin(16000)) { Serial.println("BENCH_ERROR: OPL2 init"); return; }
  auto reg = [](int r, int v) { audio.write(0x388, r, 0); audio.write(0x389, v, 0); };
  reg(0x20,1); reg(0x23,1); reg(0x40,0x10); reg(0x43,0); reg(0x60,0xf0); reg(0x63,0xf0);
  reg(0x80,0x77); reg(0x83,0x77); reg(0xa0,0x98); reg(0xb0,0x31);
  start = esp_timer_get_time();
  int checksum = 0;
  for (int i = 0; i < 16000; ++i) checksum += audio.renderSample(ram);
  Serial.printf("opl2_16000_samples,us,%lld,checksum,%d\n", esp_timer_get_time() - start, checksum);
  reg(0xb0, 0x11);
  for (int i = 0; i < 160000 && audio.fmRunning(); ++i) audio.renderSample(ram);
  audio.setFMIdleOptimization(false);
  start = esp_timer_get_time(); checksum = 0;
  for (int i = 0; i < 16000; ++i) checksum += audio.renderSample(ram);
  int64_t idleReference = esp_timer_get_time() - start;
  audio.setFMIdleOptimization(true);
  start = esp_timer_get_time(); checksum = 0;
  for (int i = 0; i < 16000; ++i) checksum += audio.renderSample(ram);
  int64_t idleOptimized = esp_timer_get_time() - start;
  Serial.printf("opl2_idle_16000_samples,reference_us,%lld,us,%lld,ratio,%.3f,fm_running,%u,checksum,%d\n", idleReference, idleOptimized, double(idleReference) / idleOptimized, unsigned(audio.fmRunning()), checksum);
  Serial.println("MICRODOS_QEMU_BENCH_END");
}
void loop() { delay(1000); }
