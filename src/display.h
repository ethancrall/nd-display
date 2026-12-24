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
// Returns false if the panel was still busy after ms. The caller must then NOT start another transfer: starting one on top of a
// busy DMA channel can block inside the graphics library for good (seen as a frozen, single-colour screen).
static inline bool dma_wait(uint32_t ms = 250) {
  uint32_t t = millis();
  while (lcd.dmaBusy() && millis() - t < ms) vTaskDelay(1);
  return !lcd.dmaBusy();
}
// Where the task that holds the display lock currently is (for the hang report), and a flag raised when somebody has
// waited for the lock for 15 s: the board is then restarted by the hang guard in main.cpp instead of sitting on a frozen screen.
static const char* volatile g_dispStage = "idle";
static volatile bool g_dispWedged = false;
struct DispLock {
  bool ok = true;
  DispLock() {
    if (!g_dispMu) return;
    ok = xSemaphoreTakeRecursive(g_dispMu, pdMS_TO_TICKS(15000)) == pdTRUE;
    if (!ok) g_dispWedged = true;
  }
  ~DispLock() { if (ok && g_dispMu) xSemaphoreGiveRecursive(g_dispMu); }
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

// A quarter of a second after every new picture the same frame is sent once more, which repairs a band the first transfer dropped
// (the 2 s repush in loop() and the slideshow would only do it much later). Call display_heal() often from the tasks that draw.
static volatile uint32_t g_repairAt = 0;

inline void display_push() {
  DispLock lock;
  if (!lock.ok) return;
  g_dispStage = "push: wait for previous frame";
  if (!dma_wait()) { g_dispStage = "idle"; return; }     // still sending the last frame: skip this one, the next repush heals it                      // the previous push may still be streaming out of `native`: do not overwrite it yet
  g_dispStage = "push: copy to native buffer";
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
  g_dispStage = "push: send";
  native.pushSprite(0, 0);
  g_dispStage = "push: wait";
  dma_wait();                      // finished sending before anyone touches the buffer again
  vTaskDelay(pdMS_TO_TICKS(25));   // let the panel's bus settle before anybody starts the next transfer
  g_repairAt = (millis() + 250) | 1;
  g_dispStage = "idle";
}
// (There used to be a second, immediate send here to repair a dropped band. Hang reports showed the board freezing inside that
// second send, so it is gone: the main loop re-sends the frame every 2 s, which repairs any band that was dropped.)

// Re-sends the frame already in `native` (no redraw). Called now and then so a dropped band cannot stay on screen.
inline void display_repush() {
  DispLock lock;
  if (!lock.ok) return;
  g_dispStage = "repush: wait";
  if (!dma_wait()) { g_dispStage = "idle"; return; }
  g_dispStage = "repush: send";
  native.pushSprite(0, 0);
  g_dispStage = "repush: wait";
  dma_wait();
  vTaskDelay(pdMS_TO_TICKS(25));
  g_dispStage = "idle";
}

// Sends the repair copy once it is due (see g_repairAt). Cheap when nothing is pending.
inline void display_heal() {
  const uint32_t at = g_repairAt;
  if (at && (int32_t)(millis() - at) >= 0) { g_repairAt = 0; display_repush(); }
}
