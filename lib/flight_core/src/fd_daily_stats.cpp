#include "fd_daily_stats.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace fd {

namespace {

bool addCount(DailyRank* first, DailyRank* end, const char* code) {
  for (; first != end; ++first) {
    if (!first->count) std::strcpy(first->code, code);
    if (std::strcmp(first->code, code) == 0) {
      ++first->count;
      return true;
    }
  }
  return false;
}

void rank(const DailyRank* first, const DailyRank* end, DailyRank (&top)[kDailyRankSize]) {
  for (; first != end && first->count; ++first) {
    for (int i = 0; i < kDailyRankSize; ++i) {
      if (first->count < top[i].count ||
          (first->count == top[i].count && std::strcmp(first->code, top[i].code) >= 0)) continue;
      for (int j = kDailyRankSize - 1; j > i; --j) top[j] = top[j - 1];
      top[i] = *first;
      break;
    }
  }
}

bool hasAirlinePrefix(const char* callsign) {
  for (int i = 0; i < 3; ++i) {
    if (callsign[i] < 'A' || callsign[i] > 'Z') return false;
  }
  return callsign[3] >= '0' && callsign[3] <= '9';
}

bool fillsMissingCallsign(const Aircraft& previous, const Aircraft& ac) {
  return !previous.callsign[0] && ac.callsign[0] && ac.hex[0] && std::strcmp(previous.hex, ac.hex) == 0;
}

}  // namespace

void DailyStats::setDate(int localDate) {
  if (!localDate || localDate == day_.date) return;
  std::fill(std::begin(seen_), std::end(seen_), Seen{});
  std::fill(std::begin(airlines_), std::end(airlines_), DailyRank{});
  std::fill(std::begin(types_), std::end(types_), DailyRank{});
  day_ = DailySummary{};
  day_.date = localDate;
  ++revision_;
}

void DailyStats::observe(const Aircraft& ac) {
  if (!day_.date) return;
  bool changed = false;
  if (ac.hex[0]) {
    uint32_t hash = 2166136261u;
    for (const char* p = ac.hex; *p; ++p) hash = (hash ^ static_cast<unsigned char>(*p)) * 16777619u;
    unsigned probe = 0;
    for (; probe < kMaxUnique; ++probe) {
      Seen& entry = seen_[(hash + probe) % kMaxUnique];
      if (entry.hex[0] && std::strcmp(entry.hex, ac.hex) != 0) continue;
      if (!entry.hex[0]) {
        std::strcpy(entry.hex, ac.hex);
        ++day_.unique;
        changed = true;
      }
      if (!entry.airlineCounted && hasAirlinePrefix(ac.callsign)) {
        const char prefix[] = {ac.callsign[0], ac.callsign[1], ac.callsign[2], '\0'};
        day_.ranksLimited |= !addCount(std::begin(airlines_), std::end(airlines_), prefix);
        entry.airlineCounted = true;
        changed = true;
      }
      if (!entry.typeCounted && ac.typeCode[0]) {
        day_.ranksLimited |= !addCount(std::begin(types_), std::end(types_), ac.typeCode);
        entry.typeCounted = true;
        changed = true;
      }
      break;
    }
    if (probe == kMaxUnique && !day_.uniqueLimited) {
      day_.uniqueLimited = true;
      day_.ranksLimited = true;
      changed = true;
    }
  }
  if (ac.hasAltitude &&
      (!day_.lowest.hasAltitude || ac.altitudeFt < day_.lowest.altitudeFt ||
       (ac.altitudeFt == day_.lowest.altitudeFt && fillsMissingCallsign(day_.lowest, ac)))) {
    day_.lowest = ac;
    changed = true;
  }
  if (ac.hasGroundSpeed && std::isfinite(ac.groundSpeedKt) && ac.groundSpeedKt >= 0 &&
      (!day_.fastest.hasGroundSpeed || ac.groundSpeedKt > day_.fastest.groundSpeedKt ||
       (ac.groundSpeedKt == day_.fastest.groundSpeedKt && fillsMissingCallsign(day_.fastest, ac)))) {
    day_.fastest = ac;
    changed = true;
  }
  if (changed) ++revision_;
}

DailySummary DailyStats::summary() const {
  DailySummary result = day_;
  rank(std::begin(airlines_), std::end(airlines_), result.airlines);
  rank(std::begin(types_), std::end(types_), result.types);
  return result;
}

}  // namespace fd
