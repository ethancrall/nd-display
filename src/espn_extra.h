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
// Off-season preview: from one week before the team's first game until kickoff.
inline bool inPreviewWindow(time_t now, time_t firstStart) {
  return firstStart && now >= firstStart - 7 * 86400L && now < firstStart;
}
// Postseason end from core /seasons/{y}: types.items[{id,startDate,endDate}] (VERIFIED). Id 3 = Postseason.
inline time_t parsePostseasonEnd(JsonVariantConst j) {
  for (JsonVariantConst t : j["types"]["items"].as<JsonArrayConst>())
    if (toInt(t["id"]) == 3) return parseIso(t["endDate"] | (const char*)nullptr);
  return 0;
}

// ---------------------------------------------------------------- team news (ESPN news feed)
// GET {site}/news?team={id}&limit=12 (VERIFIED 2026-12-26): articles[].{headline, description, published, categories[]}.
// Each category with a "teamId" is a team the story is tagged with. ESPN tags a focused story with the 1-3 teams it is about,
// but tags league-wide roundups (schedules, bowl picks) with every team in them, 50+ at a time.
static const int NEWS_SHOWN = 3;                       // stories on the news screen
// tier: 0 = ESPN "HeadlineNews" (an actual news item), 1 = a feature/analysis ("Story") that is about the team, 2 = any other story
struct NewsItem { char headline[112]; char summary[160]; time_t published = 0; bool specific = false; uint8_t tier = 2; };
struct News { NewsItem it[NEWS_SHOWN]; int n = 0; int specific = 0; };

inline void asciiClean(const char* in, char* out, size_t n) {
  static const char LATIN1[] = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";   // U+00C0..U+00FF
  size_t o = 0;
  auto put = [&](char c) { if (o + 1 < n) out[o++] = c; };
  for (const unsigned char* p = (const unsigned char*)(in ? in : ""); *p; ) {
    unsigned char c = *p;
    if (c < 0x80) {                                    // plain ASCII
      if (c < 0x20) c = ' ';
      if (c == ' ' && (o == 0 || out[o - 1] == ' ')) { p++; continue; }
      put((char)c); p++;
    } else if (c == 0xC2 && p[1] == 0xA0) { if (o && out[o - 1] != ' ') put(' '); p += 2; }     // no-break space
    else if (c == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF) { put(LATIN1[p[1] - 0x80]); p += 2; }
    else if (c == 0xE2 && p[1] == 0x80) {
      switch (p[2]) {
        case 0x98: case 0x99: put('\''); break;                       // ' '
        case 0x9C: case 0x9D: put('"'); break;                        // " "
        case 0x93: case 0x94: put('-'); break;                        // en / em dash
        case 0xA6: put('.'); put('.'); put('.'); break;               // ellipsis
        case 0xA2: put('-'); break;                                   // bullet
        default: break;
      }
      p += 3;
    } else { p++; while ((*p & 0xC0) == 0x80) p++; }                 // any other multi-byte character: skip it whole
  }
  while (o > 0 && out[o - 1] == ' ') o--;
  out[o < n ? o : n - 1] = 0;
}

