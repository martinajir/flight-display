#include "fd_overhead.h"

#include <algorithm>
#include <cstring>

namespace fd {

namespace {

int findAircraft(const NearbyList& list, const char* hex) {
  for (int i = 0; i < list.count; ++i) {
    if (std::strcmp(list.items[i].hex, hex) == 0) return i;
  }
  return -1;
}

}  // namespace

bool OverheadAlert::qualifies(const Aircraft& ac) const {
  // Ground aircraft are already discarded by the parser.
  return ac.hex[0] && ac.hasAltitude && ac.altitudeFt < maxAltitudeFt_ && ac.distanceKm <= maxDistanceKm_;
}

bool OverheadAlert::observe(const NearbyList& list, uint64_t now) {
  if (aircraft()) {
    const int i = findAircraft(list, sample_.hex);
    nearby_ = i >= 0 && qualifies(list.items[i]);
    if (nearby_) {
      sample_ = list.items[i];
      seenAt_ = now;
    }
    return nearby_;
  }

  cooldowns_.erase(std::remove_if(cooldowns_.begin(), cooldowns_.end(),
                                  [now](const Cooldown& c) { return now >= c.until; }),
                   cooldowns_.end());
  for (int i = 0; i < list.count; ++i) {  // nearest first
    const Aircraft& ac = list.items[i];
    if (!qualifies(ac) || std::any_of(cooldowns_.begin(), cooldowns_.end(),
                                      [&ac](const Cooldown& c) { return c.hex == ac.hex; })) continue;
    sample_ = ac;
    shownAt_ = seenAt_ = now;
    nearby_ = true;
    return true;
  }
  return false;
}

void OverheadAlert::close(uint64_t now) {
  cooldowns_.push_back({sample_.hex, now + cooldownMs_});
  sample_.hex[0] = '\0';
}

bool OverheadAlert::expire(uint64_t now, uint32_t staleAfterMs) {
  if (!aircraft() || now - shownAt_ < minDisplayMs_ || (nearby_ && now - seenAt_ <= staleAfterMs)) {
    return false;
  }
  close(now);
  return true;
}

int OverheadAlert::dismiss(const NearbyList& list, uint64_t now) {
  if (!aircraft()) return -1;
  const int highlight = findAircraft(list, sample_.hex);
  close(now);
  return highlight;
}

}  // namespace fd
