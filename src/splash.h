// splash.h - loading screen: full-screen pictures (from splash_images.h), a new one every 5 s in a random order
// each boot, with the loading message as small text along the bottom edge.
// Included from ui.h (needs txt(), display_push(), the colours). While the splash runs, drawMessage() only updates
// the small status text, and a background task owns the display. splash::stop() hands the display back.
#pragma once
#include <esp_random.h>
#include "splash_images.h"

namespace splash {
static const uint32_t PHOTO_MS = 5000;
static volatile bool active = false;     // true from start() until stop(): drawMessage() routes to the status line
static volatile bool wantStop = false, running = false;
static char status[96] = "";
static volatile bool statusDirty = false;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

inline void setStatus(const char* a, const char* b = "") {
  char t[96];
  if (b && b[0]) snprintf(t, sizeof t, "%s  %s", a, b); else snprintf(t, sizeof t, "%s", a);
  portENTER_CRITICAL(&mux); memcpy(status, t, sizeof status); statusDirty = true; portEXIT_CRITICAL(&mux);
}

static void drawPhoto(int i) {
  gfx->fillScreen(0);
  if (SPLASH_COUNT > 0) {
    const SplashImg& im = SPLASH_IMGS[i];
    if (gfx->drawJpg(im.data, im.len, 0, 0)) return;
  }
  txt("NOTRE DAME", 240, 140, F24, GOLD, textdatum_t::middle_center, 1.5f, 440);   // fallback: no pictures / decode failed
  txt("FIGHTING IRISH", 240, 205, F12, GRY);
}

// Shows one picture full-screen (no status line) - used by the offseason countdown rotation in main.cpp.
inline void showPhoto(int i) { drawPhoto(i); display_push(); }

static void drawStatus() {
  char t[96];
  portENTER_CRITICAL(&mux); memcpy(t, status, sizeof t); statusDirty = false; portEXIT_CRITICAL(&mux);
  gfx->fillRect(0, 296, 480, 24, 0);                       // black strip so the text is readable on any picture
  if (t[0]) txt(t, 240, 308, F9, GRY, textdatum_t::middle_center, 0.8f, 460);
}

static void task(void*) {
  const int n = SPLASH_COUNT > 0 ? SPLASH_COUNT : 1;
  int order[32]; const int m = n < 32 ? n : 32;
  for (int i = 0; i < m; i++) order[i] = i;
  for (int i = m - 1; i > 0; i--) { int j = esp_random() % (i + 1); int t = order[i]; order[i] = order[j]; order[j] = t; }   // new order each boot
  int idx = 0; uint32_t shownAt = 0, lastPush = 0; bool photo = true, photo_just_drawn = false;
  while (!wantStop) {
    g_splashWorking = true; __sync_synchronize();
    if (g_netBusy > 0) { g_splashWorking = false; vTaskDelay(pdMS_TO_TICKS(50)); continue; }   // a download is running: sit still (see NetBusy)
    bool push = false;
    if (photo) { if (wantStop) break; drawPhoto(order[idx]); idx = (idx + 1) % m; shownAt = millis(); photo = false; statusDirty = true; photo_just_drawn = true; }
    if (statusDirty && (photo_just_drawn || millis() - lastPush > 400)) { drawStatus(); push = true; }   // limit status redraws
    if (wantStop) break;
    if (push) { display_push(); lastPush = millis(); }
    photo_just_drawn = false;
    if (!push && !wantStop && millis() - lastPush > 2000) { display_repush(); lastPush = millis(); }   // heal any dropped band
    display_heal();                                                         // the quick repair copy, 250 ms after a new picture
    if (millis() - shownAt >= PHOTO_MS) photo = true;
    g_splashWorking = false;
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  g_splashWorking = false;
  running = false;
  vTaskDelete(nullptr);
}

inline void start() {
  if (active) return;
  active = true; wantStop = false; running = true;
  xTaskCreatePinnedToCore(task, "splash", 10 * 1024, nullptr, 1, nullptr, 1);   // core 1: Wi-Fi/TLS load on core 0 cannot starve it, and it cannot starve IDLE0
}

// Stops the slideshow and waits until the task is done with the display. Safe to call when it is not running.
inline void stop() {
  if (!active) return;
  wantStop = true;
  for (int i = 0; i < 600 && running; i++) delay(50);   // up to 30 s: never draw while the task is still using the display
  active = false;
}
}  // namespace splash
