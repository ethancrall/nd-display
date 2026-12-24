// updater.h - self-updates from GitHub Releases, remote alerts via ntfy.sh, and automatic rollback.
//
// (Repo and topic are saved settings: they come from secrets.h on a USB flash and are kept by release builds.)
// Update: every 6 h (first check ~3 min after boot) the display downloads
//   https://github.com/<UPDATE_REPO>/releases/latest/download/version.txt     ("<version> <sha256 of firmware.bin>")
// and, if that version ("1.2.3") is higher than FW_VERSION, downloads firmware.bin from the same place, checks the SHA-256 BEFORE it
// activates the new image, then restarts. Never installs while ND is playing or while the speaker is on.
// Rollback: after an install the new firmware must stay up 3 minutes. If it restarts 5 times before that, the
// previous firmware is booted again and that build number is skipped from then on.
// Alerts: if NTFY_TOPIC is set, a short message goes to ntfy.sh (the ntfy phone app) on every boot (with the reset
// reason: power on / crash / watchdog / brownout), after an update, and after a rollback.
#pragma once
#include <Arduino.h>
#include <algorithm>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include "version.h"
#include "config.h"
#include "logbuf.h"
#include "netfix.h"

namespace updater {

// Small self-contained SHA-256 (FIPS 180-4), so the build does not depend on the mbedtls headers being on the include path.
struct Sha256 {
  uint32_t h[8]; uint8_t buf[64]; uint64_t total; size_t fill;
  static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
  void init() {
    static const uint32_t iv[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    for (int i = 0; i < 8; i++) h[i] = iv[i];
    total = 0; fill = 0;
  }
  void block(const uint8_t* p) {
    static const uint32_t K[64] = {
      0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
      0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
      0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
      0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 | (uint32_t)p[4*i+2] << 8 | p[4*i+3];
    for (int i = 16; i < 64; i++) {
      const uint32_t s0 = rotr(w[i-15], 7) ^ rotr(w[i-15], 18) ^ (w[i-15] >> 3);
      const uint32_t s1 = rotr(w[i-2], 17) ^ rotr(w[i-2], 19) ^ (w[i-2] >> 10);
      w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  void update(const uint8_t* p, size_t n) {
    total += n;
    while (n) {
      const size_t k = n < 64 - fill ? n : 64 - fill;
      memcpy(buf + fill, p, k); fill += k; p += k; n -= k;
      if (fill == 64) { block(buf); fill = 0; }
    }
  }
  void finish(uint8_t out[32]) {
    const uint64_t bits = total * 8;
    const uint8_t one = 0x80, zero = 0;
    update(&one, 1);
    while (fill != 56) update(&zero, 1);
    uint8_t len[8]; for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    update(len, 8);
    for (int i = 0; i < 8; i++) { out[4*i] = h[i] >> 24; out[4*i+1] = h[i] >> 16; out[4*i+2] = h[i] >> 8; out[4*i+3] = h[i]; }
  }
};

static void (*ui)(const char*, const char*) = nullptr;   // show a full-screen message (set by main)
static void (*beat)() = nullptr;                          // called while a long download makes progress (main.cpp's hang guard)
static void (*onFail)() = nullptr;                        // put the normal screen back after a failed install
static volatile bool wantCheck = false;                   // "Check now" button
static char status[96] = "not checked yet";
static const char* bootReason = "?";
static bool noteUpdated = false, noteRolledBack = false;
static char hangStage[80] = "";                           // where the previous run was stuck (set by the hang guard in main.cpp)

static const char* resetName() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "power on";
    case ESP_RST_SW:        return "software restart";
    case ESP_RST_PANIC:     return "CRASH (panic)";
    case ESP_RST_INT_WDT:   return "CRASH (interrupt watchdog)";
    case ESP_RST_TASK_WDT:  return "CRASH (task watchdog)";
    case ESP_RST_WDT:       return "CRASH (watchdog)";
    case ESP_RST_BROWNOUT:  return "BROWNOUT (power dip)";
    case ESP_RST_EXT:       return "reset button";
    default:                return "other";
  }
}

static bool notify(const char* title, const String& msg) {
  if (!cfg.ntfy[0] || WiFi.status() != WL_CONNECTED) return false;
  NetBusy netBusy;
  WiFiClientSecure c; c.setInsecure();
  HTTPClient h;
  if (!h.begin(c, String("https://ntfy.sh/") + cfg.ntfy)) return false;
  h.setTimeout(8000); h.addHeader("Title", title); h.addHeader("Content-Type", "text/plain");
  const int code = h.POST(msg); h.end();
  nlogf("[ntfy] %s -> %d\n", title, code);
  return code >= 200 && code < 300;
}

// Call once at the very start of setup() (after cfg.load()). May restart into the previous firmware.
static void begin() {
  bootReason = resetName();
  Preferences p;
  if (!p.begin("nd", false)) return;
  if (p.getUChar("updpend", 0)) {                          // a freshly installed build that has not proven itself yet
    const uint8_t tries = p.getUChar("updtry", 0) + 1;
    p.putUChar("updtry", tries);
    if (tries > 4) {                                       // it keeps restarting: go back
      p.putString("updskip", FW_VERSION); p.putUChar("updpend", 0); p.putUChar("updtry", 0); p.putUChar("updrb", 1);
      const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
      p.end();
      if (other && esp_ota_set_boot_partition(other) == ESP_OK) { delay(100); ESP.restart(); }
      return;
    }
  }
  if (p.isKey("hang")) { p.getString("hang", hangStage, sizeof hangStage); p.remove("hang"); }
  if (p.getUChar("updnote", 0)) { noteUpdated = true; p.putUChar("updnote", 0); }
  if (p.getUChar("updrb", 0))   { noteRolledBack = true; p.putUChar("updrb", 0); }
  p.end();
}

// "1.2.3" (optionally with a leading v) -> 1,2,3. Returns false if it is not three numbers.
static bool parseVer(const char* s, int v[3]) {
  if (*s == 'v' || *s == 'V') s++;
  return sscanf(s, "%d.%d.%d", &v[0], &v[1], &v[2]) == 3 && v[0] >= 0 && v[1] >= 0 && v[2] >= 0;
}
static int cmpVer(const int a[3], const int b[3]) {
  for (int i = 0; i < 3; i++) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
  return 0;
}

static void fail(const char* why) {
  snprintf(status, sizeof status, "update failed: %s", why);
  nlogf("[update] %s\n", status);
  if (onFail) onFail();
}

static void checkAndInstall() {
  NetBusy netBusy;                                          // the slideshow pauses while we download
  if (!cfg.updateRepo[0]) { snprintf(status, sizeof status, "updates not configured"); return; }
  const String base = String("https://github.com/") + cfg.updateRepo + "/releases/latest/download/";
  char sha[65] = "", verTxt[24] = "";
  bool gotVer = false;
  for (int attempt = 1; attempt <= 3 && !gotVer; attempt++) {
    // Look the name up first. A failed lookup, or an answer of 0.0.0.0 (seen on the Xfinity XB8 router), can never connect:
    // switch to public DNS and try again, like the clock does.
    IPAddress ip; bool dnsOk = WiFi.hostByName("github.com", ip) == 1 && ip.toString() != "0.0.0.0";
    if (!dnsOk) {
      nlogf("[update] github.com lookup bad (%s), using public DNS (try %d)\n", ip.toString().c_str(), attempt);
      applyPublicDns(); delay(500);
      dnsOk = WiFi.hostByName("github.com", ip) == 1 && ip.toString() != "0.0.0.0";
    }
    WiFiClientSecure c; c.setInsecure();
    HTTPClient h; h.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS); h.setTimeout(15000);
    if (!h.begin(c, base + "version.txt")) { snprintf(status, sizeof status, "check failed (begin)"); return; }
    const int code = h.GET();
    if (code != 200) {
      snprintf(status, sizeof status, "check failed: HTTP %d", code); nlogf("[update] %s\n", status);
      char le[96] = ""; const int lerr = c.lastError(le, sizeof le);       // -1 means "could not connect": say why
      nlogf("[update] dns github.com: %s %s | tls error %d %s | free heap %u, largest block %u\n", dnsOk ? "ok" : "FAILED",
            ip.toString().c_str(), lerr, le, (unsigned)ESP.getFreeHeap(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
      h.end();
      if (code > 0 && code != 429 && code < 500) return;                  // a real HTTP answer (404...) will not change on retry
      applyPublicDns(); delay(1500); continue;
    }
    const String body = h.getString(); h.end();
    if (sscanf(body.c_str(), "%23s %64s", verTxt, sha) != 2 || strlen(sha) != 64) { snprintf(status, sizeof status, "check failed: bad version.txt"); return; }
    gotVer = true;
  }
  if (!gotVer) return;
  int remote[3], mine[3];
  if (!parseVer(verTxt, remote) || !parseVer(FW_VERSION, mine)) { snprintf(status, sizeof status, "check failed: bad version \"%.16s\"", verTxt); nlogf("[update] %s\n", status); return; }
  if (cmpVer(remote, mine) <= 0) { snprintf(status, sizeof status, "up to date (%s)", FW_VERSION); nlogf("[update] %s\n", status); return; }
  char skip[24] = "";
  { Preferences p; if (p.begin("nd", true)) { p.getString("updskip", skip, sizeof skip); p.end(); } }
  if (strcmp(skip, verTxt) == 0) { snprintf(status, sizeof status, "%s skipped (it failed here before)", verTxt); return; }

  nlogf("[update] %s available (running %s): installing\n", verTxt, FW_VERSION);
  if (ui) ui("Updating firmware...", "Do not unplug");
  WiFiClientSecure c; c.setInsecure();
  HTTPClient h; h.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS); h.setTimeout(20000);
  if (!h.begin(c, base + "firmware.bin")) { fail("begin"); return; }
  const int code = h.GET();
  if (code != 200) { char b[24]; snprintf(b, sizeof b, "HTTP %d", code); h.end(); fail(b); return; }
  const int len = h.getSize();
  if (len < 500000) { h.end(); fail("bad size"); return; }
  if (!Update.begin(len)) { h.end(); fail(Update.errorString()); return; }
  WiFiClient* s = h.getStreamPtr();
  Sha256 ctx; ctx.init();
  uint8_t* buf = (uint8_t*)malloc(4096);
  if (!buf) { Update.abort(); h.end(); fail("memory"); return; }
  int got = 0, lastPct = -10; uint32_t lastData = millis();
  while (got < len) {
    const int av = s->available();
    if (av > 0) {
      int n = s->readBytes(buf, (size_t)std::min<int>(std::min<int>(av, 4096), len - got));
      if (n <= 0) continue;
      if (Update.write(buf, n) != (size_t)n) { free(buf); Update.abort(); h.end(); fail("flash write"); return; }
      ctx.update(buf, (size_t)n);
      got += n; lastData = millis(); if (beat) beat();
      const int pct = (int)((int64_t)got * 100 / len);
      if (ui && pct >= lastPct + 10) { lastPct = pct; char b[40]; snprintf(b, sizeof b, "%d%%  Do not unplug", pct); ui("Updating firmware...", b); }
    } else {
      if ((!h.connected() && !s->available()) || millis() - lastData > 20000UL) break;
      delay(5); if (beat) beat();
    }
  }
  free(buf); h.end();
  uint8_t dg[32]; ctx.finish(dg);
  if (got != len) { Update.abort(); fail("download interrupted"); return; }
  char hex[65]; for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", dg[i]);
  if (strcasecmp(hex, sha) != 0) { Update.abort(); fail("checksum mismatch"); return; }   // nothing is activated before this passes
  if (!Update.end(true)) { fail(Update.errorString()); return; }
  { Preferences p; if (p.begin("nd", false)) { p.putUChar("updpend", 1); p.putUChar("updtry", 0); p.putUChar("updnote", 1); p.end(); } }
  nlogf("[update] %s installed, restarting\n", verTxt);
  if (ui) ui("Update installed", "Restarting...");
  delay(800);
  ESP.restart();
}

// Call every loop(). busy = a live game or the speaker is active (do not start an automatic install then).
static void tick(bool busy, bool clockIsSet) {
  static uint32_t nextCheck = 0; static bool booted = false, proven = false;
  if (!clockIsSet || WiFi.status() != WL_CONNECTED) return;
  if (!booted) {
    booted = true; nextCheck = millis() + 180000UL;
    String m = String("Reason: ") + bootReason + "\nFirmware " + FW_VERSION + "\n" + WiFi.SSID() + "  " + WiFi.localIP().toString();
    if (hangStage[0]) m += String("\nPrevious run hung at: ") + hangStage;
    notify("ND display started", m);
    if (noteUpdated)    notify("ND display updated", String("Now running ") + FW_VERSION);
    if (noteRolledBack) notify("ND display ROLLED BACK", String("A new version kept crashing; back on ") + FW_VERSION);
  }
  if (!proven && millis() > 180000UL) {                    // survived 3 minutes: the new build is good
    proven = true;
    Preferences p; if (p.begin("nd", false)) { p.putUChar("updpend", 0); p.putUChar("updtry", 0); p.end(); }
  }
  const bool manual = wantCheck;
  if (!manual && (!cfg.autoUpdate || !cfg.updateRepo[0] || busy || (int32_t)(millis() - nextCheck) < 0)) return;
  wantCheck = false; nextCheck = millis() + 6UL * 3600UL * 1000UL;
  checkAndInstall();
}

}  // namespace updater
