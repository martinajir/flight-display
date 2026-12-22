#include "fd_screen_model.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "fd_geo.h"

namespace fd {

namespace {

const char kUnknown[] = "--";

std::string creditFor(DataSource s) {
  switch (s) {
    case DataSource::AdsbFi:
      return "Data: adsb.fi";
    case DataSource::AdsbLol:
      return "Data: adsb.lol (ODbL)";
    default:
      return "";
  }
}

int roundedTrack(const Aircraft& ac) {
  if (!ac.hasTrack) return -1;
  return (static_cast<int>(std::lround(ac.trackDeg / 10.0f)) * 10 % 360 + 360) % 360;
}

void fillHero(ScreenModel& m, const Aircraft& hero, const RouteInfo* route) {
  m.heroIdent = displayIdent(hero);
  if (route) {
    m.heroAirline = route->airline;
    m.originCode = route->originIata;
    m.originCity = route->originCity;
    m.destCode = route->destIata;
    m.destCity = route->destCity;
  }
  std::string aircraft = hero.typeCode;
  if (hero.registration[0] && hero.registration != m.heroIdent) {
    if (!aircraft.empty()) aircraft += "  ";
    aircraft += hero.registration;
  }
  m.heroAircraft = aircraft.empty() ? "Unknown aircraft" : aircraft;
  m.heroAlt = formatAltitude(hero);
  char buf[24];
  if (hero.hasGroundSpeed) {
    std::snprintf(buf, sizeof(buf), "%d kt", static_cast<int>(std::lround(hero.groundSpeedKt)));
    m.heroSpeed = buf;
  } else {
    m.heroSpeed = kUnknown;
  }
  m.heroDist = formatDistanceKm(hero.distanceKm);
  std::snprintf(buf, sizeof(buf), "%s %d\xC2\xB0", compassPoint(hero.bearingDeg),
                static_cast<int>(std::lround(hero.bearingDeg)) % 360);
  m.heroDir = buf;
}

void fillTimes(ScreenModel& m, const FlightTimes* times) {
  if (!times) return;
  if (times->dep[0]) m.heroDep = std::string("Dep ") + times->dep;
  if (times->arr[0]) m.heroArr = std::string("Arr ") + times->arr;
  if (times->dep[0] || times->arr[0]) {
    if (!m.credit.empty()) m.credit += " | ";
    m.credit += "Times: AirLabs (airport local)";
  }
}

}  // namespace

std::string formatRadiusKm(double km) {
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%g km", std::round(km * 10.0) / 10.0);
  return buf;
}

std::string formatThousands(long value) {
  char digits[24];
  std::snprintf(digits, sizeof(digits), "%ld", std::labs(value));
  std::string out;
  const int len = static_cast<int>(std::string(digits).size());
  for (int i = 0; i < len; ++i) {
    if (i > 0 && (len - i) % 3 == 0) out += ',';
    out += digits[i];
  }
  return value < 0 ? "-" + out : out;
}

std::string formatAltitude(const Aircraft& ac) {
  if (!ac.hasAltitude) return kUnknown;
  return formatThousands(ac.altitudeFt) + " ft";
}

std::string formatDistanceKm(double km) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%.1f km", km);
  return buf;
}

const char* displayIdent(const Aircraft& ac) {
  if (ac.callsign[0]) return ac.callsign;
  if (ac.registration[0]) return ac.registration;
  if (ac.hex[0]) return ac.hex;
  return "?";
}

