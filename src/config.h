// config.h - settings stored on the board (NVS flash), editable from the web UI without reflashing.
// NOTE: the NVS namespace is "nd" (from the first, Notre Dame only version). Do not rename it: that would make every
// board forget its saved settings on the next update.
// Defaults come from secrets.h, so a fresh board behaves like before until something is saved.
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <initializer_list>
#ifndef RELEASE_BUILD            // release builds (tools/release.sh, `pio run -e release`) carry NO secrets: the board keeps its saved settings
#include "secrets.h"
#endif

#ifndef ADMIN_PASS
#define ADMIN_PASS "notredame"   // web UI / OTA password until you change it (add ADMIN_PASS to secrets.h to override)
#endif
#ifndef TEAM_ID
#define TEAM_ID "87"
#endif
#ifndef TZ_POSIX
#define TZ_POSIX "EST5EDT,M3.2.0,M11.1.0"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef UPDATE_REPO
#define UPDATE_REPO ""      // "github-user/repo" - empty turns self-update off
#endif
#ifndef NTFY_TOPIC
#define NTFY_TOPIC ""       // hard-to-guess topic name - empty turns phone alerts off
#endif
#ifndef WIFI_PASS
#define WIFI_PASS ""
#endif

#define LED_MAX 300   // size of the LED buffer; the strip length actually driven is Config::ledCount

struct TzOption { const char* label; const char* posix; };
static const TzOption TZ_OPTIONS[] = {
  {"US Eastern (New York)",  "EST5EDT,M3.2.0,M11.1.0"},
  {"US Central (Chicago)",   "CST6CDT,M3.2.0,M11.1.0"},
  {"US Mountain (Denver)",   "MST7MDT,M3.2.0,M11.1.0"},
  {"US Mountain, no DST (Phoenix)", "MST7"},
  {"US Pacific (Los Angeles)", "PST8PDT,M3.2.0,M11.1.0"},
  {"US Alaska",              "AKST9AKDT,M3.2.0,M11.1.0"},
  {"US Hawaii",              "HST10"},
};
static const int TZ_COUNT = sizeof(TZ_OPTIONS) / sizeof(TZ_OPTIONS[0]);

inline void cfgCopy(char* dst, size_t n, const char* src) {
  if (!src) { dst[0] = 0; return; }
  strncpy(dst, src, n - 1); dst[n - 1] = 0;
}

struct Config {
  char ssid[33];       // Wi-Fi network
  char wifiPass[65];
  char teamId[12];     // ESPN team id (87 = Notre Dame, the default; change it on the web page)
  char tz[64];         // POSIX time-zone string
  char adminPass[33];  // web UI + OTA password (user name is "admin")
  char updateRepo[64]; // GitHub "user/repo" that publishes firmware releases
  char ntfy[48];       // ntfy.sh topic for phone alerts
  uint16_t nextSecs, rankSecs, newsSecs;   // seconds on NEXT GAME / on the rankings / on the news in the rotation
  uint8_t  screenBright;               // 0-255 backlight
  uint8_t  volume;                     // 0-100 speaker volume
  bool     ledOn;
  bool     autoUpdate;                 // install new firmware from GitHub automatically
  uint8_t  ledBright, ledR, ledG, ledB;      // primary colour
  uint8_t  ledR2, ledG2, ledB2;               // secondary colour
  uint16_t ledCount;
  uint8_t  ledGroup;                         // how many LEDs in a row share one colour in the alternating pattern
  uint8_t  delaySecs;                        // 0-60: hold live updates (score, lights, sound) back to match a delayed TV broadcast

  Config() { defaults(); }

  void defaults() {
    cfgCopy(ssid, sizeof ssid, WIFI_SSID); cfgCopy(wifiPass, sizeof wifiPass, WIFI_PASS);
    cfgCopy(teamId, sizeof teamId, TEAM_ID); cfgCopy(tz, sizeof tz, TZ_POSIX);
    cfgCopy(adminPass, sizeof adminPass, ADMIN_PASS);
    cfgCopy(updateRepo, sizeof updateRepo, UPDATE_REPO); cfgCopy(ntfy, sizeof ntfy, NTFY_TOPIC);
    nextSecs = 12; rankSecs = 15; newsSecs = 15;
    screenBright = 200;
    volume = 100;
    autoUpdate = true;
    ledOn = true; ledBright = 80;
    ledR = 0x0C; ledG = 0x23; ledB = 0x40;      // primary: Notre Dame navy  #0C2340 (default - pick your team's colors on the web page)
    ledR2 = 0xC9; ledG2 = 0x97; ledB2 = 0x00;   // secondary: Notre Dame gold #C99700 (default)
    ledCount = 33;
    ledGroup = 3;
    delaySecs = 10;
  }

  static uint16_t clampU(uint16_t v, uint16_t lo, uint16_t hi) { return v < lo ? lo : v > hi ? hi : v; }

