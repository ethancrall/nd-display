// audio.cpp - speaker output on the ES3C35P: ES8311 codec (I2C 0x18 on IO38/IO39) fed over I2S, FM8002E/SC8002B amplifier.
// Pins (from the board's documentation): MCLK IO17, BCLK IO18, LRCK/WS IO21, data to the codec IO15, amp enable IO1 (low = on).
// Plays the clip in audio_clip.h, or a built-in test tune (Ode to Joy) when there is no clip.
// This is its own .cpp file on purpose: ESP_I2S.h #defines i2s_port_t, which clashes with LovyanGFX in the same file.
#include <Arduino.h>
#include <Wire.h>
#include <ESP_I2S.h>
#include <math.h>
#include "audio_clip.h"
#include "audio.h"

namespace audio {
static const int PIN_MCLK = 17, PIN_BCLK = 18, PIN_WS = 21, PIN_DOUT = 15, PIN_PA = 1, PIN_SDA = 38, PIN_SCL = 39;
static const uint8_t ES8311_ADDR = 0x18;
static const uint32_t RATE = 16000;
static I2SClass i2s;
static volatile int32_t gain = 256;   // 0..256, set from the volume setting
static char statusBuf[112] = "audio not started";
const char* status() { return statusBuf; }
void setVolume(unsigned pct) { if (pct > 100) pct = 100; gain = (int32_t)(pct * pct * 256UL / 10000UL); }   // squared: feels more even to the ear

static bool es(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(ES8311_ADDR); Wire.write(reg); Wire.write(val);
  return Wire.endTransmission() == 0;
}

// Register sequence for 16 kHz playback with MCLK = 256 x fs (4.096 MHz), I2S 16-bit, codec as slave.
static bool codecInit() {
  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  Wire.beginTransmission(ES8311_ADDR);
  if (Wire.endTransmission() != 0) { snprintf(statusBuf, sizeof statusBuf, "ES8311 did not answer on I2C 0x18"); return false; }
  bool ok = true;
  ok &= es(0x00, 0x1F); delay(20);            // reset
  ok &= es(0x00, 0x00);
  ok &= es(0x00, 0x80);                       // power on, slave mode
  ok &= es(0x01, 0x3F);                       // clocks on, MCLK from the MCLK pin
  ok &= es(0x02, 0x00); ok &= es(0x03, 0x10); ok &= es(0x04, 0x10); ok &= es(0x05, 0x00);   // dividers / OSR
  ok &= es(0x06, 0x03);                       // BCLK divider
  ok &= es(0x07, 0x00); ok &= es(0x08, 0xFF); // LRCK divider
  ok &= es(0x09, 0x0C); ok &= es(0x0A, 0x0C); // I2S, 16-bit
  ok &= es(0x0D, 0x01);                       // analog power up
  ok &= es(0x0E, 0x02);
  ok &= es(0x12, 0x00);                       // DAC power up
  ok &= es(0x13, 0x10);                       // output drive on
  ok &= es(0x1C, 0x6A);
  ok &= es(0x37, 0x08);                       // DAC equalizer bypass
  ok &= es(0x32, 0xC5);                       // DAC volume: 0xBF = 0 dB, 0.5 dB per step -> 0xC5 = +3 dB (clips are normalised to leave room, see make_audio.py)
  return ok;
}

// ---- built-in test tune: Ode to Joy (public domain), sine + a little 2nd harmonic, quarter note = 0.5 s
struct Note { uint16_t hz; uint8_t beats4; };   // length in quarter-beats
static const Note TUNE[] = {
  {330,4},{330,4},{349,4},{392,4},{392,4},{349,4},{330,4},{294,4},{262,4},{262,4},{294,4},{330,4},{330,6},{294,2},{294,8},
  {330,4},{330,4},{349,4},{392,4},{392,4},{349,4},{330,4},{294,4},{262,4},{262,4},{294,4},{330,4},{294,6},{262,2},{262,8},
};
static const int TUNE_N = sizeof(TUNE) / sizeof(TUNE[0]);
static uint32_t tuneSamples = 0;
static void tuneInit() { tuneSamples = 0; for (int i = 0; i < TUNE_N; i++) tuneSamples += (uint32_t)TUNE[i].beats4 * RATE / 8; }

static int16_t tuneAt(uint32_t pos) {
  pos %= tuneSamples;
  uint32_t t = 0; int i = 0;
  for (; i < TUNE_N; i++) { uint32_t len = (uint32_t)TUNE[i].beats4 * RATE / 8; if (pos < t + len) break; t += len; }
  if (i >= TUNE_N) return 0;
  const uint32_t len = (uint32_t)TUNE[i].beats4 * RATE / 8, n = pos - t;
  float env = 1.0f; const uint32_t a = RATE / 100, r = RATE / 12;   // 10 ms attack, 80 ms release
  if (n < a) env = (float)n / a; else if (len - n < r) env = (float)(len - n) / r;
  const float ph = 2.0f * (float)M_PI * TUNE[i].hz * (float)n / RATE;
  return (int16_t)(9000.0f * env * (sinf(ph) + 0.25f * sinf(2 * ph)));
}

static volatile bool want = false, playing = false, ready = false, stopReq = false;

// Waits for play(), then streams the clip once (or the test tune when there is no clip), with the amplifier on only meanwhile.
static void task(void*) {
  static int16_t buf[256 * 2];
  for (;;) {
    if (!want) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }
    want = false; playing = true; stopReq = false;
    digitalWrite(PIN_PA, LOW);                          // amplifier on (active low)
    const uint32_t total = CLIP_LEN ? CLIP_LEN : tuneSamples;
    for (uint32_t pos = 0; pos < total && !stopReq;) {
      for (int i = 0; i < 256; i++, pos++) {
        int16_t s = pos >= total ? 0 : CLIP_LEN ? CLIP[pos] : tuneAt(pos);
        s = (int16_t)(((int32_t)s * gain) >> 8);         // volume
        buf[2 * i] = buf[2 * i + 1] = s;                 // mono -> both channels
      }
      i2s.write((uint8_t*)buf, sizeof buf);              // blocks until the I2S buffer has room: this paces the playback
    }
    memset(buf, 0, sizeof buf);                          // a little silence so the amplifier does not cut the tail off
    for (int i = 0; i < 6; i++) i2s.write((uint8_t*)buf, sizeof buf);
    digitalWrite(PIN_PA, HIGH);                          // amplifier off again (no idle hiss)
    playing = false;
  }
}

