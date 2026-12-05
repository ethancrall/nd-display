// espn.h - ESPN college-football JSON -> GameState. Pure C++ (no Arduino deps) so it
// builds on the host for tests and on the ESP32-S3. Requires ArduinoJson v7.
//
// NOTE: written from ESPN's documented/commonly observed site-API shape. It has NOT been
// run against live ESPN responses (the build sandbox can't reach site.api.espn.com).
// Every field read is optional-safe, so a missing field degrades the UI, never crashes.
#pragma once
#include <ArduinoJson.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

namespace espn {

enum class Phase : uint8_t { None, Pre, Live, Post };

struct Team {
  char id[12] = "";
  char abbr[8] = "";
  int  score = -1;  // -1 = no score yet
};

struct GameState {
  Phase  phase = Phase::None;
  char   eventId[16] = "";
  time_t start = 0;            // UTC epoch
  Team   home, away;
  int    period = 0;           // 1-4, 5+ = OT
  char   clock[12] = "";       // "12:34"
  char   downDist[28] = "";    // "3rd & 4"
  char   spot[24] = "";        // "ND 35"  (ball location)
  char   possAbbr[8] = "";     // team with the ball
  bool   redZone = false;
  char   detail[40] = "";      // ESPN shortDetail e.g. "Halftime", "End of 2nd"
  bool   valid() const { return phase != Phase::None; }
};

inline void copy(char* dst, size_t n, const char* src) {
  if (!src) { dst[0] = 0; return; }
  strncpy(dst, src, n - 1);
  dst[n - 1] = 0;
}

// "2026-09-05T16:30Z" or "...T16:30:00Z" -> UTC epoch. Returns 0 on failure.
inline time_t parseIso(const char* s) {
  if (!s) return 0;
  int Y, M, D, h, m, sec = 0;
  if (sscanf(s, "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &sec) < 5) return 0;
  // days-from-civil (Howard Hinnant), avoids needing timegm()
  Y -= M <= 2;
  long era = (Y >= 0 ? Y : Y - 399) / 400;
  unsigned yoe = (unsigned)(Y - era * 400);
  unsigned doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  long days = era * 146097 + (long)doe - 719468;
  return (time_t)(days * 86400L + h * 3600L + m * 60L + sec);
}

inline Phase phaseFromState(const char* st) {
  if (!st) return Phase::None;
  if (!strcmp(st, "in")) return Phase::Live;
  if (!strcmp(st, "pre")) return Phase::Pre;
  if (!strcmp(st, "post")) return Phase::Post;
  return Phase::None;
}

// Parse one ESPN "event" object (same shape in scoreboard and team-schedule responses).
inline bool parseEvent(JsonVariantConst ev, GameState& out) {
  GameState g;
  copy(g.eventId, sizeof g.eventId, ev["id"] | "");
  g.start = parseIso(ev["date"] | (const char*)nullptr);

  JsonVariantConst comp = ev["competitions"][0];
  if (comp.isNull()) return false;
  if (!g.start) g.start = parseIso(comp["date"] | (const char*)nullptr);

  // status lives on the competition (scoreboard & schedule) or on the event (scoreboard)
  JsonVariantConst st = comp["status"].isNull() ? ev["status"] : comp["status"];
  g.phase = phaseFromState(st["type"]["state"] | (const char*)nullptr);
  g.period = st["period"] | 0;
  copy(g.clock, sizeof g.clock, st["displayClock"] | "");
  copy(g.detail, sizeof g.detail, st["type"]["shortDetail"] | "");

  for (JsonVariantConst c : comp["competitors"].as<JsonArrayConst>()) {
    Team& t = (strcmp(c["homeAway"] | "", "home") == 0) ? g.home : g.away;
    copy(t.id, sizeof t.id, c["team"]["id"] | c["id"] | "");
    copy(t.abbr, sizeof t.abbr, c["team"]["abbreviation"] | "");
    // score is a string in scoreboard ("21") but an object {value,displayValue} in schedule
    JsonVariantConst sc = c["score"];
    if (sc.is<const char*>()) t.score = atoi(sc.as<const char*>());
    else if (sc.is<int>()) t.score = sc.as<int>();
    else if (sc["value"].is<float>()) t.score = (int)sc["value"].as<float>();
  }

  JsonVariantConst sit = comp["situation"];
  if (!sit.isNull()) {
    copy(g.downDist, sizeof g.downDist,
         sit["shortDownDistanceText"] | sit["downDistanceText"] | "");
    copy(g.spot, sizeof g.spot, sit["possessionText"] | "");
    g.redZone = sit["isRedZone"] | false;
    const char* poss = sit["possession"] | "";   // team id with the ball
    if (poss[0]) {
      if (!strcmp(poss, g.home.id)) copy(g.possAbbr, sizeof g.possAbbr, g.home.abbr);
      else if (!strcmp(poss, g.away.id)) copy(g.possAbbr, sizeof g.possAbbr, g.away.abbr);
    }
    // Fallback: "3rd & 4 at MIA 34" -> spot "MIA 34", downDist "3rd & 4"
    if (!g.spot[0]) {
      const char* full = sit["downDistanceText"] | "";
      const char* at = strstr(full, " at ");
      if (at) copy(g.spot, sizeof g.spot, at + 4);
    }
    // keep downDist short ("3rd & 4"), the spot is shown separately
    if (char* at2 = strstr(g.downDist, " at ")) *at2 = 0;
  }

  out = g;
  return g.phase != Phase::None;
}

// Choose what to show from a team schedule response (or any {"events":[...]} list):
//   1) a game that is in progress, else
//   2) the soonest game that hasn't finished (pre), else
//   3) the most recent final (so the display isn't blank right after a game), else None.
inline GameState pickGame(JsonVariantConst root, time_t now) {
  GameState live, nextPre, lastPost;
  for (JsonVariantConst ev : root["events"].as<JsonArrayConst>()) {
    GameState g;
    if (!parseEvent(ev, g)) continue;
    if (g.phase == Phase::Live) { live = g; break; }
    if (g.phase == Phase::Pre) {
      if (!nextPre.valid() || g.start < nextPre.start) nextPre = g;
    } else if (g.phase == Phase::Post) {
      if (!lastPost.valid() || g.start > lastPost.start) lastPost = g;
    }
  }
  (void)now;
  if (live.valid()) return live;
  if (nextPre.valid()) return nextPre;
  return lastPost;
}

// Find one event by id in a scoreboard response (used to get live `situation`).
inline bool findEvent(JsonVariantConst scoreboard, const char* id, GameState& out) {
  for (JsonVariantConst ev : scoreboard["events"].as<JsonArrayConst>())
    if (!strcmp(ev["id"] | "", id)) return parseEvent(ev, out);
  return false;
}

// Short quarter label: 1->"1ST", 2->"2ND", 3->"3RD", 4->"4TH", >=5->"OT"
inline const char* periodLabel(int p) {
  switch (p) { case 1: return "1ST"; case 2: return "2ND"; case 3: return "3RD";
               case 4: return "4TH"; default: return p >= 5 ? "OT" : ""; }
}

// Teams whose standard logo is mostly pure black (>= 60% of its opaque pixels), which vanishes on the black
// UI background. Measured over ~600 ESPN college teams on 2026-11-29; everyone else keeps their colored logo.
inline bool needsDarkLogo(const char* teamId) {
  static const char* const IDS[] = {"154" /*Wake Forest*/, "2294" /*Iowa*/, "2132" /*Cincinnati*/,
                                    "175" /*Ithaca*/, "2699" /*West Liberty*/, "2477" /*Ohio Dominican*/};
  for (const char* id : IDS) if (teamId && !strcmp(teamId, id)) return true;
  return false;
}

// Logo URL from team id; ESPN's image combiner resizes server-side so the ESP32 only decodes a small PNG.
// Colored logo by default; the white "500-dark" variant only for needsDarkLogo() teams.
inline void logoUrl(const char* teamId, int px, char* buf, size_t n) {
  snprintf(buf, n,
           "https://a.espncdn.com/combiner/i?img=/i/teamlogos/ncaa/%s/%s.png&w=%d&h=%d",
           needsDarkLogo(teamId) ? "500-dark" : "500", teamId, px, px);
}

}  // namespace espn
