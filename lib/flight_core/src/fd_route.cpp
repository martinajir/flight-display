#include "fd_route.h"

#include <cstring>
#include <string>

#include "fd_geo.h"

namespace fd {

void copyUtf8(char* dest, int destSize, const char* src) {
  if (destSize <= 0) return;
  if (!src) src = "";
  int n = static_cast<int>(std::strlen(src));
  if (n >= destSize) {
    n = destSize - 1;
    // Back up over UTF-8 continuation bytes, then drop the incomplete lead byte.
    while (n > 0 && (static_cast<unsigned char>(src[n]) & 0xC0) == 0x80) --n;
  }
  std::memcpy(dest, src, static_cast<size_t>(n));
  dest[n] = '\0';
}

namespace {

void airportCode(JsonVariantConst airport, const char* iataKey, const char* icaoKey, char* dest, int destSize) {
  const char* iata = airport[iataKey] | "";
  copyUtf8(dest, destSize, *iata ? iata : (airport[icaoKey] | ""));
}

void destinationPos(JsonVariantConst dest, RouteInfo& out) {
  if (!dest["latitude"].is<double>() || !dest["longitude"].is<double>()) return;
  out.destLat = dest["latitude"];
  out.destLon = dest["longitude"];
  out.hasDestPos = isValidLatLon(out.destLat, out.destLon);
}

// hexdb has no city, so shorten the airport name ("Heathrow Airport" -> "Heathrow",
// "Malta International Airport (Luqa Airport)" -> "Malta International"); else the region.
void hexdbCity(JsonVariantConst airport, char* dest, int destSize) {
  std::string name = airport["name"] | "";
  name = name.substr(0, name.find(" ("));
  const std::string suffix = " Airport";
  if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
    name.resize(name.size() - suffix.size());
  }
  copyUtf8(dest, destSize, name.empty() ? (airport["region"] | "") : name.c_str());
}

}  // namespace

RouteParse interpretAdsbdbRoute(int httpStatus, JsonVariantConst root, RouteInfo& out) {
  out = RouteInfo();
  if (httpStatus == 404) return RouteParse::NotFound;
  if (httpStatus != 200) return RouteParse::Error;
  JsonVariantConst fr = root["response"]["flightroute"];
  if (!fr.is<JsonObjectConst>()) {
    if (root["response"].is<const char*>()) return RouteParse::NotFound;
    return RouteParse::Error;
  }
  JsonVariantConst origin = fr["origin"];
  JsonVariantConst dest = fr["destination"];
  if (!origin.is<JsonObjectConst>() || !dest.is<JsonObjectConst>()) return RouteParse::NotFound;
  copyUtf8(out.airline, sizeof(out.airline), fr["airline"]["name"] | "");
  airportCode(origin, "iata_code", "icao_code", out.originIata, sizeof(out.originIata));
  copyUtf8(out.originCity, sizeof(out.originCity), origin["municipality"] | "");
  airportCode(dest, "iata_code", "icao_code", out.destIata, sizeof(out.destIata));
  copyUtf8(out.destCity, sizeof(out.destCity), dest["municipality"] | "");
  destinationPos(dest, out);
  if (!out.originIata[0] || !out.destIata[0]) return RouteParse::NotFound;
  return RouteParse::Found;
}

RouteParse interpretHexdbRoute(int httpStatus, JsonVariantConst root, RouteInfo& out) {
  out = RouteInfo();
  if (httpStatus == 404) return RouteParse::NotFound;
  if (httpStatus != 200) return RouteParse::Error;
  JsonVariantConst origin = root["origin"];
  JsonVariantConst dest = root["destination"];
  if (!origin.is<JsonObjectConst>() || !dest.is<JsonObjectConst>()) return RouteParse::NotFound;
  out.fromHexdb = true;
  airportCode(origin, "iata", "icao", out.originIata, sizeof(out.originIata));
  hexdbCity(origin, out.originCity, sizeof(out.originCity));
  airportCode(dest, "iata", "icao", out.destIata, sizeof(out.destIata));
  hexdbCity(dest, out.destCity, sizeof(out.destCity));
  destinationPos(dest, out);
  if (!out.originIata[0] || !out.destIata[0]) return RouteParse::NotFound;
  return RouteParse::Found;
}

