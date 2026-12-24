// logos.h - fetch a team logo PNG at a given size via ESPN's image combiner (server-side resize),
// decode with PNGdec, cache the RGB565 pixels in PSRAM keyed by (team id, size).
// Transparent pixels decode as black, which is why the UI background is pure black.
#pragma once
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <PNGdec.h>
#include "espn.h"
#include "display.h"
#include "netfix.h"

struct LogoEntry { char id[12]; int px; uint16_t* pix; };
static LogoEntry logoCache[24];
static PNG png;
static uint16_t* decodeDst; static int decodePx;

static int pngLine(PNGDRAW* d) {
  uint16_t line[128];
  if (d->iWidth > 128 || d->y >= decodePx) return 1;
  png.getLineAsRGB565(d, line, PNG_RGB565_LITTLE_ENDIAN, 0x00000000);
  int w = d->iWidth < decodePx ? d->iWidth : decodePx;
  memcpy(decodeDst + d->y * decodePx, line, w * 2);
  return 1;
}

static uint16_t* logos_get(const char* teamId, int px) {
  for (auto& e : logoCache) if (e.pix && e.px == px && !strcmp(e.id, teamId)) return e.pix;
  NetBusy netBusy;
  char url[160]; espn::logoUrl(teamId, px, url, sizeof url);
  dnsWarm(url);
  WiFiClientSecure c; c.setInsecure();  // TODO: pin CA bundle for production
  HTTPClient http; http.begin(c, url);
  if (http.GET() != 200) { http.end(); return nullptr; }
  int len = http.getSize();
  if (len <= 0 || len > 60000) { http.end(); return nullptr; }
  uint8_t* buf = (uint8_t*)ps_malloc(len);
  if (!buf) { http.end(); return nullptr; }
  WiFiClient* s = http.getStreamPtr();
  int got = 0; uint32_t t0 = millis();
  while (got < len && millis() - t0 < 8000) got += s->readBytes(buf + got, len - got);
  http.end();
  uint16_t* pix = got == len ? (uint16_t*)ps_calloc(px * px, 2) : nullptr;
  if (pix && png.openRAM(buf, len, pngLine) == PNG_SUCCESS) {
    decodeDst = pix; decodePx = px; png.decode(nullptr, 0); png.close();
    LogoEntry* slot = nullptr;
    for (auto& e : logoCache) if (!e.pix) { slot = &e; break; }
    if (!slot) { static int victim = 0; slot = &logoCache[victim++ % 24]; free(slot->pix); }  // cache full: replace round-robin
    strncpy(slot->id, teamId, 11); slot->id[11] = 0; slot->px = px; slot->pix = pix;
  } else { free(pix); pix = nullptr; }
  free(buf);
  return pix;
}

// Draws the logo with its top-left at (x,y); falls back to a plain ring if it can't be fetched.
static void logos_draw(const char* teamId, int x, int y, int size) {
  uint16_t* pix = logos_get(teamId, size);
  if (pix) {  // per-pixel draw avoids RGB565 byte-order ambiguity; 6400 px into a PSRAM sprite is fast
    for (int j = 0; j < size; j++) for (int i = 0; i < size; i++) gfx->drawPixel(x + i, y + j, (uint16_t)pix[j * size + i]);
  } else gfx->drawCircle(x + size / 2, y + size / 2, size / 2 - 2, 0x7BEF);
}
