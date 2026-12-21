#include <Arduino.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <string>

#include "config.h"
#include "display.h"
#include "fd_adsb_parser.h"
#include "fd_geo.h"
#include "fd_route.h"
#include "fd_scheduler.h"
#include "fd_screen_model.h"
#include "fd_trail.h"
#include "net.h"
#include "pins.h"

static_assert(HOME_LAT >= -90.0 && HOME_LAT <= 90.0, "HOME_LAT out of range");
static_assert(HOME_LON >= -180.0 && HOME_LON <= 180.0, "HOME_LON out of range");
static_assert(RADIUS_KM > 0 && RADIUS_KM <= 100, "RADIUS_KM should be in (0, 100]");

// The default 8 KB is tight once a TLS handshake, JSON parsing and rendering share loop().
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

fd::FilterOptions filterOpts;
fd::FetchPlanner planner(POLL_INTERVAL_S * 1000UL, ADSBLOL_DAILY_BUDGET);
fd::RouteCache routeCache;
// Route lookups: at most one per 2 s per source, backoff from 2 min (or Retry-After).
// hexdb can block an IP for 24 h (403), so its backoff may grow that long.
fd::SourceGate routeGate(2000, 120000, 1800000);
fd::SourceGate hexdbGate(2000, 120000, 24UL * 3600 * 1000);
fd::AppStatus status;
fd::TrailStore trails;  // built from each successful poll; no extra requests

char adsbFiUrl[128];
char adsbLolUrl[128];

// Redraw when content changes, and at least this often so the footer clock stays honest.
constexpr uint64_t kMinRedrawMs = 5 * 60 * 1000;
std::string lastDrawnKey;
uint64_t lastDrawMs = 0;

uint64_t nowMs() { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }

// Each active-low contact must be quiet before a new closure and re-arms on release.
constexpr uint32_t kDebounceMs = 40;
std::atomic<int> pendingSteps{0};
std::atomic<unsigned> pendingClicks{0};
std::atomic<bool> pendingMenu{false};
std::atomic<bool> pendingExit{false};
bool mapView = false;

struct Contact {
  uint8_t pin;
  uint32_t lastEdgeMs = 0;
  bool armed = true;
};
Contact up{ROTARY_UP}, down{ROTARY_DOWN}, click{ROTARY_CLICK}, menu{BTN_MENU}, exitBtn{BTN_EXIT};

bool IRAM_ATTR onContactEdge(Contact& contact) {
  const uint32_t now = millis();
  const bool released = digitalRead(contact.pin) == HIGH;
  const bool pressed = !released && contact.armed && now - contact.lastEdgeMs > kDebounceMs;
  if (released || pressed) contact.armed = released;
  contact.lastEdgeMs = now;
  return pressed;
}

void IRAM_ATTR onUpEdge() {
  if (onContactEdge(up)) --pendingSteps;
}
void IRAM_ATTR onDownEdge() {
  if (onContactEdge(down)) ++pendingSteps;
}
void IRAM_ATTR onClickEdge() {
  if (onContactEdge(click)) ++pendingClicks;
}
void IRAM_ATTR onMenuEdge() {
  if (onContactEdge(menu)) pendingMenu = true;
}
void IRAM_ATTR onExitEdge() {
  if (onContactEdge(exitBtn)) pendingExit = true;
}

const char* highlightLabel() {
  const fd::Aircraft* hero = fd::heroAircraft(status);
  return hero ? fd::displayIdent(*hero) : "none";
}

bool applyInput() {
  const int steps = pendingSteps.exchange(0);
  const unsigned clicks = pendingClicks.exchange(0);
  const bool nearest = pendingMenu.exchange(false);
  const bool back = pendingExit.exchange(false);
  if (steps != 0 && status.snapshot.count > 0) {
    fd::stepHighlight(status, steps);
    Serial.printf("[ui] knob %s -> highlight %s (%d/%d)\n", steps < 0 ? "up" : "down", highlightLabel(),
                  status.highlighted + 1, status.snapshot.count);
  }
  if (nearest) {  // stays in the current view
    status.highlighted = 0;
    Serial.printf("[ui] menu -> nearest: %s (%s view)\n", highlightLabel(), mapView ? "map" : "overview");
  }
  if (clicks % 2 != 0) {
    mapView = !mapView;
    Serial.printf("[ui] knob click -> %s view (highlight: %s)\n", mapView ? "map" : "overview",
                  highlightLabel());
  }
  if (back) {  // EXIT, the bottom button, toggles views like the knob click
    mapView = !mapView;
    Serial.printf("[ui] exit -> %s view (highlight: %s)\n", mapView ? "map" : "overview", highlightLabel());
  }
  return steps != 0 || clicks != 0 || nearest || back;
}