bool lookupRoute(const char* callsign, uint64_t nowMs, RouteCache& cache, SourceGate& adsbdb, SourceGate& hexdb,
                 RouteFetcher fetch) {
  if (!adsbdb.ready(nowMs)) return false;
  RouteInfo info;
  uint32_t retryAfterMs = 0;
  adsbdb.onAttempt(nowMs);
  RouteParse r = fetch(RouteSource::Adsbdb, callsign, info, retryAfterMs);
  if (r == RouteParse::Error) {
    adsbdb.onFailure(nowMs, retryAfterMs);
    return true;
  }
  adsbdb.onSuccess();
  if (r == RouteParse::NotFound) {
    if (hexdb.ready(nowMs)) {
      retryAfterMs = 0;
      hexdb.onAttempt(nowMs);
      r = fetch(RouteSource::Hexdb, callsign, info, retryAfterMs);
      if (r == RouteParse::Error) {
        hexdb.onFailure(nowMs, retryAfterMs);
      } else {
        hexdb.onSuccess();
      }
    } else {
      r = RouteParse::Error;
    }
  }
  if (r == RouteParse::Found) {
    cache.recordFound(callsign, info, nowMs);
  } else if (r == RouteParse::NotFound) {
    cache.recordNotFound(callsign, nowMs);  // adsbdb and hexdb both have no route
  } else {
    // adsbdb has no route but hexdb could not answer: not a double miss, so only hold off
    // this callsign until hexdb may be asked again (adsbdb is not re-asked meanwhile).
    cache.recordNotFound(callsign, nowMs, hexdb.nextAllowedMs() - nowMs);
  }
  return true;
}

RouteCache::Entry* RouteCache::lookup(const char* callsign) {
  if (!callsign || !*callsign) return nullptr;
  for (Entry& e : entries_) {
    if (std::strcmp(e.callsign, callsign) == 0) return &e;
  }
  return nullptr;
}

const RouteCache::Entry* RouteCache::lookup(const char* callsign) const {
  return const_cast<RouteCache*>(this)->lookup(callsign);
}

RouteCache::Entry& RouteCache::slotFor(const char* callsign, uint64_t nowMs) {
  Entry* e = lookup(callsign);
  if (!e) {
    e = &entries_[0];
    for (Entry& cand : entries_) {
      if (!cand.callsign[0]) {
        e = &cand;
        break;
      }
      if (cand.lastUsedMs < e->lastUsedMs) e = &cand;
    }
    *e = Entry();
    copyUtf8(e->callsign, sizeof(e->callsign), callsign);
  }
  e->lastUsedMs = nowMs;
  return *e;
}

bool RouteCache::shouldFetch(const char* callsign, uint64_t nowMs) const {
  if (!callsign || !*callsign) return false;
  const Entry* e = lookup(callsign);
  return !e || nowMs >= e->expiresMs;
}

const RouteInfo* RouteCache::find(const char* callsign, uint64_t nowMs) {
  Entry* e = lookup(callsign);
  if (!e || !e->found || nowMs >= e->expiresMs) return nullptr;
  e->lastUsedMs = nowMs;
  return &e->route;
}

void RouteCache::recordFound(const char* callsign, const RouteInfo& route, uint64_t nowMs) {
  Entry& e = slotFor(callsign, nowMs);
  e.found = true;
  e.route = route;
  e.expiresMs = nowMs + kFoundTtlMs;
}

void RouteCache::recordNotFound(const char* callsign, uint64_t nowMs, uint64_t ttlMs) {
  Entry& e = slotFor(callsign, nowMs);
  e.found = false;
  e.expiresMs = nowMs + ttlMs;
}

}  // namespace fd