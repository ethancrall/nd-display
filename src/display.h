// display.h - the only hardware-specific file. Uses JasonBolbach/ES3C35P (LovyanGFX driver for
// the ST77922 QSPI panel; pins: CS10 SCK12 D0 11 D1 13 D2 14 D3 9, backlight 41, no reset pin).
//
// The panel is natively 320x480 portrait and (verified on hardware) hardware rotation does not
// work: the UI is drawn into a 480x320 landscape sprite, then transposed in software into a
// 320x480 native sprite which is pushed full-screen at (0,0) (the library's column-pair rule
// requires even x / even width, which a full-screen push satisfies).
//   native(px = cy, py = cx) = logical(cx, cy)
// If the image is mirrored/upside-down for how you mount the board, change DISPLAY_MODE.
#pragma once
#include <Arduino.h>
#include <LGFX_ES3C35P.hpp>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

static LGFX lcd;
static LGFX_Sprite canvas(&lcd);    // logical 480x320 landscape, UI draws here
static LGFX_Sprite native(&lcd);    // physical 320x480 portrait, pushed to the panel
static LGFX_Sprite* gfx = &canvas;
static SemaphoreHandle_t g_dispMu = nullptr;   // serialises display_push/repush between tasks

// Waits for the panel DMA to finish but never longer than ms, and yields while waiting so the watchdog idle task still runs.
static inline void dma_wait(uint32_t ms = 250) {
  uint32_t t = millis();
  while (lcd.dmaBusy() && millis() - t < ms) vTaskDelay(1);
}
struct DispLock {
  DispLock()  { if (g_dispMu) xSemaphoreTakeRecursive(g_dispMu, portMAX_DELAY); }
  ~DispLock() { if (g_dispMu) xSemaphoreGiveRecursive(g_dispMu); }
};

#define SCREEN_W 480
#define SCREEN_H 320
// Orientation of the landscape image on the panel (verified on hardware: 0 was upright but mirrored):
//   0 = plain transpose, 1 = rotated 180, 2 = mirrored left-right (current default), 3 = mirrored top-bottom
#define DISPLAY_MODE 2

inline void display_begin() {
  if (!g_dispMu) g_dispMu = xSemaphoreCreateRecursiveMutex();
  lcd.init();
  lcd.setBrightness(200);
  canvas.setPsram(true); canvas.setColorDepth(16); canvas.createSprite(SCREEN_W, SCREEN_H);
  native.setPsram(true); native.setColorDepth(16); native.createSprite(SCREEN_H, SCREEN_W);
  canvas.fillScreen(0);
  native.fillScreen(0); native.pushSprite(0, 0);
  Serial.printf("lcd %dx%d canvas %p native %p\n", lcd.width(), lcd.height(), canvas.getBuffer(), native.getBuffer());
}

inline void display_push() {
  DispLock lock;
  dma_wait();                      // the previous push may still be streaming out of `native`: do not overwrite it yet
  const uint16_t* src = (const uint16_t*)canvas.getBuffer();
  uint16_t* dst = (uint16_t*)native.getBuffer();
  const int W = SCREEN_W, H = SCREEN_H, T = 16;   // 16x16 tiles keep PSRAM accesses cache-friendly
  for (int ty = 0; ty < H; ty += T)
    for (int tx = 0; tx < W; tx += T)
      for (int cy = ty; cy < ty + T; cy++)
        for (int cx = tx; cx < tx + T; cx++) {
          int px = cy, py = cx;
#if DISPLAY_MODE == 1
          px = H - 1 - cy; py = W - 1 - cx;
#elif DISPLAY_MODE == 2
          py = W - 1 - cx;
#elif DISPLAY_MODE == 3
          px = H - 1 - cy;
#endif
          dst[py * H + px] = src[cy * W + cx];
        }
  native.pushSprite(0, 0);
  dma_wait();                      // finished sending before anyone touches the buffer again
  vTaskDelay(pdMS_TO_TICKS(15));
  native.pushSprite(0, 0);            // sent twice: if a band of the first transfer was dropped, the second one repairs it
  dma_wait();
}

// Re-sends the frame already in `native` (no redraw). Called now and then so a dropped band cannot stay on screen.
inline void display_repush() {
  DispLock lock;
  dma_wait();
  native.pushSprite(0, 0);
  dma_wait();
}