void fetchAircraft(fd::DataSource src) {
  static fd::NearbyList list;  // ~4 KB: keep it off the loop task's stack
  fd::ParseStats stats;
  planner.onAttempt(src, nowMs());
  const bool isFi = src == fd::DataSource::AdsbFi;
  const net::HttpResult res =
      net::httpsGet(isFi ? adsbFiUrl : adsbLolUrl, isFi ? nullptr : ADSBLOL_API_KEY);
  if (res.status == 200) stats = fd::parseAdsbResponse(res.body, filterOpts, list);

  fd::FetchOutcome outcome = fd::classifyHttpStatus(res.status);
  if (outcome == fd::FetchOutcome::Success && !stats.valid) {
    outcome = fd::FetchOutcome::BadPayload;
  }
  const uint64_t now = nowMs();
  planner.onResult(src, outcome, now, res.retryAfterMs);

  if (outcome != fd::FetchOutcome::Success) {
    if (res.status <= 0) {
      snprintf(status.lastError, sizeof(status.lastError), "%s: %s", fd::sourceName(src), res.error);
    } else if (outcome == fd::FetchOutcome::BadPayload) {
      snprintf(status.lastError, sizeof(status.lastError), "%s: bad data", fd::sourceName(src));
    } else {
      snprintf(status.lastError, sizeof(status.lastError), "%s: HTTP %d", fd::sourceName(src), res.status);
    }
    Serial.printf("[fetch] %s failed (%s), retry-after %lu ms\n", fd::sourceName(src), status.lastError,
                  static_cast<unsigned long>(res.retryAfterMs));
    return;
  }

  fd::replaceSnapshot(status, list);
  status.hasSnapshot = true;
  status.snapshotSource = src;
  status.snapshotMs = now;
  net::localHHMM(status.snapshotTime);
  status.lastError[0] = '\0';
  trails.update(list, now);
  if (const fd::Aircraft* hero = fd::heroAircraft(status)) {
    fd::copyUtf8(status.lastSeenCallsign, sizeof(status.lastSeenCallsign), fd::displayIdent(*hero));
    memcpy(status.lastSeenTime, status.snapshotTime, sizeof(status.lastSeenTime));
  }
  Serial.printf("[fetch] %s: %d raw, %d in %.1f km (ground %d, no-pos %d, stale %d, outside %d)\n",
                fd::sourceName(src), stats.raw, list.totalInRadius, filterOpts.radiusKm, stats.rejectedGround,
                stats.rejectedNoPosition, stats.rejectedStale, stats.rejectedOutside);
  for (int i = 0; i < list.count && i < fd::kMaxListed; ++i) {
    const fd::Aircraft& a = list.items[i];
    Serial.printf("  %d. %-8s %-4s %-8s %6ld ft %5.1f km %s\n", i + 1, fd::displayIdent(a), a.typeCode,
                  a.registration, a.hasAltitude ? static_cast<long>(a.altitudeFt) : -1L, a.distanceKm,
                  fd::compassPoint(a.bearingDeg));
  }
}

// One route lookup for lookupRoute(), with its log line.
fd::RouteParse fetchRoute(fd::RouteSource src, const char* cs, fd::RouteInfo& out, uint32_t& retryAfterMs) {
  const bool hexdb = src == fd::RouteSource::Hexdb;
  const char* name = hexdb ? "hexdb" : "adsbdb";
  char url[64];
  snprintf(url, sizeof(url), hexdb ? "https://hexdb.io/api/v2/routes/%s" : "https://api.adsbdb.com/v0/callsign/%s",
           cs);
  const net::HttpResult res = net::httpsGet(url, nullptr);
  const fd::RouteParse parsed =
      hexdb ? fd::parseHexdbRoute(res.status, res.body, out) : fd::parseAdsbdbRoute(res.status, res.body, out);
  retryAfterMs = res.retryAfterMs;
  if (hexdb && res.status == 403 && retryAfterMs == 0) retryAfterMs = 24UL * 3600 * 1000;  // IP blocked for 24 h
  switch (parsed) {
    case fd::RouteParse::Found:
      Serial.printf("[route] %s: %s %s -> %s\n", cs, name, out.originIata, out.destIata);
      break;
    case fd::RouteParse::NotFound:
      Serial.printf("[route] %s: %s unknown\n", cs, name);
      break;
    case fd::RouteParse::Error:
      Serial.printf("[route] %s: %s lookup failed (status %d %s), backing off\n", cs, name, res.status, res.error);
      break;
  }
  return parsed;
}

