// espn_core.h - parsers for ESPN core-v2 per-game endpoints (tiny, ~300-400 bytes each):
//   .../events/{id}/competitions/{id}/status     -> clock, period, state   (shape VERIFIED on a final game)
//   .../events/{id}/competitions/{id}/situation  -> down, distance, yardLine, isRedZone (VERIFIED, final game)
//   .../competitors/{teamId}/score               -> {value, displayValue}  (UNVERIFIED)
// The team with the ball is `team` ($ref) (VERIFIED live); text fields possessionText / shortDownDistanceText are used when present.
// yardLine semantics (absolute vs. relative to the offense) are UNVERIFIED.
#pragma once
#include "espn.h"

namespace espn {

inline bool applyCoreStatus(JsonVariantConst j, GameState& g) {
  if (j["type"]["state"].isNull()) return false;
  g.phase = phaseFromState(j["type"]["state"] | (const char*)nullptr);
  g.period = j["period"] | g.period;
  copy(g.clock, sizeof g.clock, j["displayClock"] | "");
  copy(g.detail, sizeof g.detail, j["type"]["shortDetail"] | "");
  return true;
}

// last path segment of ".../teams/87?lang=en" -> "87"
inline void idFromRef(const char* ref, char* out, size_t n) {
  out[0] = 0;
  if (!ref) return;
  const char* q = strchr(ref, '?');
  size_t len = q ? (size_t)(q - ref) : strlen(ref);
  const char* start = ref + len;
  while (start > ref && *(start - 1) != '/') start--;
  size_t m = (size_t)(ref + len - start);
  if (m >= n) m = n - 1;
  memcpy(out, start, m); out[m] = 0;
}

inline bool applyCoreSituation(JsonVariantConst j, GameState& g) {
  if (j["down"].isNull() && j["yardLine"].isNull()) return false;
  int down = j["down"] | 0, dist = j["distance"] | 0, yl = j["yardLine"] | -1;
  static const char* ord[] = {"", "1st", "2nd", "3rd", "4th"};
  if (down >= 1 && down <= 4) snprintf(g.downDist, sizeof g.downDist, "%s & %d", ord[down], dist);
  else g.downDist[0] = 0;
  // Between plays (extra point, kickoff, timeout, commercial break) ESPN sends down = -1 and a leftover yardLine (seen live: 65
  // after a PAT). That number means nothing, so the numeric spot is only used while a down is in progress.
  // Right after a touchdown ESPN can still report a live down with yardLine 100 (the goal line / end zone). That isn't a ball
  // position either, so only 1..99 counts.
  const bool inPlay = down >= 1 && down <= 4 && yl >= 1 && yl <= 99;
  if (inPlay) snprintf(g.spot, sizeof g.spot, "%d", yl); else { g.spot[0] = 0; if (yl <= 0 || yl >= 100) g.downDist[0] = 0; }
  // VERIFIED on a live game: ESPN also sends ready-made text, e.g. shortDownDistanceText "1st & Goal", possessionText "MIA 43".
  // Prefer it (it carries "Goal" and the side of the field); the numeric fallback above stays for responses without it.
  { const char* sd = j["shortDownDistanceText"] | ""; if (sd[0]) copy(g.downDist, sizeof g.downDist, sd); }
  { const char* pt = j["possessionText"] | "";        if (pt[0]) copy(g.spot, sizeof g.spot, pt); }
  g.redZone = j["isRedZone"] | false;
  // VERIFIED on a live game: the team with the ball is `team` ($ref) in this endpoint (the scoreboard calls it `possession`).
  char pid[12];
  idFromRef(j["team"]["$ref"] | j["possession"]["$ref"] | (const char*)nullptr, pid, sizeof pid);
  g.possAbbr[0] = 0;
  if (pid[0]) {
    if (!strcmp(pid, g.home.id)) copy(g.possAbbr, sizeof g.possAbbr, g.home.abbr);
    else if (!strcmp(pid, g.away.id)) copy(g.possAbbr, sizeof g.possAbbr, g.away.abbr);
  }
  return true;
}

inline bool parseCoreScore(JsonVariantConst j, int& score) {
  if (j["value"].is<float>()) { score = (int)j["value"].as<float>(); return true; }
  return false;
}

}  // namespace espn
