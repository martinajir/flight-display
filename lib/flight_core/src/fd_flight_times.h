#pragma once

#include <cstdint>
#include <string>

namespace fd {

struct FlightTime {
  int64_t scheduled = 0, estimated = 0, actual = 0;  // Unix timestamps, 0 = unknown
  int delayMinutes = 0;
  bool available() const { return scheduled || estimated || actual; }
  int64_t latest() const { return actual ? actual : estimated ? estimated : scheduled; }
};

struct FlightTimes {
  FlightTime departure, arrival;
};

enum class TimesResult { Found, Missing, Error, MinuteLimit, HourLimit, MonthLimit };
// Reads only UTC-based fields (*_ts, else *_utc); airport-local strings are ignored
// because their offset is unknown.
TimesResult parseFlightTimes(int status, const char* json, FlightTimes& out);
// Formats in the process time zone (TZ_INFO on the device), e.g. "Dep 13:50/14:05e +15m".
std::string formatFlightTime(const char* label, const FlightTime& time);

class FlightTimesCache {
 public:
  bool contains(const char* callsign, int64_t now) const;
  const FlightTimes* find(const char* callsign, int64_t now) const;
  void record(const char* callsign, int64_t now, const FlightTimes& times);

 private:
  struct Entry {
    char callsign[9] = "";
    int64_t expires = 0;
    FlightTimes times;
  };
  // Two days' maximum requests: unexpired hits and misses survive a UTC day rollover.
  Entry entries_[60];
};

constexpr unsigned kMaxTimesDailyBudget = 30;
constexpr uint32_t kTimesRequestSpacingS = 120;
// Returns the next quota record, or zero when no attempt is allowed. Persist it
// atomically before issuing the request; one record keeps day, pace and count in sync.
uint64_t reserveTimesRequest(uint64_t previous, int64_t now, unsigned dailyBudget);
unsigned timesRequestsUsed(uint64_t record);

}  // namespace fd
