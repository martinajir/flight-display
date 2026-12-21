#pragma once

#include <ArduinoJson.h>

#include <cstdint>

#include "fd_scheduler.h"

namespace fd {

struct RouteInfo {
  char airline[40] = "";
  char originIata[5] = "";   // falls back to ICAO code if no IATA code
  char originCity[32] = "";
  char destIata[5] = "";
  char destCity[32] = "";
  bool hasDestPos = false;  // destination airport position, for the radar
  double destLat = 0, destLon = 0;
  bool fromHexdb = false;   // source, for the footer credit (else adsbdb)
};

enum class RouteParse : uint8_t {
  Found,     // HTTP 200 with a usable route
  NotFound,  // a definitive "no route" (404, or no usable airports)
  Error,     // anything else: transient/unknown, retry later with backoff
};

// Interprets an api.adsbdb.com /v0/callsign/{callsign} response.
RouteParse interpretAdsbdbRoute(int httpStatus, JsonVariantConst root, RouteInfo& out);
// Interprets a hexdb.io /api/v2/routes/{callsign} response.
RouteParse interpretHexdbRoute(int httpStatus, JsonVariantConst root, RouteInfo& out);

template <typename TInput>
RouteParse parseRoute(RouteParse (*interpret)(int, JsonVariantConst, RouteInfo&), int httpStatus, TInput&& input,
                      RouteInfo& out) {
  out = RouteInfo();
  if (httpStatus == 404) return RouteParse::NotFound;
  if (httpStatus != 200) return RouteParse::Error;
  JsonDocument doc;
  if (deserializeJson(doc, input, DeserializationOption::NestingLimit(6))) return RouteParse::Error;
  return interpret(httpStatus, doc.as<JsonVariantConst>(), out);
}
template <typename TInput>
RouteParse parseAdsbdbRoute(int httpStatus, TInput&& input, RouteInfo& out) {
  return parseRoute(interpretAdsbdbRoute, httpStatus, input, out);
}
template <typename TInput>
RouteParse parseHexdbRoute(int httpStatus, TInput&& input, RouteInfo& out) {
  return parseRoute(interpretHexdbRoute, httpStatus, input, out);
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
  void recordNotFound(const char* callsign, uint64_t nowMs, uint64_t ttlMs = kMissTtlMs);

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

enum class RouteSource : uint8_t { Adsbdb, Hexdb };
// Sends one lookup and parses it; sets retryAfterMs when the server asks to slow down.
using RouteFetcher = RouteParse (*)(RouteSource src, const char* callsign, RouteInfo& out, uint32_t& retryAfterMs);

// Looks up one callsign: adsbdb first, then hexdb only if adsbdb has no route for it. Hits
// and confirmed double misses are cached (usual TTLs). An adsbdb error backs off adsbdb and
// caches nothing. If adsbdb has no route but hexdb errors or is backing off, the callsign is
// only held off until hexdb may be asked again. Returns false (nothing sent) while adsbdb is
// backing off.
bool lookupRoute(const char* callsign, uint64_t nowMs, RouteCache& cache, SourceGate& adsbdb, SourceGate& hexdb,
                 RouteFetcher fetch);

}  // namespace fd