  // Clamp everything to safe values (also used on anything arriving from the web form).
  void sanitize() {
    // team id: digits only, 1-10 of them
    char t[12]; int n = 0;
    for (const char* p = teamId; *p && n < 10; p++) if (*p >= '0' && *p <= '9') t[n++] = *p;
    t[n] = 0;
    if (n == 0) cfgCopy(t, sizeof t, TEAM_ID);
    cfgCopy(teamId, sizeof teamId, t);
    if (strlen(tz) < 3) cfgCopy(tz, sizeof tz, TZ_POSIX);
    nextSecs = clampU(nextSecs, 3, 300);
    rankSecs = clampU(rankSecs, 3, 300);
    newsSecs = clampU(newsSecs, 3, 300);
    if (delaySecs > 60) delaySecs = 60;
    ledCount = clampU(ledCount, 1, LED_MAX);
    ledGroup = (uint8_t)clampU(ledGroup, 1, 50);
    if (volume > 100) volume = 100;
    if (screenBright < 10) screenBright = 10;   // never let the screen go fully dark by accident
  }

  void load() {
    defaults();
    Preferences p;
    if (!p.begin("nd", false)) return;
    // secrets.h wins whenever it has changed since the last time it was applied (a fresh board counts as changed);
    // after that, whatever is saved from the web UI wins. Wi-Fi, team, timezone, admin password, update repo and ntfy
    // topic follow secrets.h. Release builds have no secrets compiled in, so they never touch the saved values.
#ifdef RELEASE_BUILD
    const bool secretsChanged = false;
#else
    uint32_t h = 2166136261u;
    for (const char* s : { ssid, wifiPass, teamId, tz, adminPass, updateRepo, ntfy }) { for (const char* c = s; *c; c++) { h ^= (uint8_t)*c; h *= 16777619u; } h ^= 0xFF; h *= 16777619u; }
    const bool secretsChanged = p.getUInt("sechash", 0) != h;
    if (secretsChanged) {
      p.putString("ssid", ssid);   p.putString("wpass", wifiPass);
      p.putString("team", teamId); p.putString("tz", tz);
      p.putString("apass", adminPass);
      p.putString("repo", updateRepo); p.putString("ntfy", ntfy);
      p.putUInt("sechash", h);
    }
#endif
    auto str = [&](const char* k, char* d, size_t n) { if (!secretsChanged && p.isKey(k)) { p.getString(k, d, n); d[n - 1] = 0; } };
    str("ssid", ssid, sizeof ssid);       str("wpass", wifiPass, sizeof wifiPass);
    str("team", teamId, sizeof teamId);   str("tz", tz, sizeof tz);
    str("apass", adminPass, sizeof adminPass);
    str("repo", updateRepo, sizeof updateRepo); str("ntfy", ntfy, sizeof ntfy);
    nextSecs = p.getUShort("nexts", nextSecs);   rankSecs = p.getUShort("ranks", rankSecs);
    newsSecs = p.getUShort("newss", newsSecs);
    screenBright = p.getUChar("screen", screenBright);
    volume = p.getUChar("vol", volume);
    autoUpdate = p.getBool("autoupd", autoUpdate);
    ledOn = p.getBool("ledon", ledOn);   ledBright = p.getUChar("led", ledBright);
    ledR = p.getUChar("ledr", ledR); ledG = p.getUChar("ledg", ledG); ledB = p.getUChar("ledb", ledB);
    ledR2 = p.getUChar("ledr2", ledR2); ledG2 = p.getUChar("ledg2", ledG2); ledB2 = p.getUChar("ledb2", ledB2);
    ledCount = p.getUShort("lcount", ledCount);
    ledGroup = p.getUChar("lgroup", ledGroup);
    delaySecs = p.getUChar("delay", delaySecs);
    p.end();
    sanitize();
  }

  void save() const {
    Preferences p;
    if (!p.begin("nd", false)) return;
    p.putString("ssid", ssid);   p.putString("wpass", wifiPass);
    p.putString("team", teamId); p.putString("tz", tz);
    p.putString("apass", adminPass);
    p.putString("repo", updateRepo); p.putString("ntfy", ntfy);
    p.putUShort("nexts", nextSecs); p.putUShort("ranks", rankSecs); p.putUShort("newss", newsSecs);
    p.putUChar("screen", screenBright);
    p.putUChar("vol", volume);
    p.putBool("autoupd", autoUpdate);
    p.putBool("ledon", ledOn); p.putUChar("led", ledBright);
    p.putUChar("ledr", ledR); p.putUChar("ledg", ledG); p.putUChar("ledb", ledB);
    p.putUChar("ledr2", ledR2); p.putUChar("ledg2", ledG2); p.putUChar("ledb2", ledB2);
    p.putUShort("lcount", ledCount);
    p.putUChar("lgroup", ledGroup); p.putUChar("delay", delaySecs);
    p.end();
  }

  static void wipe() { Preferences p; if (p.begin("nd", false)) { p.clear(); p.end(); } }
};

static Config cfg;   // the live settings (loaded in setup())
