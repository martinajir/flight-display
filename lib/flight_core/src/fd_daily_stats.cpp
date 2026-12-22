#include "fd_daily_stats.h"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace fd {

namespace {

// Finds code in the table, adding it if there is room. Returns nullptr when full.
template <size_t N>
DailyRank* entryFor(DailyRank (&table)[N], const char* code) {
  for (DailyRank& entry : table) {
    if (!entry.count) {
      std::strncpy(entry.code, code, sizeof(entry.code) - 1);
      return &entry;
    }
    if (std::strcmp(entry.code, code) == 0) return &entry;
  }
  return nullptr;
}

template <size_t N>
void rank(const DailyRank (&table)[N], DailyRank (&top)[kDailyRankSize]) {
  for (const DailyRank& entry : table) {
    if (!entry.count) break;
    for (int i = 0; i < kDailyRankSize; ++i) {
      if (entry.count < top[i].count ||
          (entry.count == top[i].count && std::strcmp(entry.code, top[i].code) >= 0)) continue;
      for (int j = kDailyRankSize - 1; j > i; --j) top[j] = top[j - 1];
      top[i] = entry;
      break;
    }
  }
}

// Airline ICAO prefix of an "ABC123"-style callsign, or false.
bool airlinePrefix(const char* callsign, char (&prefix)[4]) {
  for (int i = 0; i < 3; ++i) {
    if (callsign[i] < 'A' || callsign[i] > 'Z') return false;
  }
  if (callsign[3] < '0' || callsign[3] > '9') return false;
  std::memcpy(prefix, callsign, 3);
  prefix[3] = '\0';
  return true;
}

}  // namespace

void DailyStats::setDate(int localDate) {
  if (!localDate || localDate == day_.date) return;
  std::fill(std::begin(seen_), std::end(seen_), Seen{});
  std::fill(std::begin(airlines_), std::end(airlines_), DailyRank{});
  std::fill(std::begin(types_), std::end(types_), DailyRank{});
  std::fill(std::begin(origins_), std::end(origins_), DailyRank{});
  std::fill(std::begin(destinations_), std::end(destinations_), DailyRank{});
  day_ = DailySummary{};
  day_.date = localDate;
  ++revision_;
}

DailyStats::Seen* DailyStats::find(const char* hex, bool insert) {
  uint32_t hash = 2166136261u;
  for (const char* p = hex; *p; ++p) hash = (hash ^ static_cast<unsigned char>(*p)) * 16777619u;
  for (unsigned probe = 0; probe < kMaxUnique; ++probe) {
    Seen& entry = seen_[(hash + probe) % kMaxUnique];
    if (std::strcmp(entry.hex, hex) == 0) return &entry;
    if (entry.hex[0]) continue;
    if (!insert) return nullptr;
    std::strncpy(entry.hex, hex, sizeof(entry.hex) - 1);
    ++day_.unique;
    ++revision_;
    return &entry;
  }
  if (insert && !day_.uniqueLimited) {
    day_.uniqueLimited = day_.ranksLimited = true;
    ++revision_;
  }
  return nullptr;
}

void DailyStats::observe(const Aircraft& ac) {
  if (!day_.date || !ac.hex[0]) return;
  Seen* seen = find(ac.hex, true);
  if (!seen) return;
  char prefix[4];
  if (!seen->airlineCounted && airlinePrefix(ac.callsign, prefix)) {
    seen->airlineCounted = true;
    if (DailyRank* entry = entryFor(airlines_, prefix)) ++entry->count; else day_.ranksLimited = true;
    ++revision_;
  }
  if (!seen->typeCounted && ac.typeCode[0]) {
    seen->typeCounted = true;
    if (DailyRank* entry = entryFor(types_, ac.typeCode)) ++entry->count; else day_.ranksLimited = true;
    ++revision_;
  }
}

void DailyStats::observeRoute(const Aircraft& ac, const RouteInfo& route) {
  if (!day_.date || !ac.hex[0]) return;
  Seen* seen = find(ac.hex, false);
  if (!seen) return;
  char prefix[4];
  if (route.airline[0] && airlinePrefix(ac.callsign, prefix)) {
    DailyRank* entry = entryFor(airlines_, prefix);
    if (entry && entry->count && !entry->name[0]) {
      std::strncpy(entry->name, route.airline, sizeof(entry->name) - 1);
      ++revision_;
    }
  }
  if (!seen->originCounted && route.originIata[0]) {
    seen->originCounted = true;
    if (DailyRank* entry = entryFor(origins_, route.originIata)) ++entry->count; else day_.ranksLimited = true;
    ++revision_;
  }
  if (!seen->destCounted && route.destIata[0]) {
    seen->destCounted = true;
    if (DailyRank* entry = entryFor(destinations_, route.destIata)) ++entry->count; else day_.ranksLimited = true;
    ++revision_;
  }
}

DailySummary DailyStats::summary() const {
  DailySummary result = day_;
  rank(airlines_, result.airlines);
  rank(types_, result.types);
  rank(origins_, result.origins);
  rank(destinations_, result.destinations);
  return result;
}

}  // namespace fd
