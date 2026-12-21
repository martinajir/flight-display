#pragma once

#include <cstdint>

namespace fd {

constexpr int kMaxAircraft = 40;  // kept per snapshot, nearest first (all drawn on the map)
constexpr int kMaxListed = 6;     // overview: 1 hero + up to 5 in the side list

struct Aircraft {
  char hex[8] = "";        // ICAO 24-bit address, lower case (may start with '~' for non-ICAO)
  char callsign[9] = "";   // trimmed, upper case, may be empty
  char registration[12] = "";
  char typeCode[8] = "";   // ICAO type designator, e.g. "A320"
  bool hasAltitude = false;
  int32_t altitudeFt = 0;  // barometric if available, else geometric
  bool hasGroundSpeed = false;
  float groundSpeedKt = 0;
  bool hasTrack = false;
  float trackDeg = 0;
  double lat = 0;
  double lon = 0;
  float positionAgeS = 0;
  double distanceKm = 0;   // from configured home location
  double bearingDeg = 0;   // from home to aircraft
};

// Nearest-first aircraft within the configured radius. About 4 KB: never create temporaries
// of it on the 8-16 KB loop task stack (e.g. `list = NearbyList()`); use clear().
struct NearbyList {
  Aircraft items[kMaxAircraft];
  int count = 0;          // number of entries in items (<= kMaxAircraft)
  int totalInRadius = 0;  // all valid airborne aircraft within radius (may exceed count)

  void clear() {
    count = 0;
    totalInRadius = 0;
  }
};

struct FilterOptions {
  double homeLat = 0;
  double homeLon = 0;
  double radiusKm = 15.0;
  float maxPositionAgeS = 60.0f;  // drop aircraft whose last position is older than this
};

}  // namespace fd
