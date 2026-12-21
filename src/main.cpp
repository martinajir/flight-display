#include <Arduino.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <nvs.h>
#include <string>

#include "config.h"
#include "display.h"
#include "fd_adsb_parser.h"
#include "fd_geo.h"
#include "fd_overhead.h"
#include "fd_route.h"
#include "fd_scheduler.h"
#include "fd_screen_model.h"
#include "fd_trail.h"
#include "net.h"
#include "pins.h"

static_assert(HOME_LAT >= -90.0 && HOME_LAT <= 90.0, "HOME_LAT out of range");
static_assert(HOME_LON >= -180.0 && HOME_LON <= 180.0, "HOME_LON out of range");
static_assert(RADIUS_KM > 0 && RADIUS_KM <= 100, "RADIUS_KM should be in (0, 100]");
static_assert(AIRLABS_DAILY_BUDGET >= 0 && AIRLABS_DAILY_BUDGET <= fd::kMaxTimesDailyBudget,
              "AIRLABS_DAILY_BUDGET must be in [0, 30]");

// The default 8 KB is tight once a TLS handshake, JSON parsing and rendering share loop().
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

fd::FilterOptions filterOpts;
fd::FetchPlanner planner(POLL_INTERVAL_S * 1000UL, ADSBLOL_DAILY_BUDGET);
fd::RouteCache routeCache;
constexpr bool kTimesEnabled = AIRLABS_API_KEY[0] && AIRLABS_DAILY_BUDGET > 0;
fd::FlightTimesCache timesCache;
fd::SourceGate timesGate(fd::kTimesRequestSpacingS * 1000, 5 * 60 * 1000, 60 * 60 * 1000);
nvs_handle_t timesNvs;
bool timesQuotaReady = false;
uint64_t timesQuota = 0;
// adsbdb: at most one lookup per 2 s, backoff from 2 min (or Retry-After) on failures.
fd::SourceGate routeGate(2000, 120000, 1800000);
fd::AppStatus status;
fd::TrailStore trails;  // built from each successful poll; no extra requests
fd::OverheadAlert overhead(OVERHEAD_DISTANCE_KM, OVERHEAD_ALTITUDE_FT, OVERHEAD_MIN_DISPLAY_S * 1000UL,
                           OVERHEAD_COOLDOWN_S * 1000UL);
fd::DataSource overheadSource = fd::DataSource::None;
char overheadTime[sizeof(status.snapshotTime)] = "";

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
  const bool hasInput = steps != 0 || clicks != 0 || nearest || back;
  if (hasInput && overhead.aircraft()) {
    const int highlight = overhead.dismiss(status.snapshot, nowMs());
    if (highlight >= 0) status.highlighted = highlight;
    Serial.printf("[ui] overhead dismissed -> %s view (highlight: %s)\n",
                  mapView ? "map" : "overview", highlightLabel());
    return true;
  }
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
  return hasInput;
}

bool fetchAircraft(fd::DataSource src) {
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
    return false;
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
  return true;
}

void observeOverhead() {
  const bool wasActive = overhead.aircraft() != nullptr;
  if (!overhead.observe(status.snapshot, status.snapshotMs)) return;
  overheadSource = status.snapshotSource;
  memcpy(overheadTime, status.snapshotTime, sizeof(overheadTime));
  if (!wasActive) {
    const fd::Aircraft& ac = *overhead.aircraft();
    Serial.printf("[alert] overhead %s (%s): %.1f km, %ld ft\n", fd::displayIdent(ac), ac.hex,
                  ac.distanceKm, static_cast<long>(ac.altitudeFt));
  }
}

