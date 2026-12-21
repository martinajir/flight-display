#include "fd_trail.h"

#include <cstring>

namespace fd {

Trail* TrailStore::findSlot(const char* hex) {
  for (Trail& t : trails_) {
    if (t.hex[0] && std::strcmp(t.hex, hex) == 0) return &t;
  }
  return nullptr;
}

const Trail* TrailStore::find(const char* hex) const {
  return hex && hex[0] ? const_cast<TrailStore*>(this)->findSlot(hex) : nullptr;
}

void TrailStore::update(const NearbyList& list, uint64_t nowMs) {
  for (Trail& t : trails_) {
    if (t.hex[0] && nowMs - t.lastSeenMs > expireMs_) t = Trail();
  }
  // Two passes: refresh known aircraft first, so a newcomer can only take the slot of an
  // aircraft missing from this snapshot.
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = 0; i < list.count; ++i) {
      const Aircraft& ac = list.items[i];
      if (!ac.hex[0]) continue;
      Trail* t = findSlot(ac.hex);
      if (pass == 0 ? !t : t != nullptr) continue;
      if (!t) {
        t = &trails_[0];
        for (Trail& s : trails_) {
          if (!s.hex[0]) {
            t = &s;
            break;
          }
          if (s.lastSeenMs < t->lastSeenMs) t = &s;
        }
        *t = Trail();
        std::strncpy(t->hex, ac.hex, sizeof(t->hex) - 1);
      }
      t->lastSeenMs = nowMs;
      const PolarPoint p{static_cast<float>(ac.distanceKm), static_cast<float>(ac.bearingDeg)};
      if (t->count > 0) {
        const PolarPoint& last = t->points[t->count - 1];
        if (last.distanceKm == p.distanceKm && last.bearingDeg == p.bearingDeg) continue;
      }
      if (t->count == kTrailPoints) {
        std::memmove(t->points, t->points + 1, sizeof(PolarPoint) * (kTrailPoints - 1));
        --t->count;
      }
      t->points[t->count++] = p;
    }
  }
}

}  // namespace fd
