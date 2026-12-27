// ui.h - minimalist ESPN-app style screens: black background, white text, one red "live" accent.
// Layout constants mirror mockup/render.py. Fonts are LovyanGFX's built-in GFX FreeSansBold set.
#pragma once
#include "display.h"
#include "espn.h"
#include "logos.h"
#include "espn_extra.h"
#include "config.h"

#define C565(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|((b)>>3)))
static const uint16_t WHT = C565(255,255,255), GRY = C565(150,150,150), DIMC = C565(110,110,110),
                      LINEC = C565(40,40,40), REDC = C565(226,58,48), GOLD = C565(201,162,39);

enum FontId : uint8_t { F9, F12, F18, F24 };   // ~18/24/36/48 px em
static const lgfx::IFont* fontOf(uint8_t f) {
  switch (f) { case F9: return &fonts::FreeSansBold9pt7b; case F12: return &fonts::FreeSansBold12pt7b;
               case F18: return &fonts::FreeSansBold18pt7b; default: return &fonts::FreeSansBold24pt7b; }
}

// Draw text at (x,y) with the given datum; if maxW > 0 shrink until it fits.
static void txt(const char* s, int x, int y, uint8_t f, uint16_t col,
                textdatum_t datum = textdatum_t::middle_center, float scale = 1.0f, int maxW = 0) {
  gfx->setFont(fontOf(f));
  gfx->setTextDatum(datum);
  gfx->setTextColor(col);
  gfx->setTextSize(scale);
  if (maxW) while (scale > 0.6f && gfx->textWidth(s) > maxW) { scale -= 0.05f; gfx->setTextSize(scale); }
  gfx->drawString(s, x, y);
  gfx->setTextSize(1.0f);
}

static void startScreen(const char* header, bool liveDot = false) {
  gfx->fillScreen(0);
  if (liveDot) gfx->fillCircle(29, 24, 5, REDC);
  if (header && header[0]) txt(header, liveDot ? 44 : 24, 24, F12, liveDot ? WHT : GRY, textdatum_t::middle_left);
  gfx->drawFastHLine(0, 46, 480, LINEC);
}

// One team row: logo, abbreviation (+ gold dot if it has the ball), score.
static void drawRow(const espn::Team& t, int cy, int scoreX, bool dim, bool hasBall) {
  logos_draw(t.id, 24, cy - 40, 80);
  txt(t.abbr, 124, cy, F18, dim ? GRY : WHT, textdatum_t::middle_left);
  if (hasBall) {   // little football in the left margin, beside the logo: a fixed spot, so it can never run into the score
    gfx->fillEllipse(13, cy, 9, 5, GOLD);
    gfx->drawFastHLine(9, cy, 8, 0);                                   // laces
    gfx->drawFastVLine(11, cy - 2, 5, 0); gfx->drawFastVLine(13, cy - 2, 5, 0); gfx->drawFastVLine(15, cy - 2, 5, 0);
  }
  char sc[8]; snprintf(sc, sizeof sc, "%d", t.score < 0 ? 0 : t.score);
  txt(sc, scoreX, cy, F24, dim ? DIMC : WHT, textdatum_t::middle_right, 1.25f);
}

