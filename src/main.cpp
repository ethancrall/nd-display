// NCAA football display (Notre Dame by default; any team via the settings page) - live game if one is on, otherwise the next game.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include <FastLED.h>
#include <lwip/dns.h>
#include "netfix.h"
#include "config.h"
#include "logbuf.h"
#include "espn.h"
#include "espn_core.h"
#include "ui.h"
#include "audio.h"
#include "updater.h"
#include "webui.h"

// The default 8 KB loop-task stack is too small for TLS + JSON parsing together (crashed in a TLS handshake).
#ifdef SET_LOOP_TASK_STACK_SIZE
SET_LOOP_TASK_STACK_SIZE(24 * 1024);
#endif

#define LED_PIN 45
static CRGB leds[LED_MAX];

// Colour/brightness/length come from the settings (web UI). Only the first cfg.ledCount LEDs are lit.
// Normal look: cfg.ledGroup LEDs primary, cfg.ledGroup LEDs secondary, repeating (3 by default, 1 = every other LED). On a score the whole strip flashes primary / secondary,
// 1 second each, for 10 seconds, then goes back to the normal look.
static const uint32_t CELEBRATE_MS = 10000, CELEBRATE_STEP_MS = 1000;
static volatile bool celebrating = false; static volatile uint32_t celebrateAt = 0;

static SemaphoreHandle_t ledMu = nullptr;        // the strip is driven from its own task, and from the web task on a settings change
static void renderLeds() {
  if (ledMu) xSemaphoreTake(ledMu, portMAX_DELAY);
  FastLED.setBrightness(cfg.ledOn ? cfg.ledBright : 0);
  const CRGB a(cfg.ledR, cfg.ledG, cfg.ledB), b(cfg.ledR2, cfg.ledG2, cfg.ledB2);
  fill_solid(leds, LED_MAX, CRGB::Black);
  if (celebrating) fill_solid(leds, cfg.ledCount, ((millis() - celebrateAt) / CELEBRATE_STEP_MS) % 2 ? b : a);
  else {
    const int grp = cfg.ledGroup < 1 ? 1 : cfg.ledGroup;
    for (int i = 0; i < cfg.ledCount && i < LED_MAX; i++) leds[i] = ((i / grp) % 2 == 0) ? a : b;
  }
  FastLED.show();
  if (ledMu) xSemaphoreGive(ledMu);
}
static void applyLeds() { renderLeds(); }

static void celebrate() {                        // called when the team scores (restarts if it scores again)
  if (!cfg.ledOn) return;                        // strip switched off in the settings: stay dark
  celebrating = true; celebrateAt = millis(); renderLeds();
}

static void ledTick() {                          // every loop(): move to the next colour / back to the pattern
  static int lastStep = -2;
  int step = -1;
  if (celebrating) {
    const uint32_t el = millis() - celebrateAt;
    if (el >= CELEBRATE_MS) celebrating = false; else step = (int)(el / CELEBRATE_STEP_MS);
  }
  if (step != lastStep) { lastStep = step; renderLeds(); }
}
// The colours must keep changing while loop() is busy downloading (a live refresh can take 10+ seconds), so ledTick() runs
// in its own task instead of inside loop().
static void ledTask(void*) { for (;;) { if (webui::celebrateReq) { webui::celebrateReq = false; celebrate(); } ledTick(); vTaskDelay(pdMS_TO_TICKS(50)); } }

// Hang guard. If loop() stops running for 3 minutes (a deadlock leaves the screen stuck on one colour with no crash log), note where it
// was and restart. The next boot's ntfy message says where it hung, so the cause can be found remotely.
static const char* volatile g_stage = "boot";
static volatile uint32_t g_beat = 0;
#define STAGE(name) (g_stage = (name))
static void hangGuard(void*) {
  uint32_t lastBeat = g_beat, since = millis(), dispSince = millis();
  const char* lastDisp = g_dispStage;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(2000));
    if (g_beat != lastBeat) { lastBeat = g_beat; since = millis(); }
    if (g_dispStage != lastDisp) { lastDisp = g_dispStage; dispSince = millis(); }
    // loop() frozen for 3 min, or a screen update stuck at the same step for 20 s (a normal one takes well under a second)
    const bool stuck = millis() - since > 180000UL;
    const bool wedged = g_dispWedged || (strcmp(g_dispStage, "idle") != 0 && millis() - dispSince > 20000UL);
    if (stuck || wedged) {
      char note[80]; snprintf(note, sizeof note, "%s%s | %s", wedged ? "display lock: " : "", g_stage, g_dispStage);
      Preferences p; if (p.begin("nd", false)) { p.putString("hang", note); p.end(); }
      ESP.restart();
    }
  }
}

static const char* BASE = "https://site.api.espn.com/apis/site/v2/sports/football/college-football";
static espn::GameState cur;
static uint32_t lastPoll = 0, lastFetchOk = 0;

// GET -> stream-parse into doc, keeping ONLY the fields in `filter`. ESPN responses are huge
// (schedule ~570 KB, scoreboard ~400-880 KB), so never parse them whole on the ESP32.
// HTTP/1.0 mode avoids chunked encoding so the raw stream is plain JSON.
static char errBuf[64] = "";     // last request error, shown on screen
static bool fetchFailed = false;
static uint32_t lastGoodFetch = 0;             // millis() of the last successful schedule fetch (self-heal restart)

