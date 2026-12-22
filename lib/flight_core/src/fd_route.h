#pragma once

#include <ArduinoJson.h>

#include <cstdint>

namespace fd {

struct RouteInfo {
  char flightIata[9] = "";  // IATA flight number, e.g. "BA352" (empty if unknown)
  char airline[40] = "";
  char originIata[5] = "";   // falls back to ICAO code if no IATA code
  char originCity[32] = "";
  char destIata[5] = "";
  char destCity[32] = "";
  bool hasDestPos = false;  // destination airport position, for the radar
  double destLat = 0, destLon = 0;
};

enum class RouteParse : uint8_t {
  Found,     // HTTP 200 with a flightroute
  NotFound,  // HTTP 404 "unknown callsign" (a definitive miss)
  Error,     // anything else: transient/unknown, retry later with backoff
};

// Interprets an api.adsbdb.com /v0/callsign/{callsign} response.
RouteParse interpretAdsbdbRoute(int httpStatus, JsonVariantConst root, RouteInfo& out);

template <typename TInput>
RouteParse parseAdsbdbRoute(int httpStatus, TInput&& input, RouteInfo& out) {
  out = RouteInfo();
  if (httpStatus == 404) return RouteParse::NotFound;
  if (httpStatus != 200) return RouteParse::Error;
  JsonDocument doc;
  if (deserializeJson(doc, input, DeserializationOption::NestingLimit(6))) return RouteParse::Error;
  return interpretAdsbdbRoute(httpStatus, doc.as<JsonVariantConst>(), out);
}

// Copies UTF-8 text without splitting a multi-byte sequence.
void copyUtf8(char* dest, int destSize, const char* src);

// Small LRU cache of callsign -> route lookups, including definitive misses, so the
// same callsign is not looked up again for hours. Transient failures are not cached
// here; the caller backs off the whole service instead. Times are monotonic ms.
class RouteCache {
 public:
  static constexpr int kCapacity = 24;
  static constexpr uint64_t kFoundTtlMs = 12ULL * 3600 * 1000;
  static constexpr uint64_t kMissTtlMs = 6ULL * 3600 * 1000;

  // True if no unexpired entry (hit or miss) exists for callsign.
  bool shouldFetch(const char* callsign, uint64_t nowMs) const;
  // Cached route if a non-expired positive entry exists, else nullptr.
  const RouteInfo* find(const char* callsign, uint64_t nowMs);

  void recordFound(const char* callsign, const RouteInfo& route, uint64_t nowMs);
  void recordNotFound(const char* callsign, uint64_t nowMs);

 private:
  struct Entry {
    char callsign[9] = "";
    bool found = false;
    uint64_t expiresMs = 0;
    uint64_t lastUsedMs = 0;
    RouteInfo route;
  };
  Entry* lookup(const char* callsign);
  const Entry* lookup(const char* callsign) const;
  Entry& slotFor(const char* callsign, uint64_t nowMs);

  Entry entries_[kCapacity];
};

}  // namespace fd
