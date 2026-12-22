#include "fd_flight_times.h"

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

namespace fd {
namespace {

constexpr int64_t kTtlS = 6 * 3600;

// Copies HH:MM from "YYYY-MM-DD HH:MM".
void readClock(const char* dateTime, char (&out)[6]) {
  if (!dateTime || std::strlen(dateTime) != 16 || dateTime[13] != ':') return;
  for (int i : {11, 12, 14, 15}) {
    if (dateTime[i] < '0' || dateTime[i] > '9') return;
  }
  std::memcpy(out, dateTime + 11, 5);
}

}  // namespace

TimesResult parseFlightTimes(int status, const char* json, FlightTimes& out) {
  out = FlightTimes();
  if (status == 404) return TimesResult::Missing;
  if (status != 200 || !json) return TimesResult::Error;
  JsonDocument doc;
  if (deserializeJson(doc, json)) return TimesResult::Error;
  if (std::strcmp(doc["error"]["code"] | "", "not_found") == 0) return TimesResult::Missing;
  const JsonVariantConst flight = doc["response"];
  if (!flight.is<JsonObjectConst>()) return TimesResult::Error;
  readClock(flight["dep_time"].as<const char*>(), out.dep);
  readClock(flight["arr_time"].as<const char*>(), out.arr);
  return out.dep[0] || out.arr[0] ? TimesResult::Found : TimesResult::Missing;
}

const FlightTimes* FlightTimesCache::find(const char* callsign, int64_t now) const {
  for (const Entry& entry : entries_) {
    if (entry.expires > now && std::strcmp(entry.callsign, callsign) == 0) return &entry.times;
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
  slot->expires = now + kTtlS;
  slot->times = times;
}

}  // namespace fd