// Best-effort routes for the alert and listed rows, alert first, then hero: at most one
// new adsbdb lookup per call, sharing the cache (hits and misses) and the rate gate, so a
// full list fills in over a few polls.
void updateListedRoutes() {
  const uint64_t now = nowMs();
  const char* cs = nullptr;
  for (const fd::Aircraft* ac : {overhead.aircraft(), fd::heroAircraft(status)}) {
    if (ac && routeCache.shouldFetch(ac->callsign, now)) {
      cs = ac->callsign;
      break;
    }
  }
  const int first = fd::firstListed(status);
  for (int i = first; !cs && i < status.snapshot.count && i < first + fd::kMaxListed; ++i) {
    if (routeCache.shouldFetch(status.snapshot.items[i].callsign, now)) cs = status.snapshot.items[i].callsign;
  }
  if (!cs || !routeGate.ready(now)) return;

  char url[64];
  snprintf(url, sizeof(url), "https://api.adsbdb.com/v0/callsign/%s", cs);
  fd::RouteInfo info;
  routeGate.onAttempt(now);
  const net::HttpResult res = net::httpsGet(url, nullptr);
  const fd::RouteParse parsed = fd::parseAdsbdbRoute(res.status, res.body, info);

  switch (parsed) {
    case fd::RouteParse::Found:
      routeGate.onSuccess();
      routeCache.recordFound(cs, info, now);
      Serial.printf("[route] %s: %s %s -> %s\n", cs, info.airline, info.originIata, info.destIata);
      break;
    case fd::RouteParse::NotFound:
      routeGate.onSuccess();
      routeCache.recordNotFound(cs, now);
      Serial.printf("[route] %s: unknown\n", cs);
      break;
    case fd::RouteParse::Error:
      routeGate.onFailure(now, res.retryAfterMs);
      Serial.printf("[route] %s: lookup failed (status %d %s), backing off\n", cs, res.status, res.error);
      break;
  }
}

bool clearExpiredOverhead(uint64_t now) {
  if (!overhead.expire(now, status.staleAfterMs)) return false;
  Serial.printf("[alert] overhead cleared -> %s view (no longer confirmed)\n", mapView ? "map" : "overview");
  return true;
}

void beginTimes() {
  if (!kTimesEnabled) return;
  esp_err_t error = nvs_open("airlabs", NVS_READWRITE, &timesNvs);
  if (error == ESP_OK) {
    error = nvs_get_u64(timesNvs, "quota", &timesQuota);
    timesQuotaReady = error == ESP_OK || error == ESP_ERR_NVS_NOT_FOUND;
    if (!timesQuotaReady) nvs_close(timesNvs);
  }
  if (!timesQuotaReady) Serial.printf("[times] quota storage unavailable (%s); lookups disabled\n",
                                      esp_err_to_name(error));
}