void begin() {
  pinMode(PIN_PA, OUTPUT); digitalWrite(PIN_PA, HIGH);   // amplifier off until something plays
  const bool codec = codecInit();
  i2s.setPins(PIN_BCLK, PIN_WS, PIN_DOUT, -1, PIN_MCLK);
  if (!i2s.begin(I2S_MODE_STD, RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) { snprintf(statusBuf, sizeof statusBuf, "I2S start failed"); return; }
  tuneInit();
  snprintf(statusBuf, sizeof statusBuf, "ready: %s (%.1f s), codec %s", CLIP_LEN ? "your clip" : "built-in test tune",
           (double)(CLIP_LEN ? CLIP_LEN : tuneSamples) / RATE, codec ? "configured" : "NOT configured");
  ready = true;
  xTaskCreatePinnedToCore(task, "audio", 4096, nullptr, 2, nullptr, 0);
}

// Starts the sound once. Ignored (returns false) while it is already playing, so a touchdown and the extra point
// a few seconds later play it once, not twice.
bool play() {
  if (!ready || playing || want) return false;
  want = true;
  return true;
}
bool isPlaying() { return playing || want; }

// Stops the sound early (the amplifier switches off after a moment of silence).
void stop() { want = false; if (playing) stopReq = true; }
}  // namespace audio
