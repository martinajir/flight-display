#include "fd_adsb_parser.h"

#include <cctype>
#include <cmath>
#include <cstring>

#include "fd_daily_stats.h"
#include "fd_geo.h"

namespace fd {

namespace {

void copyStr(char* dest, size_t destSize, const char* src) {
  if (destSize == 0) return;
  if (!src) src = "";
  size_t n = std::strlen(src);
  if (n >= destSize) n = destSize - 1;
  std::memcpy(dest, src, n);
  dest[n] = '\0';
}

void copyTrimmed(char* dest, size_t destSize, const char* src) {
  if (!src) src = "";
  while (*src == ' ') ++src;
  copyStr(dest, destSize, src);
  for (int i = static_cast<int>(std::strlen(dest)) - 1; i >= 0 && dest[i] == ' '; --i) dest[i] = '\0';
}

// Strict ordering for nearest-first with a deterministic tie-break.
bool closer(const Aircraft& a, const Aircraft& b) {
  if (a.distanceKm != b.distanceKm) return a.distanceKm < b.distanceKm;
  return std::strcmp(a.hex, b.hex) < 0;
}

void insertSorted(NearbyList& out, const Aircraft& ac) {
  int pos = out.count;
  while (pos > 0 && closer(ac, out.items[pos - 1])) --pos;
  if (pos >= kMaxAircraft) return;
  int last = out.count < kMaxAircraft ? out.count : kMaxAircraft - 1;
  for (int i = last; i > pos; --i) out.items[i] = out.items[i - 1];
  out.items[pos] = ac;
  if (out.count < kMaxAircraft) ++out.count;
}

}  // namespace

void buildAdsbFilter(JsonDocument& filter) {
  filter.clear();
  JsonObject ac = filter["ac"].add<JsonObject>();
  for (const char* key : {"hex", "flight", "r", "t", "alt_baro", "alt_geom", "gs", "track", "lat", "lon",
                          "seen_pos", "seen"}) {
    ac[key] = true;
  }
  filter["now"] = true;
}

bool normaliseCallsign(const char* raw, char* dest, int destSize) {
  if (destSize <= 0) return false;
  dest[0] = '\0';
  if (!raw) return false;
  char tmp[16];
  copyTrimmed(tmp, sizeof(tmp), raw);
  const size_t len = std::strlen(tmp);
  if (len < 2 || len > 8 || static_cast<int>(len) >= destSize) return false;
  for (size_t i = 0; i < len; ++i) {
    const unsigned char c = static_cast<unsigned char>(tmp[i]);
    if (!std::isalnum(c)) return false;
    tmp[i] = static_cast<char>(std::toupper(c));
  }
  copyStr(dest, static_cast<size_t>(destSize), tmp);
  return true;
}

ParseStats extractNearby(JsonVariantConst root, const FilterOptions& opts, NearbyList& out, DailyStats* daily) {
  out.clear();
  ParseStats stats;
  JsonArrayConst list = root["ac"].as<JsonArrayConst>();
  if (list.isNull()) {
    // Some readsb front-ends omit "ac" or send null for an empty result. A numeric "now"
    // timestamp still marks it as a genuine (empty) API response rather than garbage.
    stats.valid = root["now"].is<double>();
    return stats;
  }
  stats.valid = true;

  for (JsonObjectConst obj : list) {
    ++stats.raw;
    if (obj["alt_baro"].is<const char*>()) {
      // readsb reports "ground" for surface positions.
      ++stats.rejectedGround;
      continue;
    }
    if (!obj["lat"].is<double>() || !obj["lon"].is<double>()) {
      ++stats.rejectedNoPosition;
      continue;
    }
    const double lat = obj["lat"].as<double>();
    const double lon = obj["lon"].as<double>();
    if (!isValidLatLon(lat, lon)) {
      ++stats.rejectedNoPosition;
      continue;
    }
    float age = 0;
    if (obj["seen_pos"].is<float>()) {
      age = obj["seen_pos"].as<float>();
    } else if (obj["seen"].is<float>()) {
      age = obj["seen"].as<float>();
    }
    if (!std::isfinite(age) || age < 0 || age > opts.maxPositionAgeS) {
      ++stats.rejectedStale;
      continue;
    }
    const double dist = distanceKm(opts.homeLat, opts.homeLon, lat, lon);
    if (!(dist <= opts.radiusKm)) {
      ++stats.rejectedOutside;
      continue;
    }

    Aircraft ac;
    copyStr(ac.hex, sizeof(ac.hex), obj["hex"] | "");
    for (char* p = ac.hex; *p; ++p) *p = static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
    normaliseCallsign(obj["flight"] | "", ac.callsign, sizeof(ac.callsign));
    copyTrimmed(ac.registration, sizeof(ac.registration), obj["r"] | "");
    copyTrimmed(ac.typeCode, sizeof(ac.typeCode), obj["t"] | "");
    if (obj["alt_baro"].is<double>()) {
      ac.hasAltitude = true;
      ac.altitudeFt = static_cast<int32_t>(std::lround(obj["alt_baro"].as<double>()));
    } else if (obj["alt_geom"].is<double>()) {
      ac.hasAltitude = true;
      ac.altitudeFt = static_cast<int32_t>(std::lround(obj["alt_geom"].as<double>()));
    }
    if (obj["gs"].is<float>()) {
      ac.hasGroundSpeed = true;
      ac.groundSpeedKt = obj["gs"].as<float>();
    }
    if (obj["track"].is<float>()) {
      ac.hasTrack = true;
      ac.trackDeg = obj["track"].as<float>();
    }
    ac.lat = lat;
    ac.lon = lon;
    ac.positionAgeS = age;
    ac.distanceKm = dist;
    ac.bearingDeg = bearingDeg(opts.homeLat, opts.homeLon, lat, lon);

    ++out.totalInRadius;
    if (daily) daily->observe(ac);
    insertSorted(out, ac);
  }
  return stats;
}

}  // namespace fd
