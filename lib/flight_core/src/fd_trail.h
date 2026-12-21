#pragma once

#include <cstdint>

#include "fd_aircraft.h"

namespace fd {

constexpr int kTrailPoints = 12;  // about 6 minutes at the default 30 s poll interval

// A position relative to home, as plotted on the radar.
struct PolarPoint {
  float distanceKm = 0;
  float bearingDeg = 0;
};

struct Trail {
  char hex[8] = "";  // empty when the slot is free
  uint64_t lastSeenMs = 0;
  int count = 0;  // points[0..count), oldest first
  PolarPoint points[kTrailPoints];
};

// Recent positions of the aircraft in the last few snapshots, keyed by ICAO hex.
// Fixed size (one slot per aircraft a snapshot can hold), so memory stays bounded.
class TrailStore {
 public:
  explicit TrailStore(uint32_t expireMs = 5 * 60 * 1000) : expireMs_(expireMs) {}

  // Adds each aircraft's current position (skipping unchanged ones) and drops trails of
  // aircraft not seen for expireMs.
  void update(const NearbyList& list, uint64_t nowMs);

  const Trail* find(const char* hex) const;  // nullptr if not tracked

 private:
  Trail* findSlot(const char* hex);
  Trail trails_[kMaxAircraft];
  uint32_t expireMs_;
};

}  // namespace fd