// Whole-word, case-insensitive match ("Georgia" is not found in "Georgian", but is in "Georgia Tech": the caller also
// requires the story to be tagged with the team).
inline bool containsWord(const char* hay, const char* needle) {
  if (!hay || !needle || !needle[0]) return false;
  const size_t n = strlen(needle);
  for (const char* p = hay; *p; p++) {
    if (p > hay && isalnum((unsigned char)p[-1])) continue;
    size_t i = 0;
    while (i < n && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
    if (i == n && !isalnum((unsigned char)p[n])) return true;
  }
  return false;
}

// "now", "12m", "3h", "2d", "3w"
inline void fmtAge(time_t published, time_t now, char* out, size_t n) {
  out[0] = 0;
  if (!published || now < published - 60) return;
  const long s = (long)(now - published);
  if (s < 90) snprintf(out, n, "now");
  else if (s < 3600) snprintf(out, n, "%ldm", s / 60);
  else if (s < 86400) snprintf(out, n, "%ldh", s / 3600);
  else if (s < 14 * 86400L) snprintf(out, n, "%ldd", s / 86400);
  else snprintf(out, n, "%ldw", s / (7 * 86400L));
}

// Picks up to NEWS_SHOWN stories for `teamId`. VERIFIED against the real feed (2026-12-30): each article has "type" ("HeadlineNews" =
// news items such as injuries, transfers and arrests; "Story" = everything else, features and roundups included) and
// categories[] with team tags, league tags ("leagueId": 23 = college football; features about baseball, the NFL or betting carry
// another league) and topic/contributor tags.
// A story qualifies only if ESPN tagged it with the team, it has no other league's tag (a baseball feature that mentions the team
// is not team news), and it is not a roundup tagged with more than 12 teams unless the team's name is in its headline.
// Ranking: tier 0 (HeadlineNews) first, then tier 1 (a Story whose headline names the team, or whose summary does and is tagged
// with 12 teams or fewer), then tier 2 (any other Story, only to fill empty slots). Newest first within a tier. HeadlineNews and
// tier-1 stories are kept for 45 days (rare in the off-season), tier-2 for 7. `teamName` may be null (then only tiers 0 and 2 occur).
inline bool parseNews(JsonVariantConst root, const char* teamId, const char* teamName, time_t now, News& out) {
  out = News();
  const int tid = teamId ? atoi(teamId) : 0;
  if (tid <= 0) return false;
  static NewsItem cand[16];
  int nc = 0;
  for (JsonVariantConst a : root["articles"].as<JsonArrayConst>()) {
    if (nc >= 16) break;
    const char* hl = a["headline"] | "";
    if (!hl[0]) continue;
    bool tagged = false, foreign = false; int seen[40], nseen = 0;
    for (JsonVariantConst c : a["categories"].as<JsonArrayConst>()) {
      const int lg = toInt(c["leagueId"], 0);
      if (lg > 0 && lg != 23) foreign = true;
      const int t = toInt(c["teamId"], 0);
      if (t <= 0) continue;
      if (t == tid) tagged = true;
      bool dup = false; for (int i = 0; i < nseen; i++) if (seen[i] == t) { dup = true; break; }
      if (!dup && nseen < 40) seen[nseen++] = t;
    }
    if (!tagged || foreign) continue;
    const char* desc = a["description"] | "";
    const bool isNews = !strcmp(a["type"] | "", "HeadlineNews");
    const bool inHead = containsWord(hl, teamName), inDesc = containsWord(desc, teamName);
    uint8_t tier = 2;
    if (isNews && nseen <= 12) tier = 0;
    else if (inHead || (inDesc && nseen <= 12)) tier = 1;
    const time_t pub = parseIso(a["published"] | (const char*)nullptr);
    if (pub && now - pub > (tier < 2 ? 45 : 7) * 86400L) continue;
    NewsItem& it = cand[nc];
    asciiClean(hl, it.headline, sizeof it.headline);
    asciiClean(desc, it.summary, sizeof it.summary);
    if (!strcmp(it.headline, it.summary)) it.summary[0] = 0;
    it.published = pub; it.tier = tier; it.specific = tier < 2;
    bool dup = false; for (int i = 0; i < nc; i++) if (!strcmp(cand[i].headline, it.headline)) { dup = true; break; }
    if (!dup && it.headline[0]) nc++;
  }
  bool used[16] = {};
  while (out.n < NEWS_SHOWN) {                          // best remaining: lowest tier, then newest
    int best = -1;
    for (int i = 0; i < nc; i++) {
      if (used[i]) continue;
      if (best < 0 || cand[i].tier < cand[best].tier || (cand[i].tier == cand[best].tier && cand[i].published > cand[best].published)) best = i;
    }
    if (best < 0) break;
    used[best] = true;
    out.it[out.n++] = cand[best];
    if (cand[best].specific) out.specific++;
  }
  return out.n > 0;
}

}  // namespace espn
