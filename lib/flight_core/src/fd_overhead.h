#pragma once

#include <string>
#include <vector>

#include "fd_aircraft.h"

namespace fd {

class OverheadAlert {
 public:
  OverheadAlert(double maxDistanceKm, int32_t maxAltitudeFt, uint32_t minDisplayMs, uint32_t cooldownMs)
      : maxDistanceKm_(maxDistanceKm), maxAltitudeFt_(maxAltitudeFt),
        minDisplayMs_(minDisplayMs), cooldownMs_(cooldownMs) {}

  const Aircraft* aircraft() const { return sample_.hex[0] ? &sample_ : nullptr; }
  // Only call on successful polls. True if the displayed sample was added or updated.
  bool observe(const NearbyList& list, uint64_t now);
  bool expire(uint64_t now, uint32_t staleAfterMs);
  // Returns the alert aircraft's index, or -1 if it is no longer in the list.
  int dismiss(const NearbyList& list, uint64_t now);

 private:
  struct Cooldown {
    std::string hex;
    uint64_t until;
  };

  bool qualifies(const Aircraft& ac) const;
  void close(uint64_t now);

  double maxDistanceKm_;
  int32_t maxAltitudeFt_;
  uint32_t minDisplayMs_, cooldownMs_;
  Aircraft sample_;
  uint64_t shownAt_ = 0, seenAt_ = 0;
  bool nearby_ = false;
  std::vector<Cooldown> cooldowns_;
};

}  // namespace fd
