#pragma once

#include <cstdint>
#include <string>

#include "fd_aircraft.h"
#include "fd_route.h"
#include "fd_scheduler.h"

namespace fd {

// Everything the screen depends on, gathered by the app each loop.
struct AppStatus {
  bool wifiConnected = false;
  bool timeValid = false;
  bool hasSnapshot = false;      // at least one successful fetch since boot
  NearbyList snapshot;           // last good snapshot (kept when later fetches fail)
  DataSource snapshotSource = DataSource::None;
  uint64_t snapshotMs = 0;       // monotonic time of last good snapshot
  char snapshotTime[6] = "";     // local "HH:MM" of last good snapshot ("" if clock unknown)
  uint64_t nowMs = 0;
  uint32_t staleAfterMs = 120000;
  char lastError[40] = "";       // short description of the most recent failure ("" if none)
  double radiusKm = 15.0;
  const RouteInfo* heroRoute = nullptr;  // route for snapshot.items[0], if known
  char lastSeenCallsign[9] = "";         // most recent hero, for the empty-sky screen
  char lastSeenTime[6] = "";
};

struct ScreenRow {
  std::string ident;  // callsign, else registration, else hex
  std::string type;
  std::string alt;
  std::string dist;
};

struct ScreenModel {
  enum class Kind : uint8_t { Waiting, Flights, Empty };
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

  // Flights: side list (up to kMaxAircraft - 1 rows)
  std::string listHeader;
  ScreenRow rows[kMaxAircraft - 1];
  int rowCount = 0;

  // Status + footer
  std::string banner;      // non-empty when data is stale or unavailable
  std::string credit;      // data attribution actually used for what is shown
  std::string updated;     // "Updated 14:32"

  // Identity of the content, excluding the clock-only footer, for redraw decisions.
  std::string contentKey() const;
};

ScreenModel buildScreenModel(const AppStatus& st);

std::string formatThousands(long value);
std::string formatAltitude(const Aircraft& ac);  // "12,350 ft" or "--"
std::string formatDistanceKm(double km);         // "8.1 km"
const char* displayIdent(const Aircraft& ac);

}  // namespace fd
