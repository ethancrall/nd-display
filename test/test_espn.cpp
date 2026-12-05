// Host tests with SYNTHETIC JSON shaped like ESPN's documented responses.
// Build: g++ -std=c++17 -I<ArduinoJson>/src -I../src test_espn.cpp -o t && ./t
#include <cassert>
#include <cstdio>
#include "espn.h"
#include "espn_core.h"
using namespace espn;

static const char* SCHEDULE_PRE = R"({"events":[
 {"id":"1","date":"2026-09-05T16:30Z","competitions":[{"competitors":[
   {"homeAway":"home","team":{"id":"87","abbreviation":"ND"},"score":{"value":31.0}},
   {"homeAway":"away","team":{"id":"2","abbreviation":"AUB"},"score":{"value":10.0}}],
   "status":{"type":{"state":"post","shortDetail":"Final"}}}]},
 {"id":"3","date":"2026-10-17T19:30Z","competitions":[{"competitors":[
   {"homeAway":"home","team":{"id":"87","abbreviation":"ND"}},
   {"homeAway":"away","team":{"id":"99","abbreviation":"LSU"}}],
   "status":{"type":{"state":"pre","shortDetail":"10/17 - 3:30 PM EDT"}}}]},
 {"id":"2","date":"2026-09-26T23:30Z","competitions":[{"competitors":[
   {"homeAway":"away","team":{"id":"87","abbreviation":"ND"}},
   {"homeAway":"home","team":{"id":"61","abbreviation":"GT"}}],
   "status":{"type":{"state":"pre","shortDetail":"9/26"}}}]}]})";

