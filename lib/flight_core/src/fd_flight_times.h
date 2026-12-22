#pragma once

#include <cstdint>

namespace fd {

// Scheduled times from AirLabs' free plan, as "HH:MM" in each airport's local time.
struct FlightTimes {
  char dep[6] = "", arr[6] = "";
};

enum class TimesResult { Found, Missing, Error };
TimesResult parseFlightTimes(int status, const char* json, FlightTimes& out);

// Lookups (hits and misses) per callsign, kept for 6 h.
class FlightTimesCache {
 public:
  // nullptr if not looked up recently; a cached miss has empty times.
  const FlightTimes* find(const char* callsign, int64_t now) const;
  void record(const char* callsign, int64_t now, const FlightTimes& times);

 private:
  struct Entry {
    char callsign[9] = "";
    int64_t expires = 0;
    FlightTimes times;
  };
  Entry entries_[16];
};

constexpr unsigned kMaxTimesDailyBudget = 30;
// Requests already made today, given the stored UTC day number and count.
inline unsigned timesUsedToday(uint32_t storedDay, unsigned storedCount, int64_t now) {
  return storedDay == static_cast<uint32_t>(now / 86400) ? storedCount : 0;
}

}  // namespace fd