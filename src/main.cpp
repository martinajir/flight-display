#include <Arduino.h>

#include <atomic>
#include <string>

#include "config.h"
#include "display.h"
#include "fd_adsb_parser.h"
#include "fd_geo.h"
#include "fd_route.h"
#include "fd_scheduler.h"
#include "fd_screen_model.h"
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
// adsbdb: at most one lookup per 2 s, backoff from 2 min (or Retry-After) on failures.
fd::SourceGate routeGate(2000, 120000, 1800000);
fd::AppStatus status;

char adsbFiUrl[128];
char adsbLolUrl[128];

// Redraw when content changes, and at least this often so the footer clock stays honest.
constexpr uint64_t kMinRedrawMs = 5 * 60 * 1000;
std::string lastDrawnKey;
uint64_t lastDrawMs = 0;

uint64_t nowMs() { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }

// Turning the rotary knob up/down steps to the next/previous view. Each direction is a
// separate active-low contact that closes briefly per detent. The interrupts latch turns
// made while a fetch is blocking the loop. Each pin is debounced on its own, so quick turns
// and direction changes all count: a closure counts once, only after the line has been
// quiet for kDebounceMs, and the pin re-arms only after it has been seen released. Bounce
// on press or release therefore never adds a second step.
enum View { kOverview, kMap, kViewCount };
const char* const kViewNames[kViewCount] = {"overview", "map"};
constexpr uint32_t kDebounceMs = 40;
std::atomic<int> pendingSteps{0};  // +1 per up detent, -1 per down detent

struct KnobPin {
  uint8_t pin;
  int step;
  volatile uint32_t lastEdgeMs;
  volatile bool armed;
};
KnobPin knobUp{ROTARY_UP, +1, 0, true};
KnobPin knobDown{ROTARY_DOWN, -1, 0, true};
int view = kOverview;

void IRAM_ATTR onKnobEdge(KnobPin& k) {
  const uint32_t now = millis();
  if (digitalRead(k.pin) == HIGH) {
    k.armed = true;
  } else if (k.armed && now - k.lastEdgeMs > kDebounceMs) {
    k.armed = false;
    pendingSteps += k.step;
  }
  k.lastEdgeMs = now;
}
void IRAM_ATTR onUpEdge() { onKnobEdge(knobUp); }
void IRAM_ATTR onDownEdge() { onKnobEdge(knobDown); }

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

  status.hasSnapshot = true;
  status.snapshot = list;
  status.snapshotSource = src;
  status.snapshotMs = now;
  net::localHHMM(status.snapshotTime);
  status.lastError[0] = '\0';
  if (list.count > 0) {
    fd::copyUtf8(status.lastSeenCallsign, sizeof(status.lastSeenCallsign), fd::displayIdent(list.items[0]));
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

// Best-effort route for the closest aircraft only; cached (hits and misses).
void updateHeroRoute() {
  status.heroRoute = nullptr;
  if (status.snapshot.count == 0) return;
  const char* cs = status.snapshot.items[0].callsign;
  if (!*cs) return;
  const uint64_t now = nowMs();
  status.heroRoute = routeCache.find(cs, now);
  if (status.heroRoute || !routeCache.shouldFetch(cs, now) || !routeGate.ready(now)) return;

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
      status.heroRoute = routeCache.find(cs, now);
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

void maybeRedraw() {
  const uint64_t now = nowMs();
  status.wifiConnected = net::wifiConnected();
  status.nowMs = now;
  const fd::ScreenModel model = fd::buildScreenModel(status);
  const bool mapView = view == kMap;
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

  pinMode(ROTARY_UP, INPUT_PULLUP);
  pinMode(ROTARY_DOWN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(ROTARY_UP), onUpEdge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ROTARY_DOWN), onDownEdge, CHANGE);

  display::begin();
  maybeRedraw();
  net::begin();
}

void loop() {
  const int steps = pendingSteps.exchange(0);
  if (steps != 0) {
    view = ((view + steps) % kViewCount + kViewCount) % kViewCount;
    Serial.printf("[ui] knob %s x%d -> %s view\n", steps > 0 ? "up" : "down", steps > 0 ? steps : -steps,
                  kViewNames[view]);
    maybeRedraw();  // before any fetch, so the turn feels prompt
  }
  net::maintain();
  if (net::wifiConnected()) {
    const fd::DataSource src = planner.next(nowMs());
    if (src != fd::DataSource::None) {
      fetchAircraft(src);
      updateHeroRoute();
    }
  }
  maybeRedraw();
  for (int i = 0; i < 25 && pendingSteps == 0; ++i) delay(10);
}