static const char* SCOREBOARD_LIVE = R"({"events":[
 {"id":"2","date":"2026-09-26T23:30Z","status":{"period":3,"displayClock":"7:42",
   "type":{"state":"in","shortDetail":"7:42 - 3rd"}},
  "competitions":[{"competitors":[
   {"homeAway":"away","score":"24","team":{"id":"87","abbreviation":"ND"}},
   {"homeAway":"home","score":"17","team":{"id":"61","abbreviation":"GT"}}],
   "situation":{"down":3,"distance":4,"isRedZone":true,"possession":"87",
     "shortDownDistanceText":"3rd & 4","downDistanceText":"3rd & 4 at GT 18",
     "possessionText":"GT 18"}}]}]})";

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main() {
  JsonDocument d;

  // 1) upcoming: should pick id 2 (soonest pre), skip the final and the later game
  deserializeJson(d, SCHEDULE_PRE);
  GameState g = pickGame(d.as<JsonVariantConst>(), 0);
  CHECK(g.phase == Phase::Pre);
  CHECK(!strcmp(g.eventId, "2"));
  CHECK(!strcmp(g.away.abbr, "ND") && !strcmp(g.home.abbr, "GT"));
  CHECK(g.start == parseIso("2026-09-26T23:30Z"));
  CHECK(g.start == 1790465400);  // sanity: independently computed epoch

  // 2) live game from scoreboard, with situation
  deserializeJson(d, SCOREBOARD_LIVE);
  GameState l;
  CHECK(findEvent(d.as<JsonVariantConst>(), "2", l));
  CHECK(l.phase == Phase::Live);
  CHECK(l.period == 3 && !strcmp(l.clock, "7:42"));
  CHECK(l.away.score == 24 && l.home.score == 17);
  CHECK(!strcmp(l.downDist, "3rd & 4") && !strcmp(l.spot, "GT 18"));
  CHECK(!strcmp(l.possAbbr, "ND") && l.redZone);
  CHECK(!strcmp(periodLabel(l.period), "3RD"));

  // 3) live beats pre when both present
  deserializeJson(d, SCOREBOARD_LIVE);
  GameState p = pickGame(d.as<JsonVariantConst>(), 0);
  CHECK(p.phase == Phase::Live);

  // 4) offseason / empty
  deserializeJson(d, R"({"events":[]})");
  CHECK(pickGame(d.as<JsonVariantConst>(), 0).phase == Phase::None);

  // 5) missing situation fields don't crash
  deserializeJson(d, R"({"events":[{"id":"9","date":"2026-11-01T17:00Z","competitions":[{"competitors":[],
    "status":{"period":1,"displayClock":"15:00","type":{"state":"in"}}}]}]})");
  GameState m = pickGame(d.as<JsonVariantConst>(), 0);
  CHECK(m.phase == Phase::Live && m.downDist[0] == 0);

  // 6) downDistanceText-only fallback
  deserializeJson(d, R"({"events":[{"id":"8","date":"2026-11-01T17:00Z","competitions":[{"competitors":[
    {"homeAway":"home","team":{"id":"87","abbreviation":"ND"},"score":"7"}],
    "status":{"type":{"state":"in"}},
    "situation":{"downDistanceText":"1st & 10 at ND 25"}}]}]})");
  GameState f = pickGame(d.as<JsonVariantConst>(), 0);
  CHECK(!strcmp(f.spot, "ND 25") && !strcmp(f.downDist, "1st & 10"));

  // 7) real-shape (user-pasted) season: all games final -> last final (SYR game), phase Post
  deserializeJson(d, R"({"events":[
   {"id":"a","date":"2026-11-22T00:30Z","competitions":[{"competitors":[
     {"homeAway":"home","team":{"id":"87","abbreviation":"ND"},"score":{"value":24.0,"displayValue":"24"}},
     {"homeAway":"away","team":{"id":"2567","abbreviation":"SMU"},"score":{"value":3.0,"displayValue":"3"}}],
     "status":{"type":{"state":"post"}}}]},
   {"id":"b","date":"2026-11-28T17:00Z","competitions":[{"competitors":[
     {"homeAway":"home","team":{"id":"183","abbreviation":"SYR"},"score":{"value":17.0,"displayValue":"17"}},
     {"homeAway":"away","team":{"id":"87","abbreviation":"ND"},"score":{"value":52.0,"displayValue":"52"}}],
     "status":{"type":{"state":"post"}}}]}]})");
  GameState r = pickGame(d.as<JsonVariantConst>(), 0);
  CHECK(r.phase == Phase::Post && !strcmp(r.eventId, "b") && r.away.score == 52 && r.home.score == 17);

  // 8) core-v2 payloads exactly as pasted from ESPN (final game)
  GameState c; strcpy(c.home.id, "183"); strcpy(c.home.abbr, "SYR"); strcpy(c.away.id, "87"); strcpy(c.away.abbr, "ND");
  deserializeJson(d, R"({"$ref":"x","clock":0.0,"displayClock":"0:00","period":4,"type":{"id":"3","name":"STATUS_FINAL","state":"post","completed":true,"description":"Final","detail":"Final","shortDetail":"Final"}})");
  CHECK(applyCoreStatus(d.as<JsonVariantConst>(), c) && c.phase == Phase::Post && c.period == 4);
  deserializeJson(d, R"({"$ref":"x","lastPlay":{"$ref":"y"},"down":3,"yardLine":33,"distance":6,"isRedZone":false,"homeTimeouts":0,"awayTimeouts":1})");
  CHECK(applyCoreSituation(d.as<JsonVariantConst>(), c));
  CHECK(!strcmp(c.downDist, "3rd & 6") && !strcmp(c.spot, "33") && !c.redZone);
  // possession ref (assumed shape) resolves to team abbreviation
  deserializeJson(d, R"({"down":1,"distance":10,"yardLine":25,"possession":{"$ref":"http://sports.core.api.espn.com/v2/sports/football/leagues/college-football/seasons/2026/teams/87?lang=en"}})");
  CHECK(applyCoreSituation(d.as<JsonVariantConst>(), c) && !strcmp(c.possAbbr, "ND"));
  // live payload as seen on ESPN (Wake Forest at Miami): text fields + possession under "team"
  deserializeJson(d, R"({"lastPlay":{"$ref":"y"},"down":2,"yardLine":43,"distance":2,"downDistanceText":"2nd & 2 at MIA 43","shortDownDistanceText":"2nd & 2","possessionText":"MIA 43","isRedZone":false,"team":{"$ref":"http://sports.core.api.espn.com/v2/sports/football/leagues/college-football/seasons/2026/teams/2390?lang=en"}})");
  { GameState l; strcpy(l.home.id, "2390"); strcpy(l.home.abbr, "MIA"); strcpy(l.away.id, "154"); strcpy(l.away.abbr, "WF");
    CHECK(applyCoreSituation(d.as<JsonVariantConst>(), l));
    CHECK(!strcmp(l.downDist, "2nd & 2") && !strcmp(l.spot, "MIA 43") && !strcmp(l.possAbbr, "MIA")); }
  deserializeJson(d, R"({"down":1,"yardLine":3,"distance":3,"shortDownDistanceText":"1st & Goal","possessionText":"WF 3","isRedZone":true})");
  { GameState l; CHECK(applyCoreSituation(d.as<JsonVariantConst>(), l) && !strcmp(l.downDist, "1st & Goal") && !strcmp(l.spot, "WF 3") && l.redZone); }
  // between plays (seen live after an extra point): down -1, stale yardLine, no text -> nothing to show
  deserializeJson(d, R"({"down":-1,"distance":-1,"yardLine":65,"isRedZone":false})");
  { GameState l; strcpy(l.downDist, "old"); strcpy(l.spot, "old"); CHECK(applyCoreSituation(d.as<JsonVariantConst>(), l) && !l.downDist[0] && !l.spot[0]); }
  // right after a touchdown: live-looking down but yardLine 100 -> blank both
  deserializeJson(d, R"({"down":1,"distance":10,"yardLine":100})");
  { GameState l; CHECK(applyCoreSituation(d.as<JsonVariantConst>(), l) && !l.downDist[0] && !l.spot[0]); }
  deserializeJson(d, R"({"value":24.0,"displayValue":"24"})");
  int sc = -1; CHECK(parseCoreScore(d.as<JsonVariantConst>(), sc) && sc == 24);

  char u[160]; logoUrl("87", 96, u, sizeof u);
  CHECK(strstr(u, "/ncaa/500/87.png&w=96"));
  logoUrl("154", 36, u, sizeof u);
  CHECK(strstr(u, "/ncaa/500-dark/154.png&w=36"));
  CHECK(needsDarkLogo("2294") && needsDarkLogo("2132") && !needsDarkLogo("87") && !needsDarkLogo("61"));

  printf(fails ? "%d FAILED\n" : "all tests passed\n", fails);
  return fails;
}