// Reads an HTTP body until the server closes the connection, into a growing PSRAM buffer.
// Gives up after 30 s total or 8 s with no new data. Caller frees the buffer.
static uint8_t* readBody(WiFiClient* s, HTTPClient& http, size_t& outLen) {
  const size_t MAXB = 2000000;
  size_t cap = 262144, len = 0;
  uint8_t* buf = (uint8_t*)ps_malloc(cap);
  outLen = 0;
  if (!buf || !s) { free(buf); return nullptr; }
  uint32_t start = millis(), lastData = start;
  while ((http.connected() || s->available()) && millis() - start < 30000 && millis() - lastData < 8000) {
    int avail = s->available();
    if (avail <= 0) { delay(5); continue; }
    if (len + avail > cap) {
      size_t ncap = cap; while (ncap < len + avail) ncap *= 2;
      if (ncap > MAXB) break;
      uint8_t* nb = (uint8_t*)ps_realloc(buf, ncap);
      if (!nb) break;
      buf = nb; cap = ncap;
    }
    int r = s->readBytes(buf + len, avail);
    if (r > 0) { len += r; lastData = millis(); }
  }
  outLen = len;
  return buf;
}

static bool getJson(const char* url, JsonDocument& doc, const JsonDocument& filter) {
  NetBusy netBusy;                               // slideshow pauses while we download
  uint32_t t0 = millis();
  WiFiClientSecure c; c.setInsecure();
  dnsWarm(url);                                  // first lookup often fails here; retry until it resolves
  HTTPClient http; http.useHTTP10(true); http.begin(c, url); http.setTimeout(10000);
  int code = http.GET();
  if (code == -1) {                              // could not connect: resolve again and retry once
    http.end(); dnsWarm(url);
    http.useHTTP10(true); http.begin(c, url); http.setTimeout(10000);
    code = http.GET();
  }
  bool ok = false;
  nlogf("[http] %s\n[http]   -> code %d, content-length %d, heap %u, psram %u\n", url, code, http.getSize(),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  if (code == 200) {
    // Read the whole body into PSRAM first: parsing straight off the TLS stream hit "IncompleteInput"
    // (a momentary gap in the stream is read as end-of-input). ~570 KB fits easily in 8 MB PSRAM.
    size_t len = 0;
    uint8_t* body = readBody(http.getStreamPtr(), http, len);
    nlogf("[http]   read %u bytes in %u ms%s\n", (unsigned)len, (unsigned)(millis() - t0),
                  (len && body && body[len - 1] != '}' && body[len - 1] != '\n') ? "  (looks TRUNCATED)" : "");
    DeserializationError e = body ? deserializeJson(doc, (const char*)body, len, DeserializationOption::Filter(filter),
                                                    // ESPN nests logos 11+ levels deep; default limit 10 gives "TooDeep"
                                                    DeserializationOption::NestingLimit(40))
                                  : DeserializationError::NoMemory;
    if (body) free(body);
    ok = !e;
    if (e) { snprintf(errBuf, sizeof errBuf, "JSON %s", e.c_str()); nlogf("[http]   JSON ERROR: %s\n", e.c_str()); }
    else nlogf("[http]   parsed ok in %u ms, filtered json %u bytes\n", (unsigned)(millis() - t0), (unsigned)measureJson(doc));
  } else {
    snprintf(errBuf, sizeof errBuf, "HTTP %d %s", code, code < 0 ? HTTPClient::errorToString(code).c_str() : "");
  }
  http.end();
  return ok;
}

// Keeps just what espn::parseEvent reads (same shape as ESPN's, so the parser is unchanged).
static void buildFilter(JsonDocument& f) {
  JsonObject c = f["events"][0]["competitions"][0].to<JsonObject>();
  f["events"][0]["id"] = true;
  f["events"][0]["date"] = true;
  f["events"][0]["status"] = true;
  c["status"]["period"] = true;
  c["status"]["displayClock"] = true;
  c["status"]["type"]["state"] = true;
  c["status"]["type"]["shortDetail"] = true;
  c["competitors"][0]["homeAway"] = true;
  c["competitors"][0]["score"] = true;
  c["competitors"][0]["team"]["id"] = true;
  c["competitors"][0]["team"]["abbreviation"] = true;
  c["situation"] = true;
}

// "SAT, OCT 17" and "3:30 PM" in the device's local time zone.
static void whenParts(const espn::GameState& g, char* dateOut, size_t dn, char* timeOut, size_t tn) {
  struct tm lt; localtime_r(&g.start, &lt);
  char wd[8], mo[8], t[12];
  strftime(wd, sizeof wd, "%a", &lt); strftime(mo, sizeof mo, "%b", &lt); strftime(t, sizeof t, "%I:%M %p", &lt);
  snprintf(dateOut, dn, "%s, %s %d", wd, mo, lt.tm_mday);
  for (char* p = dateOut; *p; p++) *p = toupper((unsigned char)*p);
  snprintf(timeOut, tn, "%s", t[0] == '0' ? t + 1 : t);
}

static const char* CORE = "https://sports.core.api.espn.com/v2/sports/football/leagues/college-football";

// ---------------------------------------------------------------- state
// What the screen is doing:
//   Live      a game is in progress                       (polled every 15 s)
//   Final     a game just ended: show the score until the later of end-of-day / 3 h after it ended
//   Rotate    season on, next game known: NEXT GAME (12 s) <-> RANKINGS (15 s)
//   RankOnly  season on, no game scheduled: rankings only
//   Countdown season over: days until the next kickoff
enum class Mode : uint8_t { None, Live, Final, Rotate, RankOnly, Countdown };
static Mode mode = Mode::None;
static espn::GameState nextGame;
static espn::Rankings ranks; static bool haveRanks = false; static uint32_t ranksAt = 0;
static uint8_t rotSlot = 0; static uint32_t rotAt = 0;           // rotation slot: 0 next game, 1 rankings, 2 news
static espn::News news; static bool haveNews = false; static uint32_t newsAt = 0; static bool newsDue = true;
static bool forceRefresh = false; static time_t finalUntil = 0;
static char finishEvent[16] = ""; static time_t finishTime = 0;
static time_t postEnd = 0; static int postEndYear = 0;
// Off-season: the selected team's first game of the coming season (checked once a day) and whether the AP preseason poll is up.
static espn::GameState teamFirst; static long teamCheckedDay = -1; static bool previewPollFresh = false;
static const uint32_t NEWS_TTL_MS = 45UL * 60UL * 1000UL;        // news is re-downloaded every 45 min (and once at boot)
static const uint32_t NEWS_RETRY_MS = 5UL * 60UL * 1000UL;       // ...or after 5 min when a download failed
static const uint32_t RANKS_TTL_MS = 6UL * 3600UL * 1000UL;   // rotation timings: cfg.nextSecs / cfg.rankSecs

// ~4 tiny requests (<1 KB each): status, situation, and each team's score.
static void refreshLive(espn::GameState& g) {
  JsonDocument all;  // no filter needed, payloads are tiny
  JsonDocument keepAll; keepAll.set(true);
  char url[200];
  snprintf(url, sizeof url, "%s/events/%s/competitions/%s/status", CORE, g.eventId, g.eventId);
  if (getJson(url, all, keepAll)) espn::applyCoreStatus(all.as<JsonVariantConst>(), g);
  all.clear();
  snprintf(url, sizeof url, "%s/events/%s/competitions/%s/situation", CORE, g.eventId, g.eventId);
  if (getJson(url, all, keepAll)) espn::applyCoreSituation(all.as<JsonVariantConst>(), g);
  espn::Team* ts[2] = {&g.home, &g.away};
  for (auto* t : ts) {
    all.clear();
    snprintf(url, sizeof url, "%s/events/%s/competitions/%s/competitors/%s/score", CORE, g.eventId, g.eventId, t->id);
    int sc; if (getJson(url, all, keepAll) && espn::parseCoreScore(all.as<JsonVariantConst>(), sc)) t->score = sc;
  }
}

static bool fetchSchedule(const char* suffix, espn::Picks& P, const JsonDocument& filter) {
  JsonDocument doc; char url[160];
  snprintf(url, sizeof url, "%s/teams/%s/schedule%s", BASE, cfg.teamId, suffix);
  if (!getJson(url, doc, filter)) return false;
  espn::pickAll(doc.as<JsonVariantConst>(), P);
  return true;
}

// When did this (finished) game end? Last play's wall-clock time, else kickoff + 3 h. Cached per game.
static time_t finishTimeFor(const espn::GameState& g) {
  if (!strcmp(finishEvent, g.eventId) && finishTime) return finishTime;
  JsonDocument keep; keep.set(true);
  JsonDocument sit; char url[220]; time_t t = 0;
  snprintf(url, sizeof url, "%s/events/%s/competitions/%s/situation", CORE, g.eventId, g.eventId);
  if (getJson(url, sit, keep)) {
    const char* ref = sit["lastPlay"]["$ref"] | (const char*)nullptr;
    if (ref) {
      if (espn::startsWith(ref, "http://")) snprintf(url, sizeof url, "https://%s", ref + 7);
      else snprintf(url, sizeof url, "%s", ref);
      JsonDocument wf; wf["wallclock"] = true;
      JsonDocument play;
      if (getJson(url, play, wf)) t = espn::parseIso(play["wallclock"] | (const char*)nullptr);
    }
  }
  if (t) { espn::copy(finishEvent, sizeof finishEvent, g.eventId); finishTime = t; return t; }
  nlogln("[final] no last-play time; using kickoff + 3 h");
  return espn::gameEndTime(nullptr, g.start);      // not cached, so the next poll retries
}

static bool fetchTeamName(const char* id, char* out, size_t n) {
  JsonDocument f; f["team"]["location"] = true;
  JsonDocument d; char url[120];
  snprintf(url, sizeof url, "%s/teams/%s", BASE, id);
  if (!getJson(url, d, f)) return false;
  espn::copy(out, n, d["team"]["location"] | "");
  return out[0] != 0;
}

// CFP poll when ESPN has published it this season, otherwise the AP poll.
static bool fetchRankings(bool apOnly = false) {
  JsonDocument f;
  f["latestSeason"]["year"] = true;
  for (const char* k : {"id", "name", "seasonType", "week"}) f["availableRankings"][0][k] = true;
  for (const char* k : {"name", "type", "headline", "shortHeadline"}) f["rankings"][0][k] = true;
  f["rankings"][0]["ranks"][0]["current"] = true;
  for (const char* k : {"id", "location", "abbreviation"}) f["rankings"][0]["ranks"][0]["team"][k] = true;
  JsonDocument d; char url[200];
  snprintf(url, sizeof url, "%s/rankings", BASE);
  if (!getJson(url, d, f)) return false;
  static espn::NameMap names; names = espn::NameMap();   // ~2.6 KB: static, not on the (TLS-hungry) task stack
  espn::Rankings R;
  if (!espn::parseAp(d.as<JsonVariantConst>(), R, &names)) { snprintf(errBuf, sizeof errBuf, "no AP poll"); return false; }
  int st = 0, wk = 0;
  int year = d["latestSeason"]["year"] | 0;
  if (!apOnly && year && espn::findCfp(d.as<JsonVariantConst>(), st, wk)) {
    snprintf(url, sizeof url, "%s/seasons/%d/types/%d/weeks/%d/rankings/21", CORE, year, st, wk);
    JsonDocument cf; cf["headline"] = true; cf["ranks"][0]["current"] = true; cf["ranks"][0]["team"]["$ref"] = true;
    JsonDocument c; espn::Rankings C;
    if (getJson(url, c, cf) && espn::parseCfp(c.as<JsonVariantConst>(), names, C)) {
      for (auto& t : C.t)   // CFP lists team ids only; names come from the AP/Coaches lists, else one small lookup
        if (t.rank && !t.name[0] && !fetchTeamName(t.id, t.name, sizeof t.name)) espn::copy(t.name, sizeof t.name, t.id);
      R = C;
    } else nlogln("[rankings] CFP fetch failed, using AP");
  }
  ranks = R; haveRanks = true; ranksAt = millis();
  nlogf("[rankings] %s %s, %d teams\n", ranks.label, ranks.week, ranks.n);
  return true;
}

// Team news from ESPN's news feed. getJson() holds NetBusy, so the loading slideshow is paused while this downloads;
// the caller (newsTick) never calls it while a countdown photo is on screen. The filter keeps only what the screen needs.
static bool fetchNews() {
  JsonDocument filter, doc; char url[160];
  filter["articles"][0]["headline"] = true;
  filter["articles"][0]["description"] = true;
  filter["articles"][0]["published"] = true;
  filter["articles"][0]["type"] = true;
  filter["articles"][0]["categories"][0]["teamId"] = true;
  filter["articles"][0]["categories"][0]["leagueId"] = true;
  snprintf(url, sizeof url, "%s/news?team=%s&limit=12", BASE, cfg.teamId);
  if (!getJson(url, doc, filter)) return false;
  const char* tn = teamNameFromId(cfg.teamId);
  espn::News N;
  haveNews = espn::parseNews(doc.as<JsonVariantConst>(), cfg.teamId, tn, time(nullptr), N);
  if (haveNews) news = N;
  nlogf("[news] %d stories (%d team-specific)\n", haveNews ? N.n : 0, N.specific);
  return true;
}

// ESPN's postseason end date (e.g. 2027-01-28) for the season that began in `seasonYear`.
static time_t seasonPostEnd(int seasonYear) {
  if (postEnd && postEndYear == seasonYear) return postEnd;
  JsonDocument keep; keep.set(true);
  JsonDocument d; char url[120];
  snprintf(url, sizeof url, "%s/seasons/%d", CORE, seasonYear);
  if (getJson(url, d, keep)) {
    time_t t = espn::parsePostseasonEnd(d.as<JsonVariantConst>());
    if (t) { postEnd = t; postEndYear = seasonYear; }
  }
  return (postEnd && postEndYear == seasonYear) ? postEnd : 0;
}

// Ongoing from the Week 0 kickoff day through the end of ESPN's postseason (see espn::seasonOngoing).
static bool seasonIsOngoing(time_t now) {
  struct tm lt; localtime_r(&now, &lt);
  const int Y = lt.tm_year + 1900, M = lt.tm_mon + 1;
  const long today = espn::daysFromCivil(Y, M, lt.tm_mday);
  const time_t pe = (M <= 2) ? seasonPostEnd(Y - 1) : 0;   // Jan-Feb: the season that began last year
  return espn::seasonOngoing(M, today, Y, now, pe);
}

// Plays the sound when the selected team's score goes up. The first look at a game (including after a reboot in mid-game) only
// remembers the score; a score that goes down (a review) is remembered too, silently.
static char scoreEvent[16] = ""; static int lastTeamScore = -1;
static void checkScore(const espn::GameState& g) {
  const espn::Team* t = !strcmp(g.home.id, cfg.teamId) ? &g.home : !strcmp(g.away.id, cfg.teamId) ? &g.away : nullptr;
  if (!t || t->score < 0) return;
  if (strcmp(scoreEvent, g.eventId)) { strncpy(scoreEvent, g.eventId, sizeof scoreEvent - 1); lastTeamScore = t->score; return; }
  // A touchdown is celebrated when its 6 points arrive. The extra point right after it (+1; nothing else scores exactly one point)
  // is remembered silently so the song and lights don't play twice. When ESPN posts the touchdown and the kick together (+7) it
  // is one celebration, and a two-point try (+2) still gets its own.
  if (t->score - lastTeamScore >= 2) {
    celebrate();
    const bool started = audio::play();
    nlogf("[score] %s %d -> %d: %s\n", t->abbr, lastTeamScore, t->score, started ? "playing the sound" : "sound already playing");
  }
  lastTeamScore = t->score;
}

// ---- Broadcast delay. A TV or streaming broadcast runs several seconds behind ESPN's data, so a live result (score, lights, song)
// is queued when it is fetched and shown cfg.delaySecs later. snapTick() applies the queue from loop().
struct Snap { uint32_t at; bool final; espn::GameState g; };
static const int SNAPS = 8;                      // 60 s of delay at one poll per 15 s needs 5; the oldest is dropped when full
static Snap snaps[SNAPS]; static int snapHead = 0, snapN = 0;
static void snapClear() { snapN = 0; }
static void snapPush(const espn::GameState& g, bool fin) {
  if (snapN > 0) { const Snap& l = snaps[(snapHead + snapN - 1) % SNAPS]; if (l.final && fin && !strcmp(l.g.eventId, g.eventId)) return; }
  if (snapN == SNAPS) { snapHead = (snapHead + 1) % SNAPS; snapN--; }
  snaps[(snapHead + snapN) % SNAPS] = Snap{millis(), fin, g}; snapN++;
}
static void render();
static void snapTick() {
  bool changed = false;
  while (snapN > 0 && (int32_t)(millis() - snaps[snapHead].at) >= (int32_t)(cfg.delaySecs * 1000UL)) {
    const Snap& s = snaps[snapHead];
    cur = s.g; checkScore(cur); mode = s.final ? Mode::Final : Mode::Live;
    snapHead = (snapHead + 1) % SNAPS; snapN--; changed = true;
  }
  if (changed) render();
}

static void refresh() {
  const time_t now = time(nullptr);
  JsonDocument filter; buildFilter(filter);
  espn::Picks P;
  if (!fetchSchedule("", P, filter)) { fetchFailed = true; nlogf("[refresh] schedule fetch FAILED: %s\n", errBuf); return; }
  fetchFailed = false; lastGoodFetch = millis();
  if (!P.live.valid()) fetchSchedule("?seasontype=3", P, filter);   // postseason list (failure is fine)
  nlogf("[refresh] live=%d next=%s last=%s\n", (int)P.live.valid(), P.nextPre.eventId, P.lastPost.eventId);

  if (P.live.valid()) {
    refreshLive(P.live);
    if (mode != Mode::Live || cfg.delaySecs == 0) { snapClear(); cur = P.live; checkScore(cur); mode = Mode::Live; }   // first look: no delay
    else snapPush(P.live, false);                // already showing the game: hold this update back
    return;
  }

  if (P.lastPost.valid()) {
    const time_t end = finishTimeFor(P.lastPost);
    finalUntil = espn::finalShowUntil(end);
    nlogf("[refresh] last final %s@%s ended %ld; showing until %ld (now %ld)\n",
                  P.lastPost.away.abbr, P.lastPost.home.abbr, (long)end, (long)finalUntil, (long)now);
    if (now < finalUntil) {
      if (mode == Mode::Live && cfg.delaySecs > 0) { snapPush(P.lastPost, true); return; }   // the last play is delayed like the rest
      snapClear(); cur = P.lastPost; checkScore(cur); mode = Mode::Final; return;
    }
  }
  snapClear();

  nextGame = P.nextPre;
  const bool ongoing = seasonIsOngoing(now);
  if (ongoing) { teamFirst = espn::GameState(); teamCheckedDay = -1; previewPollFresh = false; }
  if (ongoing) {
    if (!haveRanks || millis() - ranksAt > RANKS_TTL_MS) {
      if (!haveRanks) drawMessage("Loading rankings...");   // first load only; a periodic reload keeps the current screen up
      if (fetchRankings()) { for (auto& t : ranks.t) if (t.rank) logos_get(t.id, 36); }   // warm the logo cache
      else nlogf("[refresh] rankings fetch failed: %s\n", errBuf);
    }
    mode = nextGame.valid() ? Mode::Rotate : Mode::RankOnly;
  } else {
    // Off-season. Once a day, look for the team's first game of the coming season (this calendar year's schedule).
    struct tm lt; localtime_r(&now, &lt);
    const long today = espn::daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    if (teamCheckedDay != today) {
      char suffix[24]; snprintf(suffix, sizeof suffix, "?season=%d", lt.tm_year + 1900);
      espn::Picks N;
      if (fetchSchedule(suffix, N, filter)) {
        teamCheckedDay = today;                       // a failed request is retried on the next refresh
        teamFirst = N.nextPre;                        // invalid (no game) when ESPN has not posted one yet
        previewPollFresh = false;
        nlogf("[offseason] first game of %d: %s (start %ld)\n", lt.tm_year + 1900,
                      teamFirst.valid() ? teamFirst.eventId : "not posted", (long)teamFirst.start);
      } else nlogf("[offseason] next-season check failed: %s\n", errBuf);
    }
    if (espn::inPreviewWindow(now, teamFirst.start)) {
      // Last week before kickoff: NEXT GAME <-> AP preseason poll (when ESPN has published it).
      if (!previewPollFresh) {
        if (splash::active) drawMessage("Loading rankings...");   // otherwise keep showing the current screen
        haveRanks = false;
        if (fetchRankings(true) && ranks.preseason) { haveRanks = true; for (auto& t : ranks.t) if (t.rank) logos_get(t.id, 36); }
        else nlogln("[offseason] no AP preseason poll yet; showing the game only");
        previewPollFresh = haveRanks;               // otherwise retried on the next refresh (10 min)
      }
      nextGame = teamFirst;
      mode = Mode::Rotate;
    } else {
      mode = Mode::Countdown;
    }
  }
}

static void showCountdown() {
  const time_t now = time(nullptr);
  struct tm lt; localtime_r(&now, &lt);
  int Y = lt.tm_year + 1900;
  const long today = espn::daysFromCivil(Y, lt.tm_mon + 1, lt.tm_mday);
  long kick = espn::week0Saturday(Y);
  if (kick < today) { Y++; kick = espn::week0Saturday(Y); }
  if (teamFirst.valid() && teamFirst.start > now) {      // the team's posted opener beats the Labor Day estimate
    struct tm gt; localtime_r(&teamFirst.start, &gt);
    Y = gt.tm_year + 1900; kick = espn::daysFromCivil(Y, gt.tm_mon + 1, gt.tm_mday);
  }
  char label[20], date[24];
  snprintf(label, sizeof label, "%d SEASON", Y);
  espn::fmtCivil(kick, date, sizeof date);
  drawCountdown(kick - today, label, date);
}

// What the web page's Status box shows.
static const char* modeName() {
  switch (mode) {
    case Mode::Live: return "Live game";   case Mode::Final: return "Final score";
    case Mode::Rotate: return haveNews ? "Next game, rankings, news" : "Next game + rankings";
    case Mode::RankOnly: return haveNews ? "Rankings + news" : "Rankings";
    case Mode::Countdown: return "Countdown";  default: return "Starting";
  }
}
static void publishStatus() {
  auto& s = webui::status;
  snprintf(s.mode, sizeof s.mode, "%s", modeName());
  s.game[0] = 0;
  if (mode == Mode::Live || mode == Mode::Final)
    snprintf(s.game, sizeof s.game, "%s %d - %s %d  (%s)", cur.away.abbr, cur.away.score, cur.home.abbr, cur.home.score,
             mode == Mode::Final ? "final" : cur.detail[0] ? cur.detail : "in progress");
  else if (nextGame.valid()) snprintf(s.game, sizeof s.game, "Next: %s @ %s", nextGame.away.abbr, nextGame.home.abbr);
  snprintf(s.ranks, sizeof s.ranks, "%s", haveRanks ? ranks.label : "-");
  if (haveRanks && ranks.week[0]) { size_t n = strlen(s.ranks); snprintf(s.ranks + n, sizeof s.ranks - n, " %s", ranks.week); }
  snprintf(s.error, sizeof s.error, "%s", fetchFailed ? errBuf : "");
  s.updated = time(nullptr);
}

// Offseason countdown rotation: every photo for 5 s (new random order each round), then the countdown for 10 s.
static int cdOrder[32]; static int cdM = 0, cdPos = -1;   // cdPos: -1 = not started, 0..cdM-1 = photo, cdM = countdown
static uint32_t cdAt = 0;
static const uint32_t CD_SHOW_MS = 10000UL;

// Rotation slots (Rotate / RankOnly modes): 0 next game, 1 rankings, 2 news. A slot is used only when it has something to show.
static bool slotOk(int sl) {
  switch (sl) { case 0: return mode == Mode::Rotate && nextGame.valid(); case 1: return haveRanks; default: return haveNews; }
}
static int effSlot() {                           // the current slot, or the first one that has content
  if (slotOk(rotSlot)) return rotSlot;
  for (int k = 0; k < 3; k++) if (slotOk(k)) return k;
  return -1;
}

static void render() {
  splash::stop();                                // first real screen: end the loading slideshow
  char dstr[24], tstr[16];
  if (fetchFailed && mode == Mode::None) { drawMessage("Can't reach ESPN", errBuf); return; }
  switch (mode) {
    case Mode::Live:  drawLive(cur); break;
    case Mode::Final: drawFinal(cur); break;
    case Mode::Rotate:
    case Mode::RankOnly:
      switch (effSlot()) {
        case 0: whenParts(nextGame, dstr, sizeof dstr, tstr, sizeof tstr); drawUpcoming(nextGame, dstr, tstr); break;
        case 1: drawTop10(ranks); break;
        case 2: drawNews(news, teamNameFromId(cfg.teamId), time(nullptr)); break;
        default: drawMessage("Rankings unavailable", errBuf);
      }
      break;
    case Mode::Countdown:
      if (cdPos >= 0 && cdPos < cdM) break;       // a photo is up: do not interrupt it, the countdown comes round again
      if (cdPos == cdM + 1 && haveNews) { drawNews(news, teamNameFromId(cfg.teamId), time(nullptr)); break; }
      showCountdown(); break;
    default: drawMessage("Loading...");
  }
  publishStatus();
}

static void cdShuffle() {
  cdM = SPLASH_COUNT < 32 ? SPLASH_COUNT : 32;
  for (int i = 0; i < cdM; i++) cdOrder[i] = i;
  for (int i = cdM - 1; i > 0; i--) { int j = esp_random() % (i + 1); int t = cdOrder[i]; cdOrder[i] = cdOrder[j]; cdOrder[j] = t; }
}

static void countdownTick() {
  if (mode != Mode::Countdown) { cdPos = -1; return; }
  if (cdPos < 0) { cdShuffle(); cdPos = cdM; cdAt = millis(); return; }   // render() just drew the countdown: it stays 10 s first
  if (cdPos == cdM + 1 && !haveNews) { cdPos = cdM + 2; cdAt = 0; }       // news vanished (team change): move on
  const uint32_t hold = cdPos < cdM ? splash::PHOTO_MS : cdPos == cdM ? CD_SHOW_MS : cfg.newsSecs * 1000UL;
  if (millis() - cdAt < hold) return;
  cdAt = millis();
  ++cdPos;                                            // order: countdown -> news -> photos (shuffled) -> countdown ...
  if (cdPos == cdM + 1 && !haveNews) cdPos++;         // no news: skip it
  if (cdPos > cdM + 1 || (cdPos == 0 && cdM == 0)) { cdShuffle(); cdPos = 0; }
  if (cdM == 0 && cdPos == 0) cdPos = cdM;           // no photos: straight back to the countdown
  if (cdPos < cdM) splash::showPhoto(cdOrder[cdPos]);
  else if (cdPos == cdM) showCountdown();
  else drawNews(news, teamNameFromId(cfg.teamId), time(nullptr));
}

// Downloads the team news at boot and then every 45 minutes (5 min after a failed try). Only while a rotating / countdown
// mode is up: never during a live game or a final-score screen, and never while a countdown photo is on screen.
static bool clockOk();
static void newsTick() {
  if (!clockOk() || mode == Mode::None || mode == Mode::Live || mode == Mode::Final) return;
  if (mode == Mode::Countdown && cdPos >= 0 && cdPos < cdM) return;
  if (!newsDue && millis() - newsAt < NEWS_TTL_MS) return;
  if (newsDue && newsAt && millis() - newsAt < NEWS_RETRY_MS) return;
  newsAt = millis();
  const bool ok = fetchNews();
  newsDue = !ok;                                 // failed: try again in 5 min
  if (!ok) nlogf("[news] fetch failed: %s\n", errBuf);
  else if (mode == Mode::Rotate || mode == Mode::RankOnly) { if (!slotOk(rotSlot)) { rotSlot = 0; render(); } }
}

// ---------------------------------------------------------------- Wi-Fi
static const char* wlName(int st) {
  switch (st) { case WL_IDLE_STATUS: return "idle"; case WL_NO_SSID_AVAIL: return "SSID not found";
    case WL_SCAN_COMPLETED: return "scan done"; case WL_CONNECTED: return "connected";
    case WL_CONNECT_FAILED: return "connect failed (password/security?)"; case WL_CONNECTION_LOST: return "connection lost";
    case WL_DISCONNECTED: return "disconnected"; default: return "?"; }
}

// One join attempt. `verbose` draws progress on the screen (not wanted while the setup screen is up).
static bool tryConnect(int seconds, int attempt, bool verbose, bool seen) {
  WiFi.disconnect(false, false); delay(150);
  WiFi.begin(cfg.ssid, cfg.wifiPass);
  for (int t = 0; t < seconds; t++) {
    const int st = WiFi.status();
    if (verbose) {
      char l2[64]; snprintf(l2, sizeof l2, "%s (try %d, %ds)", wlName(st), attempt, t);
      if (t % 2 == 0) drawMessage(seen ? "Connecting Wi-Fi..." : "Wi-Fi not found", l2);
      nlogf("[wifi] try %d t=%2ds status=%d %s\n", attempt, t, st, wlName(st));
    }
    if (st == WL_CONNECTED) { nlogf("[wifi] connected, IP %s, RSSI %d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI()); return true; }
    delay(1000);
  }
  return false;
}

// No usable network: broadcast our own (SETUP_AP_SSID) with a settings page, and keep retrying the saved
// network every 30 s so the display recovers by itself after e.g. a router restart. Returns once joined.
static void runSetupMode() {
  splash::stop();                                // the setup instructions need the whole screen
  WiFi.mode(WIFI_AP_STA);
  const char* apPass = strlen(cfg.adminPass) >= 8 ? cfg.adminPass : "notredame";   // WPA2 needs 8+ characters
  WiFi.softAP(SETUP_AP_SSID, apPass);
  delay(300);
  webui::startServer();
  webui::setAp(true);
  nlogf("[wifi] setup mode: join \"%s\" (password %s) and open http://192.168.4.1\n", SETUP_AP_SSID, apPass);
  drawSetup(SETUP_AP_SSID, apPass, "http://192.168.4.1");
  uint32_t lastTry = millis();
  for (;;) {
    delay(250); g_beat++;                 // waiting for the person to enter Wi-Fi details is not a hang
    if (webui::otaBusy) continue;
    if (cfg.ssid[0] && millis() - lastTry > 30000UL) {
      lastTry = millis();
      nlogln("[wifi] setup mode: retrying saved network");
      if (tryConnect(12, 0, false, true)) break;
    }
  }
  webui::setAp(false);
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
}

static void connectOrSetup() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setHostname(DEVICE_HOSTNAME);
  if (cfg.ssid[0]) {
    nlogf("\n[wifi] SSID \"%s\" (len %d), password len %d\n", cfg.ssid, (int)strlen(cfg.ssid), (int)strlen(cfg.wifiPass));
    drawMessage("Scanning Wi-Fi...");
    int n; { NetBusy netBusy; n = WiFi.scanNetworks(); }
    bool seen = false;
    nlogf("[wifi] scan found %d networks:\n", n);
    for (int i = 0; i < n; i++) {
      nlogf("  %-32s ch%-2d %4d dBm enc=%d\n", WiFi.SSID(i).c_str(), WiFi.channel(i), (int)WiFi.RSSI(i), (int)WiFi.encryptionType(i));
      if (WiFi.SSID(i) == cfg.ssid) seen = true;
    }
    nlogf("[wifi] target network %s in scan\n", seen ? "FOUND" : "NOT FOUND");
    for (int attempt = 1; attempt <= 2; attempt++) if (tryConnect(20, attempt, true, seen)) return;
    nlogln("[wifi] could not join the saved network");
  } else nlogln("[wifi] no network saved");
  runSetupMode();
}

#define NTP1 "pool.ntp.org"
#define NTP2 "time.cloudflare.com"
#define NTP3 "216.239.35.0"   // time1.google.com as a plain address: still works when every DNS lookup fails

// Logs why the clock is not set yet (Wi-Fi state, addresses, whether a name lookup works).
static void clockDiag() {
  IPAddress ntp;
  int ok = WiFi.hostByName(NTP1, ntp);
  if (ok != 1) { applyPublicDns(); ok = WiFi.hostByName(NTP1, ntp); nlogf("[clock] retry with public DNS: %s\n", ok == 1 ? "ok" : "failed"); }
  nlogf("[clock] waiting for NTP: wifi=%d ip=%s gw=%s dns=%s | lookup %s -> %s\n", (int)WiFi.status(),
        WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str(), WiFi.dnsIP(0).toString().c_str(),
        NTP1, ok == 1 ? ntp.toString().c_str() : "FAILED (DNS problem)");
}

// True once NTP has set the clock (before that time() is 1970 and every date calculation is wrong).
static bool clockOk() { return time(nullptr) > 1700000000; }

// ---------------------------------------------------------------- settings changed from the web page
static void applyPending() {
  Config n;
  if (!webui::takePending(n)) return;
  const bool team = strcmp(n.teamId, cfg.teamId) != 0;
  const bool tz = strcmp(n.tz, cfg.tz) != 0;
  const bool timing = n.nextSecs != cfg.nextSecs || n.rankSecs != cfg.rankSecs || n.newsSecs != cfg.newsSecs;
  cfg = n;
  lcd.setBrightness(cfg.screenBright);
  audio::setVolume(cfg.volume);
  applyLeds();
  if (tz) { setenv("TZ", cfg.tz, 1); tzset(); }
  if (team) {                                   // different team: forget everything tied to the old one
    mode = Mode::None; finishEvent[0] = 0; finishTime = 0; haveRanks = false; ranksAt = 0; haveNews = false; newsDue = true; newsAt = 0; snapClear();
    teamFirst = espn::GameState(); teamCheckedDay = -1; previewPollFresh = false;
    forceRefresh = true;
    drawMessage("Loading game...");
  } else if (tz || timing) { rotSlot = 0; rotAt = millis(); render(); }
}

void setup() {
  Serial.begin(115200);
  cfg.load();
  xTaskCreatePinnedToCore(hangGuard, "hang", 3072, nullptr, 1, nullptr, 0);
  STAGE("setup: updater");
  updater::begin();                              // may roll back to the previous firmware if a new build keeps crashing
  updater::ui = [](const char* a, const char* b) { splash::stop(); drawMessage(a, b); };
  updater::onFail = []() { forceRefresh = true; };
  updater::beat = []() { g_beat++; };            // a long download is progress, not a hang
  STAGE("setup: display");
  display_begin();
  lcd.setBrightness(cfg.screenBright);
  audio::setVolume(cfg.volume);
  STAGE("setup: audio");
  audio::begin(); nlogf("[audio] %s\n", audio::status());
  STAGE("setup: splash start");
  splash::start();                               // pictures + small status text until the first real screen is ready
  FastLED.addLeds<WS2812B, LED_PIN, GRB>(leds, LED_MAX);
  ledMu = xSemaphoreCreateMutex();
  applyLeds();                                   // "stadium lights" at the saved colour/brightness
  xTaskCreatePinnedToCore(ledTask, "leds", 4096, nullptr, 1, nullptr, 0);
  STAGE("setup: wifi");
  connectOrSetup();
  STAGE("setup: web server");
  webui::startServer();
  webui::startServices();                        // OTA + nd-display.local
  configTzTime(cfg.tz, NTP1, NTP2, NTP3);
  {
    char url[48]; snprintf(url, sizeof url, "%s.local  (%s)", DEVICE_HOSTNAME, WiFi.localIP().toString().c_str());
    nlogf("[web] settings page: http://%s\n", url);
    drawMessage("Settings page at", url);        // small status line on the loading screen
  }
  STAGE("setup: loading message");
  drawMessage("Loading game...");
  STAGE("setup: dns");
  dnsWarm(BASE);
  STAGE("setup: first refresh");
  if (clockOk()) { refresh(); render(); }
  else forceRefresh = true;                      // the loop starts fetching as soon as the clock is set
}

void loop() {
  g_beat++; STAGE("loop");
  if (webui::otaBusy) {                          // firmware is being written: stay quiet (no network fetches)
    static bool shown = false;
    splash::stop();
    if (!shown) { drawMessage("Updating firmware...", "Do not unplug"); shown = true; }
    delay(100);
    return;
  }
  applyPending();
  { static uint32_t lastKeep = 0; if (millis() - lastKeep > 2000UL) { lastKeep = millis(); dnsKeep(); } }
  // Live: every 15 s. Failed fetch: retry in 30 s. Near kickoff: every 30 s. Otherwise every 10 min.
  // Around kickoff of the next game (5 min before until 4 h after the scheduled start) check every 30 s, so a game that
  // has just started shows up within seconds instead of up to 10 minutes later.
  const time_t nowT = time(nullptr);
  const bool nearKickoff = nextGame.valid() && nextGame.start > 0 && nowT >= nextGame.start - 300 && nowT < nextGame.start + 4 * 3600;
  const uint32_t every = fetchFailed ? 30000UL : mode == Mode::Live ? 15000UL : nearKickoff ? 30000UL : 600000UL;
  // when a shown final expires, refresh right away (but not more often than every 30 s if requests fail)
  if (mode == Mode::Final && time(nullptr) >= finalUntil && millis() - lastPoll > 30000UL) forceRefresh = true;
  if (WiFi.status() != WL_CONNECTED) WiFi.reconnect();
  else if (!clockOk()) {                         // waiting for NTP
    static uint32_t lastDiag = 0; static bool failShown = false, statusSet = false;
    static const uint32_t t0 = millis();
    if (!failShown && millis() - t0 > 45000UL) {   // hard failure: pictures off, message front and centre
      STAGE("loop: clock failed message"); splash::stop();
      drawMessage("Can't set the clock", "No internet? Details: nd-display.local/log");
      failShown = true;
    } else if (!failShown && !statusSet) { drawMessage("Setting the clock..."); statusSet = true; }   // small status line on the loading screen
    if (millis() - lastDiag > 15000UL) {         // every 15 s: log why, and restart the NTP client
      lastDiag = millis();
      clockDiag();
      configTzTime(cfg.tz, NTP1, NTP2, NTP3);
    }
  }
  else if (forceRefresh || millis() - lastPoll > every) {
    forceRefresh = false; lastPoll = millis();
    const Mode before = mode;
    STAGE("loop: refresh");
    refresh();
    if (before != mode || (mode != Mode::Rotate && mode != Mode::RankOnly)) rotSlot = 0;
    rotAt = millis();
    STAGE("loop: render");
    render();
  }
  snapTick();
  // rotate NEXT GAME -> RANKINGS -> NEWS (durations from the settings page; empty slots are skipped)
  if (mode == Mode::Rotate || mode == Mode::RankOnly) {
    const int cur_ = effSlot();
    const uint32_t holdMs = (cur_ == 0 ? cfg.nextSecs : cur_ == 1 ? cfg.rankSecs : cfg.newsSecs) * 1000UL;
    int nok = 0; for (int k = 0; k < 3; k++) nok += slotOk(k);
    if (cur_ >= 0 && nok > 1 && millis() - rotAt > holdMs) {
      int k = cur_; do { k = (k + 1) % 3; } while (!slotOk(k));
      rotSlot = (uint8_t)k; rotAt = millis(); render();
    }
  }
  newsTick();
  STAGE("loop: updater");
  updater::tick(mode == Mode::Live || audio::isPlaying(), clockOk());
  if (clockOk() && millis() - lastGoodFetch > 6UL * 3600UL * 1000UL) {   // no ESPN data for 6 h: restart is the cheapest fix
    updater::notify("Football display restarting", "No ESPN data for 6 hours");
    delay(500); ESP.restart();
  }
  countdownTick();
  static uint32_t lastHeal = 0;                  // re-send the current frame every 2 s so a dropped band never stays on screen
  if (!splash::active && millis() - lastHeal > 2000UL) { lastHeal = millis(); display_repush(); }
  if (!splash::active) display_heal();
  delay(200);
}
