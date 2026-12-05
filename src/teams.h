// teams.h - FBS team names <-> ESPN team ids, so the settings page can take a name ("Georgia") instead of a number.
// Names are plain ASCII (San Jose State, Hawaii). Matching ignores case, spaces and punctuation.
#pragma once
#include <Arduino.h>
#include <string.h>

struct TeamEntry { const char* name; const char* id; };
static const TeamEntry TEAMS[] = {
  {"Air Force", "2005"},
  {"Akron", "2006"},
  {"Alabama", "333"},
  {"App State", "2026"},
  {"Arizona", "12"},
  {"Arizona State", "9"},
  {"Arkansas", "8"},
  {"Arkansas State", "2032"},
  {"Army", "349"},
  {"Auburn", "2"},
  {"Ball State", "2050"},
  {"Baylor", "239"},
  {"Boise State", "68"},
  {"Boston College", "103"},
  {"Bowling Green", "189"},
  {"Buffalo", "2084"},
  {"BYU", "252"},
  {"California", "25"},
  {"Central Michigan", "2117"},
  {"Charlotte", "2429"},
  {"Cincinnati", "2132"},
  {"Clemson", "228"},
  {"Coastal Carolina", "324"},
  {"Colorado", "38"},
  {"Colorado State", "36"},
  {"Delaware", "48"},
  {"Duke", "150"},
  {"East Carolina", "151"},
  {"Eastern Michigan", "2199"},
  {"Florida", "57"},
  {"Florida Atlantic", "2226"},
  {"Florida International", "2229"},
  {"Florida State", "52"},
  {"Fresno State", "278"},
  {"Georgia", "61"},
  {"Georgia Southern", "290"},
  {"Georgia State", "2247"},
  {"Georgia Tech", "59"},
  {"Hawaii", "62"},
  {"Houston", "248"},
  {"Illinois", "356"},
  {"Indiana", "84"},
  {"Iowa", "2294"},
  {"Iowa State", "66"},
  {"Jacksonville State", "55"},
  {"James Madison", "256"},
  {"Kansas", "2305"},
  {"Kansas State", "2306"},
  {"Kennesaw State", "338"},
  {"Kent State", "2309"},
  {"Kentucky", "96"},
  {"Liberty", "2335"},
  {"Louisiana", "309"},
  {"Louisiana Tech", "2348"},
  {"Louisville", "97"},
  {"LSU", "99"},
  {"Marshall", "276"},
  {"Maryland", "120"},
  {"Massachusetts", "113"},
  {"Memphis", "235"},
  {"Miami", "2390"},
  {"Miami (OH)", "193"},
  {"Michigan", "130"},
  {"Michigan State", "127"},
  {"Middle Tennessee", "2393"},
  {"Minnesota", "135"},
  {"Mississippi State", "344"},
  {"Missouri", "142"},
  {"Missouri State", "2623"},
  {"Navy", "2426"},
  {"NC State", "152"},
  {"Nebraska", "158"},
  {"Nevada", "2440"},
  {"New Mexico", "167"},
  {"New Mexico State", "166"},
  {"North Carolina", "153"},
  {"North Dakota State", "2449"},
  {"North Texas", "249"},
  {"Northern Illinois", "2459"},
  {"Northwestern", "77"},
  {"Notre Dame", "87"},
  {"Ohio", "195"},
  {"Ohio State", "194"},
  {"Oklahoma", "201"},
  {"Oklahoma State", "197"},
  {"Old Dominion", "295"},
  {"Ole Miss", "145"},
  {"Oregon", "2483"},
  {"Oregon State", "204"},
  {"Penn State", "213"},
  {"Pittsburgh", "221"},
  {"Purdue", "2509"},
  {"Rice", "242"},
  {"Rutgers", "164"},
  {"Sacramento State", "16"},
  {"Sam Houston", "2534"},
  {"San Diego State", "21"},
  {"San Jose State", "23"},
  {"SMU", "2567"},
  {"South Alabama", "6"},
  {"South Carolina", "2579"},
  {"South Florida", "58"},
  {"Southern Miss", "2572"},
  {"Stanford", "24"},
  {"Syracuse", "183"},
  {"TCU", "2628"},
  {"Temple", "218"},
  {"Tennessee", "2633"},
  {"Texas", "251"},
  {"Texas A&M", "245"},
  {"Texas State", "326"},
  {"Texas Tech", "2641"},
  {"Toledo", "2649"},
  {"Troy", "2653"},
  {"Tulane", "2655"},
  {"Tulsa", "202"},
  {"UAB", "5"},
  {"UCF", "2116"},
  {"UCLA", "26"},
  {"UConn", "41"},
  {"UL Monroe", "2433"},
  {"UNLV", "2439"},
  {"USC", "30"},
  {"Utah", "254"},
  {"Utah State", "328"},
  {"UTEP", "2638"},
  {"UTSA", "2636"},
  {"Vanderbilt", "238"},
  {"Virginia", "258"},
  {"Virginia Tech", "259"},
  {"Wake Forest", "154"},
  {"Washington", "264"},
  {"Washington State", "265"},
  {"West Virginia", "277"},
  {"Western Kentucky", "98"},
  {"Western Michigan", "2711"},
  {"Wisconsin", "275"},
  {"Wyoming", "2751"},
};
static const int TEAM_COUNT = sizeof(TEAMS) / sizeof(TEAMS[0]);

