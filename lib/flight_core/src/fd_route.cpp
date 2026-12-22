#include "fd_route.h"

#include <cstring>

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

void airportCode(JsonVariantConst airport, char* dest, int destSize) {
  const char* iata = airport["iata_code"] | "";
  if (*iata) {
    copyUtf8(dest, destSize, iata);
  } else {
    copyUtf8(dest, destSize, airport["icao_code"] | "");
  }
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
  copyUtf8(out.flightIata, sizeof(out.flightIata), fr["callsign_iata"] | "");
  copyUtf8(out.airline, sizeof(out.airline), fr["airline"]["name"] | "");
  airportCode(origin, out.originIata, sizeof(out.originIata));
  copyUtf8(out.originCity, sizeof(out.originCity), origin["municipality"] | "");
  airportCode(dest, out.destIata, sizeof(out.destIata));
  copyUtf8(out.destCity, sizeof(out.destCity), dest["municipality"] | "");
  if (dest["latitude"].is<double>() && dest["longitude"].is<double>()) {
    out.destLat = dest["latitude"];
    out.destLon = dest["longitude"];
    out.hasDestPos = isValidLatLon(out.destLat, out.destLon);
  }
  if (!out.originIata[0] || !out.destIata[0]) return RouteParse::NotFound;
  return RouteParse::Found;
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

void RouteCache::recordNotFound(const char* callsign, uint64_t nowMs) {
  Entry& e = slotFor(callsign, nowMs);
  e.found = false;
  e.expiresMs = nowMs + kMissTtlMs;
}

}  // namespace fd