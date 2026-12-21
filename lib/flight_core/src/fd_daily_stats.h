#pragma once

#include "fd_aircraft.h"

namespace fd {

constexpr int kDailyRankSize = 3;

struct DailyRank {
  char code[8] = "";
  uint16_t count = 0;
};

struct DailySummary {
  int date = 0;  // YYYYMMDD in the device's time zone, 0 before clock sync
  uint16_t unique = 0;
  bool uniqueLimited = false;
  bool ranksLimited = false;
  DailyRank airlines[kDailyRankSize];
  DailyRank types[kDailyRankSize];
  Aircraft lowest;
  Aircraft fastest;
};

class DailyStats {
 public:
  static constexpr unsigned kMaxUnique = 4096;

  void setDate(int localDate);
  void observe(const Aircraft& ac);
  DailySummary summary() const;
  uint32_t revision() const { return revision_; }

 private:
  struct Seen {
    char hex[8] = "";
    bool airlineCounted = false;
    bool typeCounted = false;
  };

  Seen seen_[kMaxUnique];
  DailyRank airlines_[256];
  DailyRank types_[512];
  DailySummary day_;
  uint32_t revision_ = 0;
};

}  // namespace fd