void updateFlightTimes() {
  if (!timesQuotaReady || !timesGate.ready(nowMs())) return;
  const fd::Aircraft* ac = overhead.aircraft();
  if (!ac && status.hasSnapshot && nowMs() - status.snapshotMs <= status.staleAfterMs) {
    ac = fd::heroAircraft(status);
  }
  const int64_t epoch = net::epochNow();
  if (!ac || !ac->callsign[0] || !epoch || timesCache.contains(ac->callsign, epoch)) return;
  const uint64_t reservation = fd::reserveTimesRequest(timesQuota, epoch, AIRLABS_DAILY_BUDGET);
  if (!reservation) return;
  esp_err_t error = nvs_set_u64(timesNvs, "quota", reservation);
  if (error == ESP_OK) error = nvs_commit(timesNvs);
  if (error != ESP_OK) {
    timesQuotaReady = false;
    nvs_close(timesNvs);
    Serial.printf("[times] could not save quota (%s); lookups disabled\n", esp_err_to_name(error));
    return;
  }
  timesQuota = reservation;
  const String url = String("https://airlabs.co/api/v9/flight?flight_icao=") + ac->callsign + "&api_key=" AIRLABS_API_KEY;
  timesGate.onAttempt(nowMs());
  const net::HttpResult res = net::httpsGet(url.c_str(), nullptr, UINT32_MAX);
  fd::FlightTimes times;
  const fd::TimesResult result = fd::parseFlightTimes(res.status, res.body.c_str(), times);
  const char* cs = ac->callsign;
  const unsigned used = fd::timesRequestsUsed(timesQuota);
  if (result == fd::TimesResult::Found || result == fd::TimesResult::Missing) {
    timesGate.onSuccess();
    timesCache.record(cs, epoch, times);
    const std::string dep = fd::formatFlightTime("Dep", times.departure);
    const std::string arr = fd::formatFlightTime("Arr", times.arrival);
    Serial.printf("[times] %s: %s%s%s (%u/%u today UTC)\n", cs,
                  result == fd::TimesResult::Missing ? "no times" : dep.c_str(),
                  !dep.empty() && !arr.empty() ? " " : "", arr.c_str(), used,
                  static_cast<unsigned>(AIRLABS_DAILY_BUDGET));
  } else {
    uint32_t backoff = res.retryAfterMs;
    if (result == fd::TimesResult::MinuteLimit) backoff = std::max<uint32_t>(backoff, 60000);
    if (result == fd::TimesResult::HourLimit) backoff = std::max<uint32_t>(backoff, 3600000);
    if (result == fd::TimesResult::MonthLimit) backoff = std::max<uint32_t>(backoff, 86400000);
    timesGate.onFailure(nowMs(), backoff, res.status >= 400 && res.status < 500);
    Serial.printf("[times] %s: lookup failed (HTTP %d %s), %s (%u/%u today UTC)\n", cs, res.status, res.error,
                  result == fd::TimesResult::Error ? "backing off" : "quota response, backing off", used,
                  static_cast<unsigned>(AIRLABS_DAILY_BUDGET));
  }
}

fd::ScreenModel currentModel(uint64_t now) {
  const int64_t epoch = kTimesEnabled ? net::epochNow() : 0;
  if (const fd::Aircraft* ac = overhead.aircraft()) {
    return fd::buildOverheadModel(*ac, routeCache.find(ac->callsign, now), overheadSource, overheadTime,
                                  epoch ? timesCache.find(ac->callsign, epoch) : nullptr);
  }
  status.wifiConnected = net::wifiConnected();
  status.nowMs = now;
  const fd::Aircraft* hero = fd::heroAircraft(status);
  std::fill(std::begin(status.routes), std::end(status.routes), nullptr);
  const int first = fd::firstListed(status);
  for (int i = first; i < status.snapshot.count && i < first + fd::kMaxListed; ++i) {
    status.routes[i] = routeCache.find(status.snapshot.items[i].callsign, now);
  }
  status.heroTrail = hero ? trails.find(hero->hex) : nullptr;
  status.heroTimes = hero && epoch ? timesCache.find(hero->callsign, epoch) : nullptr;
  return fd::buildScreenModel(status);
}

void maybeRedraw() {
  const uint64_t now = nowMs();
  clearExpiredOverhead(now);
  const fd::ScreenModel model = currentModel(now);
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
  beginTimes();
  maybeRedraw();
  net::begin();
}

void loop() {
  if (applyInput()) maybeRedraw();
  net::maintain();
  if (net::wifiConnected()) {
    const fd::DataSource src = planner.next(nowMs());
    if (src != fd::DataSource::None) {
      const bool fresh = fetchAircraft(src);
      const bool wasActive = overhead.aircraft() != nullptr;
      const bool input = applyInput();
      // Input queued during the fetch can dismiss the current card without immediately replacing it.
      if (fresh && !(wasActive && input)) observeOverhead();
      const bool cleared = clearExpiredOverhead(nowMs());
      if (input || cleared || (!wasActive && overhead.aircraft())) {
        maybeRedraw();
        if (applyInput()) maybeRedraw();
      }
      updateListedRoutes();
      if (applyInput()) maybeRedraw();
      clearExpiredOverhead(nowMs());
      updateFlightTimes();
    }
  }
  applyInput();
  maybeRedraw();
  for (int i = 0; i < 25 && pendingSteps == 0 && pendingClicks == 0 && !pendingMenu && !pendingExit; ++i) delay(10);
}
