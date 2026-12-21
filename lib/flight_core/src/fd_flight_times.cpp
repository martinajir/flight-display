#include "fd_flight_times.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace fd {
namespace {

constexpr int64_t kMaxEpoch = 253402300799LL;  // 9999-12-31

// Parses "YYYY-MM-DD HH:MM" as UTC (days-from-civil, no libc time zone involved).
int64_t parseUtc(const char* s) {
  int y, mo, d, h, mi;
  char tail;
  if (!s || std::strlen(s) != 16 || std::sscanf(s, "%4d-%2d-%2d %2d:%2d%c", &y, &mo, &d, &h, &mi, &tail) != 5 ||
      mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59) return 0;
  y -= mo <= 2;
  const int era = y / 400, yoe = y - era * 400;
  const int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t days = era * 146097LL + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
  return days * 86400 + h * 3600 + mi * 60;
}

int64_t readTime(JsonVariantConst flight, const std::string& field) {
  int64_t value = flight[field + "_ts"].as<int64_t>();
  if (value <= 0) value = parseUtc(flight[field + "_utc"].as<const char*>());
  return value > 0 && value <= kMaxEpoch ? value : 0;
}

FlightTime makeTime(JsonVariantConst flight, const char* prefix) {
  const std::string p = prefix;
  FlightTime time;
  time.scheduled = readTime(flight, p + "_time");
  time.estimated = readTime(flight, p + "_estimated");
  time.actual = readTime(flight, p + "_actual");
  time.delayMinutes = flight[p + "_delayed"].as<int>();
  return time;
}

void appendClock(std::string& line, int64_t epoch, const char* suffix, bool first) {
  if (!epoch) return;
  const time_t t = static_cast<time_t>(epoch);
  struct tm local;
  char clock[6];
  if (!localtime_r(&t, &local) || !std::strftime(clock, sizeof(clock), "%H:%M", &local)) return;
  line += first ? " " : "/";
  line += clock;
  line += suffix;
}

}  // namespace

TimesResult parseFlightTimes(int status, const char* json, FlightTimes& out) {
  out = FlightTimes{};
  if (status == 404) return TimesResult::Missing;
  if (status <= 0 || !json) return TimesResult::Error;
  JsonDocument doc;
  if (!deserializeJson(doc, json, DeserializationOption::NestingLimit(8))) {
    const char* code = doc["error"]["code"] | "";
    if (std::strcmp(code, "not_found") == 0) return TimesResult::Missing;
    if (std::strcmp(code, "minute_limit_exceeded") == 0) return TimesResult::MinuteLimit;
    if (std::strcmp(code, "hour_limit_exceeded") == 0) return TimesResult::HourLimit;
    if (std::strcmp(code, "month_limit_exceeded") == 0) return TimesResult::MonthLimit;
  } else {
    return status == 429 ? TimesResult::HourLimit : TimesResult::Error;
  }
  if (status == 429) return TimesResult::HourLimit;
  if (status != 200 || !doc["error"].isNull()) return TimesResult::Error;
  const JsonVariantConst flight = doc["response"];
  if (!flight.is<JsonObjectConst>()) return TimesResult::Error;
  out.departure = makeTime(flight, "dep");
  out.arrival = makeTime(flight, "arr");
  return out.departure.available() || out.arrival.available() ? TimesResult::Found : TimesResult::Missing;
}

std::string formatFlightTime(const char* label, const FlightTime& time) {
  if (!time.available()) return {};
  std::string line = label;
  const size_t bare = line.size();
  appendClock(line, time.scheduled, "", true);
  if (time.estimated / 60 != time.actual / 60) appendClock(line, time.estimated, "e", line.size() == bare);
  appendClock(line, time.actual, "a", line.size() == bare);
  if (line.size() == bare) return {};
  if (time.delayMinutes > 0) line += " +" + std::to_string(time.delayMinutes) + "m";
  return line;
}

bool FlightTimesCache::contains(const char* callsign, int64_t now) const {
  for (const Entry& entry : entries_) {
    if (entry.expires > now && std::strcmp(entry.callsign, callsign) == 0) return true;
  }
  return false;
}

const FlightTimes* FlightTimesCache::find(const char* callsign, int64_t now) const {
  for (const Entry& entry : entries_) {
    if (entry.expires > now && std::strcmp(entry.callsign, callsign) == 0) {
      return entry.times.departure.available() || entry.times.arrival.available() ? &entry.times : nullptr;
    }
  }
  return nullptr;
}

void FlightTimesCache::record(const char* callsign, int64_t now, const FlightTimes& times) {
  Entry* slot = &entries_[0];
  for (Entry& entry : entries_) {
    if (std::strcmp(entry.callsign, callsign) == 0) {
      slot = &entry;
      break;
    }
    if (entry.expires < slot->expires) slot = &entry;
  }
  std::snprintf(slot->callsign, sizeof(slot->callsign), "%s", callsign);
  slot->times = times;
  const int64_t arrival = times.arrival.latest();
  slot->expires = now + (arrival > now ? std::clamp<int64_t>(arrival - now, 30 * 60, 12 * 3600) : 6 * 3600);
}

uint64_t reserveTimesRequest(uint64_t previous, int64_t now, unsigned dailyBudget) {
  const int64_t last = static_cast<int64_t>(previous >> 8);
  if (!dailyBudget || now <= 0 || (last && now - last < kTimesRequestSpacingS)) return 0;
  const unsigned used = now / 86400 == last / 86400 ? timesRequestsUsed(previous) : 0;
  if (used >= std::min(dailyBudget, kMaxTimesDailyBudget)) return 0;
  return (static_cast<uint64_t>(now) << 8) | (used + 1);
}

unsigned timesRequestsUsed(uint64_t record) { return record & 0xFF; }

}  // namespace fd
