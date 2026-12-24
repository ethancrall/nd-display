// espn_extra.h - rankings (CFP preferred, AP fallback), "how long to keep showing a final", season logic
// and countdown date math. Pure C++ (host-tested, see test/test_extra.cpp).
// Shapes marked VERIFIED were checked against live ESPN responses on 2026-11-29.
#pragma once
#include "espn.h"
#include "espn_core.h"
#include <ctype.h>
#include <time.h>

namespace espn {

inline int toInt(JsonVariantConst v, int def = 0) {
  if (v.is<const char*>()) return atoi(v.as<const char*>());
  if (v.is<int>()) return v.as<int>();
  return def;
}
inline bool startsWith(const char* s, const char* p) { return s && !strncmp(s, p, strlen(p)); }
inline bool containsI(const char* s, const char* sub) {
  if (!s) return false;
  size_t n = strlen(sub);
  for (; *s; s++) { size_t i = 0; while (i < n && s[i] && tolower((unsigned char)s[i]) == tolower((unsigned char)sub[i])) i++; if (i == n) return true; }
  return false;
}

// ---------------------------------------------------------------- rankings
struct Ranked { int rank = 0; char id[12] = ""; char name[28] = ""; };
static const int RANK_SHOWN = 12;   // how many teams the rankings screen lists
struct Rankings { Ranked t[RANK_SHOWN]; int n = 0; char label[20] = ""; char week[12] = ""; bool preseason = false; };

// id -> school name, collected from every poll in the site rankings response (CFP lists ids only)
struct NameMap {
  struct E { char id[12]; char name[28]; } e[64];
  int n = 0;
  void add(const char* id, const char* name) {
    if (!id || !name || !id[0] || !name[0]) return;
    for (int i = 0; i < n; i++) if (!strcmp(e[i].id, id)) return;
    if (n < 64) { copy(e[n].id, sizeof e[n].id, id); copy(e[n].name, sizeof e[n].name, name); n++; }
  }
  const char* find(const char* id) const { for (int i = 0; i < n; i++) if (!strcmp(e[i].id, id)) return e[i].name; return nullptr; }
};

// "... AP Poll: Week 14" -> "WEEK 14"
inline void weekFromText(const char* s, char* out, size_t n) {
  out[0] = 0;
  const char* p = s ? strstr(s, "Week ") : nullptr;
  if (p) snprintf(out, n, "WEEK %d", atoi(p + 5));
  else if (containsI(s, "preseason")) snprintf(out, n, "PRESEASON");
}
// Is this poll headline a preseason poll? Accepts an explicit "Preseason", or any headline that is neither a
// numbered week nor a "Final" poll (so last season's final poll is never mistaken for the new preseason one).
inline bool isPreseasonHeadline(const char* h) {
  if (containsI(h, "preseason")) return true;
  return h && h[0] && !strstr(h, "Week ") && !containsI(h, "final");
}

// AP poll from the site /rankings response (VERIFIED: rankings[].{name,type:"ap",shortHeadline,
// ranks[].{current,team.{id,location,abbreviation}}}). Also fills `names` from ALL polls.
inline bool parseAp(JsonVariantConst root, Rankings& out, NameMap* names = nullptr) {
  JsonVariantConst ap, first;
  for (JsonVariantConst r : root["rankings"].as<JsonArrayConst>()) {
    if (r["ranks"].as<JsonArrayConst>().size() == 0) continue;
    if (first.isNull()) first = r;
    if (ap.isNull() && !strcmp(r["type"] | "", "ap")) ap = r;
    if (names) for (JsonVariantConst e : r["ranks"].as<JsonArrayConst>())
      names->add(e["team"]["id"] | "", e["team"]["location"] | "");
  }
  JsonVariantConst use = ap.isNull() ? first : ap;
  if (use.isNull()) return false;
  Rankings R;
  strcpy(R.label, "AP POLL");
  const char* head = use["shortHeadline"] | use["headline"] | "";
  weekFromText(head, R.week, sizeof R.week);
  R.preseason = isPreseasonHeadline(head);
  int seq = 0;
  for (JsonVariantConst e : use["ranks"].as<JsonArrayConst>()) {
    int rank = toInt(e["current"], seq + 1); seq++;
    if (rank < 1 || rank > RANK_SHOWN) continue;
    Ranked& t = R.t[rank - 1];
    t.rank = rank;
    copy(t.id, sizeof t.id, e["team"]["id"] | "");
    copy(t.name, sizeof t.name, e["team"]["location"] | e["team"]["nickname"] | "");
  }
  for (int i = 0; i < RANK_SHOWN; i++) if (R.t[i].rank) R.n++;
  out = R;
  return R.n > 0;
}

// Is the CFP poll (id 21, "Playoff Committee Rankings") published this season? VERIFIED: it appears in
// availableRankings[] with seasonType + week even when it is absent from rankings[].
inline bool findCfp(JsonVariantConst root, int& seasonType, int& week) {
  for (JsonVariantConst a : root["availableRankings"].as<JsonArrayConst>()) {
    if (toInt(a["id"]) == 21 || containsI(a["name"] | "", "playoff")) {
      seasonType = toInt(a["seasonType"], 2); week = toInt(a["week"], 0);
      return week > 0;
    }
  }
  return false;
}

// CFP poll from core: .../seasons/{y}/types/{t}/weeks/{w}/rankings/21  (VERIFIED keys: headline, ranks;
// each rank's team is a $ref URL, so names come from `names`; unresolved ones are left blank for the caller)
inline bool parseCfp(JsonVariantConst root, const NameMap& names, Rankings& out) {
  Rankings R;
  strcpy(R.label, "CFP RANKINGS");
  weekFromText(root["headline"] | root["shortHeadline"] | "", R.week, sizeof R.week);
  int seq = 0;
  for (JsonVariantConst e : root["ranks"].as<JsonArrayConst>()) {
    int rank = toInt(e["current"], seq + 1); seq++;
    if (rank < 1 || rank > RANK_SHOWN) continue;
    Ranked& t = R.t[rank - 1];
    t.rank = rank;
    idFromRef(e["team"]["$ref"] | (const char*)nullptr, t.id, sizeof t.id);
    const char* nm = names.find(t.id);
    copy(t.name, sizeof t.name, nm ? nm : "");
  }
  for (int i = 0; i < RANK_SHOWN; i++) if (R.t[i].rank) R.n++;
  out = R;
  return R.n > 0;
}

// ---------------------------------------------------------------- schedule picking
struct Picks { GameState live, nextPre, lastPost; };
// Merges one {"events":[...]} list into `p` (call again for the postseason list).
inline void pickAll(JsonVariantConst root, Picks& p) {
  for (JsonVariantConst ev : root["events"].as<JsonArrayConst>()) {
    GameState g;
    if (!parseEvent(ev, g)) continue;
    if (g.phase == Phase::Live) p.live = g;
    else if (g.phase == Phase::Pre) { if (!p.nextPre.valid() || g.start < p.nextPre.start) p.nextPre = g; }
    else if (g.phase == Phase::Post) { if (!p.lastPost.valid() || g.start > p.lastPost.start) p.lastPost = g; }
  }
}

// ---------------------------------------------------------------- how long to show a final score
// Next local midnight after t (uses the process time zone: configTzTime on the device).
inline time_t nextLocalMidnight(time_t t) {
  struct tm lt; localtime_r(&t, &lt);
  lt.tm_mday += 1; lt.tm_hour = 0; lt.tm_min = 0; lt.tm_sec = 0; lt.tm_isdst = -1;
  return mktime(&lt);
}
// Show a final until the later of: end of that calendar day, or 3 hours after the game ended.
inline time_t finalShowUntil(time_t end) {
  time_t midnight = nextLocalMidnight(end), plus3 = end + 3 * 3600L;
  return midnight > plus3 ? midnight : plus3;
}
// Game end time: wall-clock of the last play (VERIFIED: core play has "wallclock":"2026-11-28T20:14:10Z"),
// else kickoff + 3 hours.
inline time_t gameEndTime(const char* lastPlayWallclock, time_t start) {
  time_t t = parseIso(lastPlayWallclock);
  return t ? t : start + 3 * 3600L;
}

// ---------------------------------------------------------------- civil-date math (no libc time zone)
inline long daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}
inline int weekday(long days) { int w = (int)((days + 4) % 7); return w < 0 ? w + 7 : w; }  // 0 = Sunday
inline long laborDay(int year) { long s = daysFromCivil(year, 9, 1); return s + ((1 - weekday(s) + 7) % 7); }
// Week 0 Saturday = 9 days before Labor Day. VERIFIED against ESPN first games: 2025-08-23, 2026-08-29.
inline long week0Saturday(int year) { return laborDay(year) - 9; }
inline void civilFromDays(long z, int& y, int& m, int& d) {
  z += 719468;
  long era = (z >= 0 ? z : z - 146096) / 146097;
  unsigned doe = (unsigned)(z - era * 146097);
  unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = (int)(yoe + era * 400);
  unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  unsigned mp = (5 * doy + 2) / 153;
  d = (int)(doy - (153 * mp + 2) / 5 + 1);
  m = (int)(mp < 10 ? mp + 3 : mp - 9);
  y += m <= 2;
}
inline void fmtCivil(long days, char* out, size_t n) {   // "Sat, Aug 28"
  static const char* WD[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
  static const char* MO[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
  int y, m, d; civilFromDays(days, y, m, d);
  snprintf(out, n, "%s, %s %d", WD[weekday(days)], MO[m - 1], d);
}

// ---------------------------------------------------------------- is the season ongoing?
// From the Week 0 kickoff day through the end of the postseason. The end date comes from ESPN (core
// /seasons/{y}: Postseason type endDate, e.g. 2027-01-28) and is consulted in January AND February, so a
// postseason that runs into February (e.g. a bigger playoff) is handled. A 10-day grace after that date
// covers ESPN capping the end at Feb 1 and keeps the final poll up for a few days. `postEnd` = 0 means
// unknown: assume it ended Jan 31 and allow until Feb 15. Mar-Jul and Aug before kickoff = off-season.
inline bool seasonOngoing(int month, long today, int year, time_t now, time_t postEnd) {
  if (month >= 8) return today >= week0Saturday(year);
  if (month == 1 || month == 2) {
    if (postEnd) return now < postEnd + 10 * 86400L;
    return month == 1 || today <= daysFromCivil(year, 2, 15);
  }
  return false;
}
// Off-season preview: from one week before ND's first game until kickoff.
inline bool inPreviewWindow(time_t now, time_t firstStart) {
  return firstStart && now >= firstStart - 7 * 86400L && now < firstStart;
}
// Postseason end from core /seasons/{y}: types.items[{id,startDate,endDate}] (VERIFIED). Id 3 = Postseason.
inline time_t parsePostseasonEnd(JsonVariantConst j) {
  for (JsonVariantConst t : j["types"]["items"].as<JsonArrayConst>())
    if (toInt(t["id"]) == 3) return parseIso(t["endDate"] | (const char*)nullptr);
  return 0;
}

}  // namespace espn
