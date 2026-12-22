#pragma once

#include <cstdint>
#include <string>

#include "fd_aircraft.h"
#include "fd_flight_times.h"
#include "fd_route.h"
#include "fd_scheduler.h"
#include "fd_trail.h"

namespace fd {

// Everything the screen depends on, gathered by the app each loop.
struct AppStatus {
  bool wifiConnected = false;
  bool hasSnapshot = false;      // at least one successful fetch since boot
  NearbyList snapshot;           // last good snapshot (kept when later fetches fail)
  DataSource snapshotSource = DataSource::None;
  uint64_t snapshotMs = 0;       // monotonic time of last good snapshot
  char snapshotTime[6] = "";     // local "HH:MM" of last good snapshot ("" if clock unknown)
  uint64_t nowMs = 0;
  uint32_t staleAfterMs = 120000;
  char lastError[40] = "";       // short description of the most recent failure ("" if none)
  double radiusKm = 15.0;
  // The aircraft shown in detail ("hero"): an index into snapshot, 0 = nearest.
  int highlighted = 0;
  // Set by a knob step or MENU; cleared when the hero falls back to the nearest because
  // the selected plane left. Only a user-selected hero gets flight times.
  bool userSelected = false;
  const RouteInfo* routes[kMaxAircraft] = {};  // per snapshot item, if known (listed rows only)
  const Trail* heroTrail = nullptr;            // recent positions of the hero, if tracked
  const FlightTimes* heroTimes = nullptr;      // times for a user-selected hero only
  char lastSeenCallsign[9] = "";               // most recent hero, for the empty-sky screen
  char lastSeenTime[6] = "";
};

struct ScreenRow {
  std::string ident;         // callsign, else registration, else hex (shown if no route)
  std::string origin, dest;  // IATA codes, empty if the route is unknown
  std::string type;
  std::string alt;
  std::string dist;
};

// One aircraft on the radar map, nearest first.
struct MapBlip {
  float distanceKm = 0;
  float bearingDeg = 0;
  int trackDeg = -1;  // rounded to 10 degrees; -1 if unknown
};

struct ScreenModel {
  enum class Kind : uint8_t { Waiting, Flights, Empty, Overhead };
  Kind kind = Kind::Waiting;
  bool stale = false;

  // Waiting / Empty
  std::string headline;
  std::string detail;

  // Flights: hero
  std::string heroIdent;
  std::string heroAirline;
  std::string originCode, originCity, destCode, destCity;  // empty if route unknown
  std::string heroAircraft;  // "A320  G-EUYM"
  std::string heroAlt, heroSpeed, heroDist, heroDir;
  std::string heroDep, heroArr;

  // Flights: side list (a window into the distance-ordered snapshot)
  std::string listHeader;
  ScreenRow rows[kMaxListed];
  int rowCount = 0;
  int highlightedRow = 0;

  // Flights: every aircraft kept in the snapshot (radar map; blips[highlight] is the hero)
  double radiusKm = 15.0;
  MapBlip blips[kMaxAircraft];
  int blipCount = 0;
  int highlight = 0;
  PolarPoint trail[kTrailPoints];  // hero's recent positions, oldest first
  int trailCount = 0;
  // Hero's destination (destCode) seen from the hero, if its position is known.
  bool hasDestination = false;
  float destBearingDeg = 0;
  float destDistanceKm = 0;
  // Status + footer
  std::string banner;      // non-empty when data is stale or unavailable
  std::string credit;      // data attribution actually used for what is shown
  std::string updated;     // "Updated 14:32"

  // Identity of the content, excluding the clock-only footer, for redraw decisions.
  // Map positions only count when the map view is showing.
  std::string contentKey(bool mapView = false) const;
};

// The hero (AppStatus::highlighted, falling back to the nearest), or nullptr if none.
const Aircraft* heroAircraft(const AppStatus& st);
// Snapshot index of the first overview row; the list shows up to kMaxListed from here.
int firstListed(const AppStatus& st);
void replaceSnapshot(AppStatus& st, const NearbyList& list);
void stepHighlight(AppStatus& st, int steps);

ScreenModel buildScreenModel(const AppStatus& st);
ScreenModel buildOverheadModel(const Aircraft& ac, const RouteInfo* route, DataSource source,
                              const char* snapshotTime);

std::string formatThousands(long value);
std::string formatAltitude(const Aircraft& ac);  // "12,350 ft" or "--"
std::string formatDistanceKm(double km);         // "8.1 km"
std::string formatRadiusKm(double km);           // "15 km", "7.5 km"
const char* displayIdent(const Aircraft& ac);

}  // namespace fd