// Extra spellings people type. Matched the same forgiving way as the names above.
static const TeamEntry TEAM_ALIASES[] = {
  {"Miami FL", "2390"}, {"Miami Florida", "2390"}, {"Pitt", "221"}, {"UMass", "113"},
  {"Southern California", "30"}, {"Ole Miss Rebels", "145"}, {"Mississippi", "145"},
  {"North Carolina State", "152"}, {"Central Florida", "2116"}, {"Connecticut", "41"},
  {"Brigham Young", "252"}, {"Louisiana State", "99"}, {"Texas Christian", "2628"},
  {"Southern Methodist", "2567"}, {"Louisiana Monroe", "2433"}, {"Appalachian State", "2026"},
  {"UT San Antonio", "2636"}, {"Texas San Antonio", "2636"}, {"Hawaii", "62"},
  {"Notre Dame Fighting Irish", "87"}, {"Tennesee", "2633"}, {"The Ohio State", "194"},
};
static const int TEAM_ALIAS_COUNT = sizeof(TEAM_ALIASES) / sizeof(TEAM_ALIASES[0]);

// lower-case letters and digits only: "Texas A&M" -> "texasam", "Hawai'i" -> "hawaii"
inline void teamKey(const char* s, char* out, size_t cap) {
  size_t n = 0;
  for (; s && *s && n + 1 < cap; s++) {
    char c = *s;
    if (c >= 'A' && c <= 'Z') c += 32;
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[n++] = c;
  }
  out[n] = 0;
}

// Turns what was typed into an ESPN team id (written to idOut, at least 12 bytes). Accepts:
//  - an exact team name ("Wake Forest", "wake forest", "WAKEFOREST")
//  - a name followed by a mascot ("Tennessee Volunteers"): the longest team name the text starts with
//    (at least 4 more letters must follow, so a cut-off "Texas Tec" is rejected rather than read as Texas)
//  - a plain number, used as an ESPN id as-is (for teams outside the list)
// Returns false when nothing matches.
inline bool teamIdFromInput(const char* in, char* idOut) {
  char k[64]; teamKey(in, k, sizeof k);
  if (!k[0]) return false;
  bool digits = true; for (const char* p = k; *p; p++) if (*p < '0' || *p > '9') digits = false;
  if (digits) { if (strlen(k) > 10) return false; strcpy(idOut, k); return true; }
  const char* best = nullptr; size_t bestLen = 0;
  auto scan = [&](const TeamEntry* t, int n) {
    for (int i = 0; i < n; i++) {
      char tk[48]; teamKey(t[i].name, tk, sizeof tk);
      size_t L = strlen(tk);
      if (!strncmp(k, tk, L) && (k[L] == 0 || strlen(k) - L >= 4) && L > bestLen) { best = t[i].id; bestLen = L; if (k[L] == 0) return; }
    }
  };
  scan(TEAMS, TEAM_COUNT);
  if (!best || bestLen < strlen(k)) scan(TEAM_ALIASES, TEAM_ALIAS_COUNT);
  if (!best) return false;
  strcpy(idOut, best);
  return true;
}

// Name for an id, or nullptr if it is not in the list.
inline const char* teamNameFromId(const char* id) {
  for (int i = 0; i < TEAM_COUNT; i++) if (!strcmp(TEAMS[i].id, id)) return TEAMS[i].name;
  return nullptr;
}