std::string ScreenModel::contentKey(bool mapView) const {
  std::string k;
  auto add = [&k](const std::string& s) {
    k += s;
    k += '\x1f';
  };
  k += static_cast<char>('0' + static_cast<int>(kind));
  k += stale ? 'S' : 'F';
  if (blipCount > 0) k += std::to_string(blips[highlight].trackDeg);  // hero plane icon
  for (const std::string* s : {&headline, &detail, &heroIdent, &heroAirline, &originCode, &originCity, &destCode,
                               &destCity, &heroAircraft, &heroAlt, &heroSpeed, &heroDist, &heroDir, &listHeader,
                               &banner, &credit, &heroDep, &heroArr}) {
    add(*s);
  }
  for (int i = 0; i < rowCount; ++i) {
    add(rows[i].ident);
    add(rows[i].origin);
    add(rows[i].dest);
    add(rows[i].type);
    add(rows[i].alt);
    add(rows[i].dist);
  }
  if (rowCount > 0) k += static_cast<char>('0' + highlightedRow);
  if (mapView && kind != Kind::Overhead) {
    k += 'M';
    k += std::to_string(highlight);
    // Roughly one-pixel resolution on the radar, for the planes and the hero's trail.
    auto addPos = [&](float distKm, float bearingDeg, const std::string& extra) {
      add(std::to_string(std::lround(distKm / radiusKm * 100)) + "/" + std::to_string(std::lround(bearingDeg)) + extra);
    };
    for (int i = 0; i < blipCount; ++i) {
      addPos(blips[i].distanceKm, blips[i].bearingDeg, "/" + std::to_string(blips[i].trackDeg));
    }
    k += 'T';
    for (int i = 0; i < trailCount; ++i) addPos(trail[i].distanceKm, trail[i].bearingDeg, "");
    if (hasDestination) {
      k += 'D';
      addPos(std::min(destDistanceKm, static_cast<float>(radiusKm * 2)), destBearingDeg, "");
    }
  }
  return k;
}

const Aircraft* heroAircraft(const AppStatus& st) {
  const NearbyList& list = st.snapshot;
  if (list.count == 0) return nullptr;
  return &list.items[st.highlighted >= 0 && st.highlighted < list.count ? st.highlighted : 0];
}

void replaceSnapshot(AppStatus& st, const NearbyList& list) {
  const Aircraft* previous = heroAircraft(st);
  st.highlighted = 0;
  bool kept = false;
  if (previous && previous->hex[0]) {
    for (int i = 0; i < list.count; ++i) {
      if (std::strcmp(previous->hex, list.items[i].hex) == 0) {
        st.highlighted = i;
        kept = true;
        break;
      }
    }
  }
  st.userSelected = st.userSelected && kept;
  st.snapshot = list;
}

int firstListed(const AppStatus& st) {
  const int hero = st.highlighted >= 0 && st.highlighted < st.snapshot.count ? st.highlighted : 0;
  return std::max(0, hero - kMaxListed + 1);
}

void stepHighlight(AppStatus& st, int steps) {
  const int count = st.snapshot.count;
  if (count <= 0) return;
  st.highlighted = (st.highlighted + steps % count + count) % count;
  st.userSelected = true;
}

