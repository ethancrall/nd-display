#include <cstdio>
#include <cstdlib>
#include "espn_extra.h"
using namespace espn;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

// local time helper in US Eastern
static time_t et(int y, int mo, int d, int h, int mi) {
  struct tm t = {}; t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1;
  return mktime(&t);
}

int main() {
  setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1); tzset();

  // ---- how long to show a final (user's examples), US Eastern
  CHECK(finalShowUntil(et(2026,11,28,15,0))  == et(2026,11,29,0,0));   // ends 3pm  -> midnight
  CHECK(finalShowUntil(et(2026,11,28,19,0))  == et(2026,11,29,0,0));   // ends 7pm  -> midnight
  CHECK(finalShowUntil(et(2026,11,28,21,0))  == et(2026,11,29,0,0));   // ends 9pm  -> midnight (exactly 3h)
  CHECK(finalShowUntil(et(2026,11,28,21,30)) == et(2026,11,29,0,30));  // ends 9:30 -> 3h later wins
  CHECK(finalShowUntil(et(2026,11,28,23,0))  == et(2026,11,29,2,0));   // ends 11pm -> 2am
  // real wallclock from ESPN (SYR game): 2026-11-28T20:14:10Z = 3:14pm EST -> until midnight EST
  time_t end = gameEndTime("2026-11-28T20:14:10Z", 0);
  CHECK(end == parseIso("2026-11-28T20:14:10Z") && finalShowUntil(end) == et(2026,11,29,0,0));
  // fallback: unknown finish = kickoff + 3h (kickoff noon -> "finish" 3pm -> midnight)
  CHECK(gameEndTime(nullptr, et(2026,11,28,12,0)) == et(2026,11,28,15,0));
  // DST change day still lands on a real midnight
  CHECK(finalShowUntil(et(2026,11,1,18,0)) == et(2026,11,2,0,0));

  // ---- dates
  int y, m, d;
  civilFromDays(week0Saturday(2025), y, m, d); CHECK(y == 2025 && m == 8 && d == 23);   // ESPN first game 2025
  civilFromDays(week0Saturday(2026), y, m, d); CHECK(y == 2026 && m == 8 && d == 29);   // ESPN first game 2026
  civilFromDays(week0Saturday(2027), y, m, d); CHECK(y == 2027 && m == 8 && d == 28);
  char buf[24]; fmtCivil(week0Saturday(2027), buf, sizeof buf); CHECK(!strcmp(buf, "Sat, Aug 28"));
  CHECK(week0Saturday(2027) - daysFromCivil(2026, 11, 29) == 272);

  // ---- season window
  time_t postEnd = parseIso("2027-01-28T07:59Z");
  CHECK(seasonOngoing(11, daysFromCivil(2026,11,29), 2026, 0, 0));
  CHECK(seasonOngoing(12, daysFromCivil(2026,12,20), 2026, 0, 0));
  CHECK(seasonOngoing(1, daysFromCivil(2027,1,27), 2027, parseIso("2027-01-27T12:00Z"), postEnd));
  CHECK(seasonOngoing(2, daysFromCivil(2027,2,6), 2027, parseIso("2027-02-06T12:00Z"), postEnd));    // inside 10-day grace
  CHECK(!seasonOngoing(2, daysFromCivil(2027,2,8), 2027, parseIso("2027-02-08T12:00Z"), postEnd));   // grace over -> countdown
  // postseason that runs into February (ESPN end date Feb 9): still ongoing on Feb 5 and Feb 15, over by Feb 25
  time_t feb9 = parseIso("2028-02-09T07:59Z");
  CHECK(seasonOngoing(2, daysFromCivil(2028,2,5), 2028, parseIso("2028-02-05T12:00Z"), feb9));
  CHECK(seasonOngoing(2, daysFromCivil(2028,2,15), 2028, parseIso("2028-02-15T12:00Z"), feb9));
  CHECK(!seasonOngoing(2, daysFromCivil(2028,2,25), 2028, parseIso("2028-02-25T12:00Z"), feb9));
  // ESPN caps the end at Feb 1 although the title game is Feb 8: grace still covers it
  CHECK(seasonOngoing(2, daysFromCivil(2028,2,8), 2028, parseIso("2028-02-08T20:00Z"), parseIso("2028-02-01T07:59Z")));
  // unknown end date: assume Jan 31, tolerate until Feb 15
  CHECK(seasonOngoing(1, daysFromCivil(2027,1,31), 2027, 0, 0) && seasonOngoing(2, daysFromCivil(2027,2,15), 2027, 0, 0));
  CHECK(!seasonOngoing(2, daysFromCivil(2027,2,16), 2027, 0, 0) && !seasonOngoing(3, daysFromCivil(2027,3,1), 2027, 0, 0));
  CHECK(!seasonOngoing(7, daysFromCivil(2027,7,4), 2027, 0, 0));
  CHECK(!seasonOngoing(8, daysFromCivil(2027,8,27), 2027, 0, 0) && seasonOngoing(8, daysFromCivil(2027,8,28), 2027, 0, 0));
  JsonDocument d0;
  deserializeJson(d0, R"({"types":{"items":[{"id":"1","endDate":"2026-08-22T06:59Z"},{"id":"2","startDate":"2026-08-22T07:00Z","endDate":"2026-12-13T07:59Z"},
     {"id":"3","startDate":"2026-12-13T08:00Z","endDate":"2027-01-28T07:59Z"},{"id":"4","endDate":"2027-02-01T07:59Z"}]}})");
  CHECK(parsePostseasonEnd(d0.as<JsonVariantConst>()) == postEnd);

  // ---- AP poll + name map + CFP, using the verified ESPN shapes
  JsonDocument d1;
  deserializeJson(d1, R"({"latestSeason":{"year":2026},
   "availableRankings":[{"id":"21","name":"Playoff Committee Rankings","seasonType":2,"shortName":"CFP Rankings","week":"13"},
                        {"id":"1","name":"AP Top 25","seasonType":2,"week":"14"}],
   "rankings":[
   {"name":"AP Top 25","type":"ap","shortHeadline":"2026 AP Poll: Week 14","ranks":[
     {"current":1,"team":{"id":"61","location":"Georgia","abbreviation":"UGA"}},
     {"current":2,"team":{"id":"254","location":"Utah","abbreviation":"UTAH"}},
     {"current":3,"team":{"id":"87","location":"Notre Dame","abbreviation":"ND"}},
     {"current":13,"team":{"id":"9","location":"Thirteenth"}}]},
   {"name":"AFCA Coaches Poll","type":"usa","shortHeadline":"2026 AFCA Coaches Poll: Week 14","ranks":[
     {"current":1,"team":{"id":"61","location":"Georgia"}},{"current":4,"team":{"id":"2390","location":"Miami"}}]}]})");
  Rankings ap; NameMap names;
  CHECK(parseAp(d1.as<JsonVariantConst>(), ap, &names));
  CHECK(!strcmp(ap.label, "AP POLL") && !strcmp(ap.week, "WEEK 14") && ap.n == 3);
  CHECK(!strcmp(ap.t[2].name, "Notre Dame") && !strcmp(ap.t[2].id, "87") && ap.t[3].rank == 0);
  CHECK(names.find("2390") && !strcmp(names.find("2390"), "Miami"));       // name only present in the Coaches poll
  int st = 0, wk = 0;
  CHECK(findCfp(d1.as<JsonVariantConst>(), st, wk) && st == 2 && wk == 13);
  JsonDocument d2;  // core CFP shape: team is a $ref
  deserializeJson(d2, R"({"headline":"2026 NCAA Football Rankings - CFP Rankings Week 13","ranks":[
    {"current":1,"team":{"$ref":"http://sports.core.api.espn.com/v2/sports/football/leagues/college-football/seasons/2026/teams/254?lang=en&region=us"}},
    {"current":2,"team":{"$ref":"http://sports.core.api.espn.com/v2/sports/football/leagues/college-football/seasons/2026/teams/87?lang=en&region=us"}},
    {"current":3,"team":{"$ref":"http://sports.core.api.espn.com/v2/sports/football/leagues/college-football/seasons/2026/teams/2390?lang=en&region=us"}},
    {"current":4,"team":{"$ref":"http://sports.core.api.espn.com/v2/sports/football/leagues/college-football/seasons/2026/teams/777?lang=en&region=us"}}]})");
  Rankings cfp;
  CHECK(parseCfp(d2.as<JsonVariantConst>(), names, cfp));
  CHECK(!strcmp(cfp.label, "CFP RANKINGS") && !strcmp(cfp.week, "WEEK 13") && cfp.n == 4);
  CHECK(!strcmp(cfp.t[0].name, "Utah") && !strcmp(cfp.t[1].name, "Notre Dame") && !strcmp(cfp.t[2].name, "Miami"));
  CHECK(!strcmp(cfp.t[3].id, "777") && cfp.t[3].name[0] == 0);            // unknown team -> blank, caller fetches it
  // CFP not published yet -> not available
  deserializeJson(d1, R"({"availableRankings":[{"id":"1","name":"AP Top 25","seasonType":2,"week":"3"}],"rankings":[]})");
  CHECK(!findCfp(d1.as<JsonVariantConst>(), st, wk));

  // ---- picks across regular + postseason lists
  JsonDocument s1, s2; Picks P;
  deserializeJson(s1, R"({"events":[{"id":"a","date":"2026-11-28T17:00Z","competitions":[{"competitors":[],"status":{"type":{"state":"post"}}}]}]})");
  deserializeJson(s2, R"({"events":[{"id":"b","date":"2026-12-19T20:00Z","competitions":[{"competitors":[],"status":{"type":{"state":"pre"}}}]}]})");
  pickAll(s1.as<JsonVariantConst>(), P); pickAll(s2.as<JsonVariantConst>(), P);
  CHECK(!P.live.valid() && !strcmp(P.lastPost.eventId, "a") && !strcmp(P.nextPre.eventId, "b"));

  // ---- off-season preview window + preseason poll detection
  time_t opener = parseIso("2027-09-04T16:00Z");
  CHECK(!inPreviewWindow(opener - 7*86400L - 1, opener));
  CHECK(inPreviewWindow(opener - 7*86400L, opener));
  CHECK(inPreviewWindow(opener - 60, opener));
  CHECK(!inPreviewWindow(opener, opener));
  CHECK(!inPreviewWindow(opener, 0));
  CHECK(isPreseasonHeadline("2027 AP Poll: Preseason"));
  CHECK(isPreseasonHeadline("AP Top 25"));
  CHECK(!isPreseasonHeadline("2026 AP Poll: Week 16"));
  CHECK(!isPreseasonHeadline("2026 AP Poll: Final"));
  JsonDocument apj;
  deserializeJson(apj, R"({"rankings":[{"type":"ap","shortHeadline":"2027 AP Poll: Preseason","ranks":[{"current":1,"team":{"id":"87","location":"Notre Dame"}}]}]})");
  Rankings RP; CHECK(parseAp(apj.as<JsonVariantConst>(), RP) && RP.preseason && !strcmp(RP.week, "PRESEASON"));
  deserializeJson(apj, R"({"rankings":[{"type":"ap","shortHeadline":"2026 AP Poll: Week 15","ranks":[{"current":1,"team":{"id":"87","location":"Notre Dame"}}]}]})");
  CHECK(parseAp(apj.as<JsonVariantConst>(), RP) && !RP.preseason && !strcmp(RP.week, "WEEK 15"));
  // empty next-season schedule -> no game
  deserializeJson(s1, R"({"events":[]})"); Picks N; pickAll(s1.as<JsonVariantConst>(), N); CHECK(!N.nextPre.valid());

  // ---- team news: specific stories first, roundups only backfill (shapes from the real 2026-12-26 feed)
  {
    std::string big = "[";
    for (int i = 1; i <= 50; i++) { big += "{\"type\":\"team\",\"teamId\":" + std::to_string(100 + i) + "}"; big += ","; }
    big += "{\"type\":\"team\",\"teamId\":87}]";
    std::string js = std::string("{\"articles\":[")
      + "{\"headline\":\"2026 CFP, bowl game picks: We predicted every game\",\"description\":\"Roundup.\",\"published\":\"2026-12-26T14:00:00Z\",\"categories\":" + big + "},"
      + "{\"headline\":\"Betting lines for the CFP quarterfinals: Georgia, Notre Dame overwhelming favorites\",\"description\":\"Odds \\u2014 and a \\u201cquote\\u201d.\",\"published\":\"2026-12-25T10:00:00Z\",\"categories\":[{\"type\":\"league\"},{\"type\":\"team\",\"teamId\":87},{\"type\":\"team\",\"teamId\":61},{\"type\":\"team\",\"teamId\":251}]},"
      + "{\"headline\":\"Utah story\",\"description\":\"x\",\"published\":\"2026-12-26T10:00:00Z\",\"categories\":[{\"type\":\"team\",\"teamId\":254}]},"
      + "{\"headline\":\"Old generic\",\"description\":\"x\",\"published\":\"2026-11-01T10:00:00Z\",\"categories\":" + big + "},"
      + "{\"headline\":\"Notre Dame offense preview\",\"description\":\"Notre Dame\",\"published\":\"2026-12-20T10:00:00Z\",\"categories\":" + big + "}"
      + "]}";
    JsonDocument nj; deserializeJson(nj, js);
    News N; time_t now = parseIso("2026-12-26T18:00Z");
    CHECK(parseNews(nj.as<JsonVariantConst>(), "87", "Notre Dame", now, N));
    CHECK(N.n == 3 && N.specific == 2);                                  // Utah story (not tagged) and old generic dropped
    CHECK(strstr(N.it[0].headline, "Betting lines") && N.it[0].specific);  // newest specific first (12/25 beats 12/20)
    CHECK(strstr(N.it[1].headline, "offense preview") && N.it[1].specific); // name in headline rescues a 51-team tag
    CHECK(strstr(N.it[2].headline, "bowl game picks") && !N.it[2].specific);
    CHECK(!strcmp(N.it[0].summary, "Odds - and a \"quote\"."));
    CHECK(!parseNews(nj.as<JsonVariantConst>(), "999", "Nowhere", now, N));
    char age[16]; fmtAge(now - 7200, now, age, sizeof age); CHECK(!strcmp(age, "2h"));
    CHECK(containsWord("Georgia Tech wins", "Georgia") && !containsWord("Georgian tea", "Georgia"));
    char cl[32]; asciiClean("Caf\xC3\xA9 \xE2\x80\x9CX\xE2\x80\x9D  \xF0\x9F\x8F\x88 ok", cl, sizeof cl); CHECK(!strcmp(cl, "Cafe \"X\" ok"));
  }

  // ---- real feed shapes (2026-12-30): HeadlineNews first; a baseball feature tagged ND must never show
  {
    const char* js = "{\"articles\":["
      "{\"type\":\"Story\",\"headline\":\"The cities in which I've loved you\",\"description\":\"UFOs, Touchdown Jesus and ghosts in the outfield.\",\"published\":\"2026-12-30T22:29:22Z\","
        "\"categories\":[{\"type\":\"league\",\"leagueId\":10},{\"type\":\"league\",\"leagueId\":23},{\"type\":\"team\",\"teamId\":87},{\"type\":\"team\",\"teamId\":275}]},"
      "{\"type\":\"Story\",\"headline\":\"What Notre Dame is doing to counteract the playoff layoff\",\"description\":\"Coaches offer advice.\",\"published\":\"2026-12-28T12:55:24Z\","
        "\"categories\":[{\"type\":\"league\",\"leagueId\":23},{\"type\":\"team\",\"teamId\":87}]},"
      "{\"type\":\"HeadlineNews\",\"headline\":\"Sources: Kentucky QB expected to enter portal\",\"description\":\"Kentucky QB is expected to enter the portal.\",\"published\":\"2026-12-30T18:39:17Z\","
        "\"categories\":[{\"type\":\"league\",\"leagueId\":23},{\"type\":\"team\",\"teamId\":96},{\"type\":\"team\",\"teamId\":87}]},"
      "{\"type\":\"HeadlineNews\",\"headline\":\"Backup WR available for CFP\",\"description\":\"x\",\"published\":\"2026-12-30T16:15:09Z\","
        "\"categories\":[{\"type\":\"league\",\"leagueId\":23},{\"type\":\"team\",\"teamId\":87}]},"
      "{\"type\":\"Story\",\"headline\":\"2026 CFP, bowl game picks\",\"description\":\"Roundup.\",\"published\":\"2026-12-30T23:51:55Z\",\"categories\":[{\"type\":\"league\",\"leagueId\":23},{\"type\":\"team\",\"teamId\":87}]}"
      "]}";
    JsonDocument nj; deserializeJson(nj, js);
    News N; const time_t now = parseIso("2026-12-31T00:30Z");
    CHECK(parseNews(nj.as<JsonVariantConst>(), "87", "Notre Dame", now, N));
    CHECK(N.n == 3 && N.specific == 3);
    CHECK(strstr(N.it[0].headline, "Kentucky") && N.it[0].tier == 0);            // newest HeadlineNews first
    CHECK(strstr(N.it[1].headline, "Backup WR") && N.it[1].tier == 0);
    CHECK(strstr(N.it[2].headline, "playoff layoff") && N.it[2].tier == 1);      // then a Story that names the team
    for (int i = 0; i < N.n; i++) CHECK(!strstr(N.it[i].headline, "cities"));    // MLB-tagged feature: never shown
    CHECK(!strstr(N.it[2].headline, "bowl game picks"));
  }

  printf(fails ? "%d FAILED\n" : "extra tests passed\n", fails);
  return fails;
}