// Away on top, home on the bottom (like the ESPN app).
static void drawLive(const espn::GameState& g) {
  char hdr[24];
  const bool endMark = g.detail[0] && strstr(g.detail, "End");
  const bool halftime = g.detail[0] && strstr(g.detail, "Half");   // ESPN keeps the last play's down and spot during halftime
  if (endMark && g.period >= 4 && g.away.score != g.home.score) {
    snprintf(hdr, sizeof hdr, "FINAL");                 // end of 4th/OT with a leader = game over
  } else if (endMark) {
    snprintf(hdr, sizeof hdr, "END Q%d", g.period);     // end of a quarter (or tied -> overtime next)
  } else if (halftime) {
    snprintf(hdr, sizeof hdr, "HALFTIME");
  } else if (g.period > 4) snprintf(hdr, sizeof hdr, "OT  %s", g.clock);
  else snprintf(hdr, sizeof hdr, "Q%d  %s", g.period, g.clock);
  startScreen(hdr, true);
  const int ys[2] = {115, 251}, SCORE_X = 312;
  const espn::Team* t[2] = {&g.away, &g.home};
  for (int i = 0; i < 2; i++)
    drawRow(*t[i], ys[i], SCORE_X, false, g.possAbbr[0] && !strcmp(g.possAbbr, t[i]->abbr));
  gfx->drawFastHLine(24, 183, SCORE_X - 24, LINEC);
  // right-hand situation panel
  gfx->drawFastVLine(334, 62, 242, LINEC);
  const int cx = 408;
  txt("DOWN", cx, 92, F9, GRY);
  txt(halftime ? "" : g.downDist[0] ? g.downDist : "-", cx, 124, F12, WHT, textdatum_t::middle_center, 1.3f, 136);
  txt("BALL ON", cx, 186, F9, GRY);
  // NOTE: spot is ESPN's raw yardLine until verified on a live game (see espn_core.h)
  txt(halftime ? "" : g.spot[0] ? g.spot : "-", cx, 218, F12, WHT, textdatum_t::middle_center, 1.3f, 136);
  if (g.redZone) {
    gfx->fillRoundRect(cx - 52, 254, 104, 26, 6, REDC);
    txt("RED ZONE", cx, 267, F9, WHT);
  }
  display_push();
}

static void drawFinal(const espn::GameState& g) {
  startScreen("FINAL");
  const int ys[2] = {115, 251}, SCORE_X = 440;
  const espn::Team* t[2] = {&g.away, &g.home};
  int hi = t[0]->score > t[1]->score ? t[0]->score : t[1]->score;
  for (int i = 0; i < 2; i++) drawRow(*t[i], ys[i], SCORE_X, t[i]->score < hi, false);
  gfx->drawFastHLine(24, 183, 432, LINEC);
  display_push();
}

// Teams are the focus (big logos + abbreviations, vertically centered); date/time are small, at the bottom.
// dateStr e.g. "SAT, OCT 17", timeStr e.g. "3:30 PM"
static void drawUpcoming(const espn::GameState& g, const char* dateStr, const char* timeStr) {
  startScreen("NEXT GAME");
  const espn::Team* t[2] = {&g.away, &g.home};
  const int cx[2] = {120, 360};
  for (int i = 0; i < 2; i++) {
    logos_draw(t[i]->id, cx[i] - 56, 64, 112);
    txt(t[i]->abbr, cx[i], 208, F24, WHT);
  }
  txt("@", 240, 120, F18, DIMC);
  txt(dateStr, 240, 262, F12, WHT, textdatum_t::middle_center, 1.0f, 440);
  txt(timeStr, 240, 292, F12, WHT, textdatum_t::middle_center, 1.0f, 440);
  display_push();
}

// Two columns of six; rank numbers gray, the home team's (cfg.teamId) number gold. 40 px per row with 36 px logos is the
// tightest that fits between the header line and the bottom of the screen.
static void drawTop10(const espn::Rankings& R) {
  startScreen(R.label);
  if (R.week[0]) txt(R.week, 456, 24, F12, GRY, textdatum_t::middle_right);
  gfx->drawFastVLine(240, 62, 244, LINEC);
  const int PER_COL = espn::RANK_SHOWN / 2;
  for (int i = 0; i < espn::RANK_SHOWN; i++) {
    const espn::Ranked& t = R.t[i];
    if (!t.rank) continue;
    const int x0 = 16 + (i / PER_COL) * 240, cy = 83 + (i % PER_COL) * 40;
    char num[4]; snprintf(num, sizeof num, "%d", t.rank);
    txt(num, x0 + 14, cy, F12, !strcmp(t.id, cfg.teamId) ? GOLD : GRY);
    logos_draw(t.id, x0 + 40, cy - 18, 36);
    txt(t.name[0] ? t.name : t.id, x0 + 88, cy, F12, WHT, textdatum_t::middle_left, 1.0f, 124);
  }
  display_push();
}

// e.g. label "2027 SEASON", days 272, dateText "Sat, Aug 28"
static void drawCountdown(long days, const char* label, const char* dateText) {
  startScreen(label);
  char n[12]; snprintf(n, sizeof n, "%ld", days);
  txt(n, 240, 142, F24, WHT, textdatum_t::middle_center, 2.2f);
  txt(days == 1 ? "DAY TO KICKOFF" : "DAYS TO KICKOFF", 240, 222, F12, GRY);
  txt(dateText, 240, 268, F12, GOLD);
  display_push();
}

