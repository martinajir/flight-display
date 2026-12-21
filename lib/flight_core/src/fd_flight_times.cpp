#include "fd_flight_times.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace fd {
namespace {

int64_t timestamp(JsonVariantConst field) {
  const int64_t value = field.as<int64_t>();
  return value > 0 && value <= 253402300799LL ? value : 0;
}

void readClock(JsonVariantConst field, char (&out)[6]) {
  const char* dateTime = field | "";
  if (std::strlen(dateTime) != 16 || dateTime[4] != '-' || dateTime[7] != '-' || dateTime[10] != ' ' ||
      dateTime[13] != ':') return;
  for (int i : {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15}) {
    if (dateTime[i] < '0' || dateTime[i] > '9') return;
  }
  if ((dateTime[11] - '0') * 10 + dateTime[12] - '0' > 23 || dateTime[14] > '5') return;
  std::memcpy(out, dateTime + 11, 5);
}

FlightTime makeTime(JsonVariantConst flight, bool departure) {
  FlightTime time;
  readClock(flight[departure ? "dep_time" : "arr_time"], time.scheduled);
  readClock(flight[departure ? "dep_estimated" : "arr_estimated"], time.estimated);
  readClock(flight[departure ? "dep_actual" : "arr_actual"], time.actual);
  time.delayMinutes = flight[departure ? "dep_delayed" : "arr_delayed"].as<int>();
  return time;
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
  out.departure = makeTime(flight, true);
  out.arrival = makeTime(flight, false);
  out.arrivalEpoch = timestamp(flight["arr_actual_ts"]);
  if (!out.arrivalEpoch) out.arrivalEpoch = timestamp(flight["arr_estimated_ts"]);
  if (!out.arrivalEpoch) out.arrivalEpoch = timestamp(flight["arr_time_ts"]);
  if (out.departure.available() || out.arrival.available()) return TimesResult::Found;
  out.arrivalEpoch = 0;
  return TimesResult::Missing;
}

std::string formatFlightTime(const char* label, const FlightTime& time) {
  if (!time.available()) return {};
  std::string line = label;
  auto append = [&](const char* clock, const char* suffix) {
    if (!*clock) return;
    line += line.size() == std::strlen(label) ? " " : "/";
    line += clock;
    line += suffix;
  };
  append(time.scheduled, "");
  if (std::strcmp(time.estimated, time.actual) != 0) append(time.estimated, "e");
  append(time.actual, "a");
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
  const int64_t arrival = times.arrivalEpoch;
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