// Best-effort routes for the listed rows, hero first: at most one callsign per call (one
// adsbdb request, plus one hexdb request only if adsbdb has no route), sharing the cache,
// so a full list fills in over a few polls.
void updateListedRoutes() {
  const fd::Aircraft* hero = fd::heroAircraft(status);
  if (!hero) return;
  const uint64_t now = nowMs();
  const char* cs = routeCache.shouldFetch(hero->callsign, now) ? hero->callsign : nullptr;
  const int first = fd::firstListed(status);
  for (int i = first; !cs && i < status.snapshot.count && i < first + fd::kMaxListed; ++i) {
    if (routeCache.shouldFetch(status.snapshot.items[i].callsign, now)) cs = status.snapshot.items[i].callsign;
  }
  if (cs) fd::lookupRoute(cs, now, routeCache, routeGate, hexdbGate, fetchRoute);
}

void maybeRedraw() {
  const uint64_t now = nowMs();
  status.wifiConnected = net::wifiConnected();
  status.nowMs = now;
  const fd::Aircraft* hero = fd::heroAircraft(status);
  std::fill(std::begin(status.routes), std::end(status.routes), nullptr);
  const int first = fd::firstListed(status);
  for (int i = first; i < status.snapshot.count && i < first + fd::kMaxListed; ++i) {
    status.routes[i] = routeCache.find(status.snapshot.items[i].callsign, now);
  }
  status.heroTrail = hero ? trails.find(hero->hex) : nullptr;
  const fd::ScreenModel model = fd::buildScreenModel(status);
  std::string key = model.contentKey(mapView);
  if (key == lastDrawnKey && lastDrawMs != 0 && now - lastDrawMs < kMinRedrawMs) return;
  display::render(model, mapView);
  lastDrawnKey = std::move(key);
  lastDrawMs = now;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\n[boot] flight-display %s, PSRAM %u bytes\n", FIRMWARE_VERSION,
                static_cast<unsigned>(ESP.getPsramSize()));

  filterOpts.homeLat = HOME_LAT;
  filterOpts.homeLon = HOME_LON;
  filterOpts.radiusKm = RADIUS_KM;
  status.radiusKm = RADIUS_KM;

  const int nm = fd::queryRadiusNm(RADIUS_KM);
  snprintf(adsbFiUrl, sizeof(adsbFiUrl), "https://opendata.adsb.fi/api/v3/lat/%.5f/lon/%.5f/dist/%d", HOME_LAT,
           HOME_LON, nm);
  snprintf(adsbLolUrl, sizeof(adsbLolUrl), "https://api.adsb.lol/v2/point/%.5f/%.5f/%d", HOME_LAT, HOME_LON, nm);
  Serial.printf("[boot] radius %.1f km (query %d NM), poll %u s, adsb.lol fallback every >= %lu s\n",
                static_cast<double>(RADIUS_KM), nm, static_cast<unsigned>(POLL_INTERVAL_S),
                static_cast<unsigned long>(planner.fallbackMinIntervalMs() / 1000));

  for (const Contact* contact : {&up, &down, &click, &menu, &exitBtn}) pinMode(contact->pin, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(ROTARY_UP), onUpEdge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ROTARY_DOWN), onDownEdge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ROTARY_CLICK), onClickEdge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(BTN_MENU), onMenuEdge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(BTN_EXIT), onExitEdge, CHANGE);

  display::begin();
  maybeRedraw();
  net::begin();
}

void loop() {
  if (applyInput()) maybeRedraw();
  net::maintain();
  if (net::wifiConnected()) {
    const fd::DataSource src = planner.next(nowMs());
    if (src != fd::DataSource::None) {
      fetchAircraft(src);
      if (applyInput()) maybeRedraw();
      updateListedRoutes();
    }
  }
  applyInput();
  maybeRedraw();
  for (int i = 0; i < 25 && pendingSteps == 0 && pendingClicks == 0 && !pendingMenu && !pendingExit; ++i) delay(10);
}
