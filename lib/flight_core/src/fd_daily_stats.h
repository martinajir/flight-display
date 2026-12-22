#pragma once

#include "fd_aircraft.h"
#include "fd_route.h"

namespace fd {

constexpr int kDailyRankSize = 3;

struct DailyRank {
  char code[8] = "";   // airline ICAO prefix, aircraft type or airport
  char name[24] = "";  // airline name from adsbdb, if known (truncated)
  uint16_t count = 0;
};

struct DailySummary {
  int date = 0;  // YYYYMMDD in the device's time zone, 0 before clock sync
  uint16_t unique = 0;
  bool uniqueLimited = false;
  bool ranksLimited = false;
  DailyRank airlines[kDailyRankSize];
  DailyRank types[kDailyRankSize];
  DailyRank origins[kDailyRankSize];
  DailyRank destinations[kDailyRankSize];
};

// Today's counts; each aircraft (by hex) is counted at most once per table.
class DailyStats {
 public:
  static constexpr unsigned kMaxUnique = 2048;

  void setDate(int localDate);
  void observe(const Aircraft& ac);
  // Adds the airline name, origin and destination once a route is known for an observed aircraft.
  void observeRoute(const Aircraft& ac, const RouteInfo& route);
  DailySummary summary() const;
  uint32_t revision() const { return revision_; }

 private:
  struct Seen {
    char hex[8] = "";
    bool airlineCounted = false;
    bool typeCounted = false;
    bool originCounted = false;
    bool destCounted = false;
  };

  Seen* find(const char* hex, bool insert);

  Seen seen_[kMaxUnique];
  DailyRank airlines_[64];
  DailyRank types_[128];
  DailyRank origins_[128];
  DailyRank destinations_[128];
  DailySummary day_;
  uint32_t revision_ = 0;
};

}  // namespace fd
