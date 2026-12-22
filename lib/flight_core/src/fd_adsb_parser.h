#pragma once

#include <ArduinoJson.h>

#include "fd_aircraft.h"

namespace fd {

class DailyStats;

struct ParseStats {
  // True for a well-formed readsb response (the aircraft list may legitimately be empty);
  // false for malformed/truncated JSON or a body without an "ac" array.
  bool valid = false;
  int raw = 0;
  int rejectedGround = 0;
  int rejectedNoPosition = 0;
  int rejectedStale = 0;
  int rejectedOutside = 0;
};

// Builds an ArduinoJson filter that keeps only the readsb fields we use.
// Shared by adsb.fi (/api/v3/lat/../lon/../dist/..) and adsb.lol (/v2/point/..), which
// both return {"ac":[...], "now":..., "msg":...} with readsb aircraft objects.
void buildAdsbFilter(JsonDocument& filter);

// Validates, filters (airborne, fresh valid position, within exact radius) and sorts
// nearest-first into out. Daily stats, if supplied, also see aircraft beyond the list limit.
ParseStats extractNearby(JsonVariantConst root, const FilterOptions& opts, NearbyList& out,
                         DailyStats* daily = nullptr);

// Normalises a raw readsb "flight" value: trims spaces, upper-cases.
// Returns false (and empty dest) if the result is not a plausible callsign [A-Z0-9]{2,8}.
bool normaliseCallsign(const char* raw, char* dest, int destSize);

// Parses a JSON body (const char*, std::string, Arduino Stream, ...) and extracts.
template <typename TInput>
ParseStats parseAdsbResponse(TInput&& input, const FilterOptions& opts, NearbyList& out, DailyStats* daily = nullptr) {
  JsonDocument filter;
  buildAdsbFilter(filter);
  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, input, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(6));
  if (err) {
    out.clear();
    return ParseStats();
  }
  return extractNearby(doc.as<JsonVariantConst>(), opts, out, daily);
}

}  // namespace fd