ScreenModel buildScreenModel(const AppStatus& st) {
  ScreenModel m;
  const std::string radius = formatRadiusKm(st.radiusKm);

  if (!st.hasSnapshot) {
    m.kind = ScreenModel::Kind::Waiting;
    if (!st.wifiConnected) {
      m.headline = "Connecting to Wi-Fi";
      m.detail = st.lastError[0] ? st.lastError : "Check SSID/password in include/secrets.h";
    } else if (st.lastError[0]) {
      m.headline = "No flight data yet";
      m.detail = st.lastError;
    } else {
      m.headline = "Looking for aircraft";
      m.detail = "within " + radius;
    }
    return m;
  }

  m.stale = st.nowMs > st.snapshotMs && st.nowMs - st.snapshotMs > st.staleAfterMs;
  m.credit = creditFor(st.snapshotSource);
  if (st.snapshotTime[0]) m.updated = std::string("Updated ") + st.snapshotTime;
  if (m.stale) {
    m.banner = "STALE";
    if (st.snapshotTime[0]) {
      m.banner += std::string(" - last data ") + st.snapshotTime;
    } else {
      char buf[32];
      std::snprintf(buf, sizeof(buf), " - last data %lu min ago",
                    static_cast<unsigned long>((st.nowMs - st.snapshotMs) / 60000ULL));
      m.banner += buf;
    }
    if (!st.wifiConnected) {
      m.banner += " - Wi-Fi down";
    } else if (st.lastError[0]) {
      m.banner += std::string(" - ") + st.lastError;
    }
  }

  const NearbyList& list = st.snapshot;
  if (list.count == 0) {
    m.kind = ScreenModel::Kind::Empty;
    if (m.stale) {
      m.headline = "No current data";
      m.detail = st.snapshotTime[0] ? std::string("Last check at ") + st.snapshotTime + " found no aircraft"
                                    : std::string("Last check found no aircraft");
    } else {
      m.headline = "Clear skies";
      m.detail = "No aircraft within " + radius;
      if (st.lastSeenCallsign[0]) {
        m.detail += std::string(" - last: ") + st.lastSeenCallsign;
        if (st.lastSeenTime[0]) m.detail += std::string(" at ") + st.lastSeenTime;
      }
    }
    return m;
  }

  m.kind = ScreenModel::Kind::Flights;
  const Aircraft& hero = *heroAircraft(st);
  m.highlight = static_cast<int>(&hero - list.items);
  const RouteInfo* heroRoute = st.routes[m.highlight];
  fillHero(m, hero, heroRoute);
  if (heroRoute && heroRoute->hasDestPos) {
    m.hasDestination = true;
    m.destBearingDeg = static_cast<float>(bearingDeg(hero.lat, hero.lon, heroRoute->destLat, heroRoute->destLon));
    m.destDistanceKm = static_cast<float>(distanceKm(hero.lat, hero.lon, heroRoute->destLat, heroRoute->destLon));
  }

  char header[48];
  if (list.totalInRadius <= 1) {
    std::snprintf(header, sizeof(header), "No others within %s", radius.c_str());
  } else {
    std::snprintf(header, sizeof(header), "%d aircraft within %s", list.totalInRadius, radius.c_str());
  }
  m.listHeader = header;
  const int first = firstListed(st);
  m.highlightedRow = m.highlight - first;
  bool anyRoute = false;
  for (int i = first; i < list.count && m.rowCount < kMaxListed; ++i) {
    const Aircraft& ac = list.items[i];
    ScreenRow& r = m.rows[m.rowCount++];
    r.ident = displayIdent(ac);
    if (const RouteInfo* route = st.routes[i]) {
      r.origin = route->originIata;
      r.dest = route->destIata;
      anyRoute = true;
    }
    r.type = ac.typeCode[0] ? ac.typeCode : kUnknown;
    r.alt = formatAltitude(ac);
    r.dist = formatDistanceKm(ac.distanceKm);
  }
  if (anyRoute) m.credit += " | Routes: adsbdb.com";
  fillTimes(m, st.heroTimes);
  m.radiusKm = st.radiusKm;
  for (int i = 0; i < list.count; ++i) {
    MapBlip& b = m.blips[m.blipCount++];
    b.distanceKm = static_cast<float>(list.items[i].distanceKm);
    b.bearingDeg = static_cast<float>(list.items[i].bearingDeg);
    b.trackDeg = roundedTrack(list.items[i]);
  }
  if (st.heroTrail) {
    m.trailCount = st.heroTrail->count;
    for (int i = 0; i < m.trailCount; ++i) m.trail[i] = st.heroTrail->points[i];
  }
  return m;
}

ScreenModel buildOverheadModel(const Aircraft& ac, const RouteInfo* route, DataSource source,
                              const char* snapshotTime) {
  ScreenModel m;
  m.kind = ScreenModel::Kind::Overhead;
  fillHero(m, ac, route);
  m.blips[0].trackDeg = roundedTrack(ac);
  m.blipCount = 1;
  m.credit = creditFor(source);
  if (route) m.credit += " | Routes: adsbdb.com";
  if (snapshotTime[0]) m.updated = std::string("Updated ") + snapshotTime;
  return m;
}

}  // namespace fd