#include "splash.h"   // loading-screen pictures; needs txt() and the colours above

// ---- team news: headlines + how long ago each was posted, no pictures. Mirrors mockup/render.py news().
// Word-wraps `s` into at most maxLines lines of maxW pixels; the last line ends in "..." if the text was cut. Returns the line count.
static int wrapText(const char* s, int maxW, int maxLines, char lines[][64]) {
  int n = 0; const char* p = s;
  while (*p == ' ') p++;
  while (*p && n < maxLines) {
    size_t len = 0, lastSpace = 0; char buf[64];
    while (p[len] && len < 62) {                      // longest prefix that fits
      buf[len] = p[len]; buf[len + 1] = 0;
      if (gfx->textWidth(buf) > maxW) break;
      if (p[len] == ' ') lastSpace = len;
      len++;
    }
    if (p[len] == ' ') lastSpace = len;
    if (p[len] && lastSpace > 0) len = lastSpace;     // break at a space unless one long word fills the line
    if (len == 0) len = 1;
    memcpy(lines[n], p, len); lines[n][len] = 0;
    p += len; while (*p == ' ') p++;
    if (!*p || n == maxLines - 1) {
      if (*p) {                                       // cut: shorten the last line until "..." fits
        size_t l = strlen(lines[n]);
        while (l > 0 && l > 58) l--;                  // room for "..." in the 64-byte line
        for (;; l--) { snprintf(buf, sizeof buf, "%.*s...", (int)l, lines[n]); if (l == 0 || gfx->textWidth(buf) <= maxW) break; }
        memcpy(lines[n], buf, strlen(buf) + 1);
      }
      n++; break;
    }
    n++;
  }
  return n;
}

static void drawNews(const espn::News& N, const char* teamName, time_t now) {
  char hdr[40];
  snprintf(hdr, sizeof hdr, "%s NEWS", teamName && teamName[0] ? teamName : "TEAM");
  for (char* c = hdr; *c; c++) *c = toupper((unsigned char)*c);
  startScreen(hdr);
  gfx->setFont(fontOf(F9)); gfx->setTextSize(1.0f);
  const int LH = 24, X = 40, W = 456 - X;
  int y = 58;
  for (int i = 0; i < N.n; i++) {
    char hl[3][64], age[16];
    gfx->setFont(fontOf(F9));
    const int nh = wrapText(N.it[i].headline, W, 2, hl);
    espn::fmtAge(N.it[i].published, now, age, sizeof age);
    const bool ns = age[0] != 0;
    int h = nh * LH + (ns ? LH - 2 : 0);
    if (y + h > 312) break;                           // never draw half a story
    gfx->fillRect(24, y + 3, 4, h - 6, N.it[i].specific ? GOLD : LINEC);
    for (int k = 0; k < nh; k++) txt(hl[k], X, y + k * LH, F9, WHT, textdatum_t::top_left);
    if (ns) txt(age, X, y + nh * LH - 2, F9, GRY, textdatum_t::top_left);
    y += h + 14;
  }
  display_push();
}

static void drawMessage(const char* a, const char* b = "") {
  if (splash::active) { splash::setStatus(a, b); return; }   // loading screen is up: just update its small status line
  gfx->fillScreen(0);
  txt(a, 240, b[0] ? 146 : 160, F12, WHT, textdatum_t::middle_center, 1.0f, 440);
  if (b[0]) txt(b, 240, 188, F9, GRY, textdatum_t::middle_center, 1.0f, 440);
  display_push();
}

// Wi-Fi setup screen: shown when the display cannot join a network (first boot, or the router is gone).
static void drawSetup(const char* ssid, const char* pass, const char* url) {
  startScreen("WI-FI SETUP");
  txt("1. Join this Wi-Fi network", 240, 84, F9, GRY);
  txt(ssid, 240, 116, F12, WHT);
  txt("Password", 240, 160, F9, GRY);
  txt(pass, 240, 190, F12, GOLD);
  txt("2. Then open in a browser", 240, 238, F9, GRY);
  txt(url, 240, 270, F12, WHT);
  display_push();
}
