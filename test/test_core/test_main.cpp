#include <unity.h>

#include <cstring>
#include <string>

#include "fd_adsb_parser.h"
#include "fd_geo.h"
#include "fd_radar.h"
#include "fd_route.h"
#include "fd_scheduler.h"
#include "fd_screen_model.h"
#include "fd_trail.h"

using namespace fd;

namespace {

constexpr double kHomeLat = 51.47;
constexpr double kHomeLon = -0.4543;

FilterOptions homeOptions(double radiusKm = 15.0) {
  FilterOptions o;
  o.homeLat = kHomeLat;
  o.homeLon = kHomeLon;
  o.radiusKm = radiusKm;
  o.maxPositionAgeS = 60.0f;
  return o;
}

// readsb / ADSBx-v2-style body as returned by adsb.fi v3 and adsb.lol v2 point queries.
const char kMixedResponse[] = R"JSON({"ac":[
{"hex":"aaa005","flight":"EZY55   ","r":"G-EZAA","t":"A319","alt_baro":9000,"gs":250.4,"track":10,"lat":51.40,"lon":-0.4543,"seen_pos":1.0},
{"hex":"gnd001","flight":"BAW48YA ","r":"G-TTNR","t":"A20N","alt_baro":"ground","gs":0.0,"lat":51.471,"lon":-0.4543,"seen_pos":0.6},
{"hex":"aaa001","flight":"pia758  ","r":"AP-BGK","t":"B772","alt_baro":2225,"gs":183.0,"track":270.3,"lat":51.48,"lon":-0.4543,"seen_pos":0.03},
{"hex":"nopos1","flight":"NOPOS1  ","alt_baro":30000,"gs":400},
{"hex":"stale1","flight":"STALE1  ","alt_baro":5000,"lat":51.475,"lon":-0.4543,"seen_pos":120.5},
{"hex":"bad001","flight":"BADPOS  ","alt_baro":5000,"lat":95.0,"lon":0.0,"seen_pos":1},
{"hex":"far001","flight":"FAR1    ","alt_baro":36000,"lat":51.615,"lon":-0.4543,"seen_pos":1},
{"hex":"aaa003","flight":"RYR3    ","t":"B38M","alt_geom":4100,"lat":51.52,"lon":-0.4543,"seen":2.0},
{"hex":"aaa002","flight":"","r":"G-HELI","t":"EC35","lat":51.47,"lon":-0.40,"seen_pos":3},
{"hex":"aaa006","flight":"AFR6    ","t":"A320","alt_baro":11000,"lat":51.58,"lon":-0.4543,"seen_pos":4},
{"hex":"AAA004","flight":"DLH4    ","t":"A321","alt_baro":7000,"lat":51.47,"lon":-0.60,"seen_pos":5},
{"hex":"aaa007","flight":"KLM7    ","t":"E190","alt_baro":12000,"lat":51.59,"lon":-0.4543,"seen_pos":6}
],"msg":"No error","now":1797797690002,"total":12,"ctime":1797797690002,"ptime":0})JSON";

// Excerpt of a real adsb.fi v3 response (Heathrow area), unused fields included.
const char kRealAdsbFiExcerpt[] = R"JSON({"ac":[
{"hex":"7608eb","type":"adsb_icao","flight":"PIA758  ","r":"AP-BGK","t":"B772","desc":"BOEING 777-200","alt_baro":2225,"alt_geom":2100,"gs":183.0,"ias":183,"tas":186,"mach":0.288,"wd":0,"ws":30,"track":270.31,"roll":6.15,"mag_heading":277.73,"true_heading":278.85,"baro_rate":1856,"geom_rate":1824,"squawk":"3463","emergency":"none","category":"A5","nav_qnh":1004.0,"nav_altitude_mcp":6016,"nav_heading":267.89,"lat":51.476257,"lon":-0.533653,"nic":8,"rc":186,"seen_pos":0.031,"version":2,"nic_baro":1,"nac_p":8,"nac_v":1,"sil":3,"sil_type":"perhour","gva":1,"sda":2,"alert":0,"spi":0,"mlat":[],"tisb":[],"messages":3513,"seen":0.0,"rssi":-7.7,"dst":2.985,"dir":277.2},
{"hex":"407b8e","type":"adsb_icao","flight":"BAW48YA ","r":"G-TTNR","t":"A20N","desc":"AIRBUS A-320neo","alt_baro":"ground","gs":0.0,"true_heading":270.00,"squawk":"6257","emergency":"none","category":"A3","lat":51.472716,"lon":-0.485935,"nic":8,"rc":186,"seen_pos":0.629,"version":2,"nac_p":9,"nac_v":1,"sil":3,"sil_type":"perhour","sda":3,"alert":0,"spi":0,"mlat":[],"tisb":[],"messages":2331,"seen":0.6,"rssi":-13.1,"dst":1.192,"dir":277.9}
]
,"msg": "No error"
,"now": 1797797690002
,"total": 2
,"ctime": 1797797690002
,"ptime": 0
})JSON";

const char kAdsbdbFound[] =
    R"JSON({"response":{"flightroute":{"callsign":"BAW352","callsign_icao":"BAW352","callsign_iata":"BA352","airline":{"name":"British Airways","icao":"BAW","iata":"BA","country":"United Kingdom","country_iso":"GB","callsign":"SPEEDBIRD"},"origin":{"country_iso_name":"GB","country_name":"United Kingdom","elevation":83,"iata_code":"LHR","icao_code":"EGLL","latitude":51.4706,"longitude":-0.46194,"municipality":"London","name":"London Heathrow Airport"},"destination":{"country_iso_name":"FR","country_name":"France","elevation":12,"iata_code":"NCE","icao_code":"LFMN","latitude":43.6584,"longitude":7.21587,"municipality":"Nice","name":"Nice-C\u00f4te d'Azur Airport"}}}})JSON";

}  // namespace

void setUp() {}
void tearDown() {}

// ---------------------------------------------------------------- geography

void test_distance_known_city_pair() {
  // London -> Paris is ~343.5 km great-circle.
  TEST_ASSERT_FLOAT_WITHIN(1.0, 343.5, distanceKm(51.5074, -0.1278, 48.8566, 2.3522));
  TEST_ASSERT_FLOAT_WITHIN(1e-9, 0.0, distanceKm(kHomeLat, kHomeLon, kHomeLat, kHomeLon));
  // One degree of latitude is ~111.2 km.
  TEST_ASSERT_FLOAT_WITHIN(0.1, 111.2, distanceKm(10, 20, 11, 20));
}

void test_bearing_cardinals_and_antimeridian() {
  TEST_ASSERT_FLOAT_WITHIN(0.01, 0.0, bearingDeg(0, 0, 1, 0));
  TEST_ASSERT_FLOAT_WITHIN(0.01, 90.0, bearingDeg(0, 0, 0, 1));
  TEST_ASSERT_FLOAT_WITHIN(0.01, 180.0, bearingDeg(1, 0, 0, 0));
  TEST_ASSERT_FLOAT_WITHIN(0.01, 270.0, bearingDeg(0, 1, 0, 0));
  // Crossing the antimeridian eastwards.
  TEST_ASSERT_FLOAT_WITHIN(0.01, 90.0, bearingDeg(0, 179.9, 0, -179.9));
}

void test_compass_points() {
  TEST_ASSERT_EQUAL_STRING("N", compassPoint(0));
  TEST_ASSERT_EQUAL_STRING("N", compassPoint(359.0));
  TEST_ASSERT_EQUAL_STRING("N", compassPoint(11.2));
  TEST_ASSERT_EQUAL_STRING("NNE", compassPoint(11.3));
  TEST_ASSERT_EQUAL_STRING("E", compassPoint(90));
  TEST_ASSERT_EQUAL_STRING("S", compassPoint(180));
  TEST_ASSERT_EQUAL_STRING("W", compassPoint(-90));
  TEST_ASSERT_EQUAL_STRING("NW", compassPoint(315));
}

void test_query_radius_rounds_up_to_whole_nm() {
  TEST_ASSERT_EQUAL_INT(9, queryRadiusNm(15.0));  // 8.1 NM -> 9
  TEST_ASSERT_EQUAL_INT(1, queryRadiusNm(1.852));
  TEST_ASSERT_EQUAL_INT(2, queryRadiusNm(1.9));
  TEST_ASSERT_EQUAL_INT(1, queryRadiusNm(0));
  TEST_ASSERT_EQUAL_INT(250, queryRadiusNm(10000));
}

// ---------------------------------------------------------------- ADS-B parsing / filtering

void test_parser_filters_and_sorts_nearest_first() {
  NearbyList out;
  ParseStats s = parseAdsbResponse(kMixedResponse, homeOptions(), out);
  TEST_ASSERT_TRUE(s.valid);
  TEST_ASSERT_EQUAL_INT(12, s.raw);
  TEST_ASSERT_EQUAL_INT(1, s.rejectedGround);
  TEST_ASSERT_EQUAL_INT(2, s.rejectedNoPosition);  // missing + invalid latitude
  TEST_ASSERT_EQUAL_INT(1, s.rejectedStale);
  TEST_ASSERT_EQUAL_INT(1, s.rejectedOutside);     // 16.1 km: inside the 9 NM query, outside 15 km

  TEST_ASSERT_EQUAL_INT(7, out.totalInRadius);
  TEST_ASSERT_EQUAL_INT(7, out.count);  // all kept for the map
  const char* expected[7] = {"aaa001", "aaa002", "aaa003", "aaa005", "aaa004", "aaa006", "aaa007"};
  for (int i = 0; i < 7; ++i) {
    TEST_ASSERT_EQUAL_STRING(expected[i], out.items[i].hex);
    if (i > 0) TEST_ASSERT_TRUE(out.items[i - 1].distanceKm <= out.items[i].distanceKm);
  }

  const Aircraft& hero = out.items[0];
  TEST_ASSERT_EQUAL_STRING("PIA758", hero.callsign);  // trimmed + upper-cased
  TEST_ASSERT_EQUAL_STRING("AP-BGK", hero.registration);
  TEST_ASSERT_EQUAL_STRING("B772", hero.typeCode);
  TEST_ASSERT_TRUE(hero.hasAltitude);
  TEST_ASSERT_EQUAL_INT32(2225, hero.altitudeFt);
  TEST_ASSERT_FLOAT_WITHIN(0.01, 183.0, hero.groundSpeedKt);
  TEST_ASSERT_FLOAT_WITHIN(0.05, 1.11, hero.distanceKm);
  TEST_ASSERT_EQUAL_STRING("N", compassPoint(hero.bearingDeg));

  const Aircraft& heli = out.items[1];
  TEST_ASSERT_EQUAL_STRING("", heli.callsign);
  TEST_ASSERT_FALSE(heli.hasAltitude);
  TEST_ASSERT_FALSE(heli.hasGroundSpeed);
  TEST_ASSERT_EQUAL_STRING("E", compassPoint(heli.bearingDeg));

  TEST_ASSERT_EQUAL_INT32(4100, out.items[2].altitudeFt);  // alt_geom fallback
  TEST_ASSERT_EQUAL_STRING("aaa004", out.items[4].hex);    // hex lower-cased
}

void test_parser_radius_is_exact() {
  const double edge = distanceKm(kHomeLat, kHomeLon, 51.59, kHomeLon);  // aaa007
  NearbyList out;
  parseAdsbResponse(kMixedResponse, homeOptions(edge + 0.001), out);  // +1 m
  TEST_ASSERT_EQUAL_INT(7, out.totalInRadius);
  parseAdsbResponse(kMixedResponse, homeOptions(edge - 0.001), out);  // -1 m
  TEST_ASSERT_EQUAL_INT(6, out.totalInRadius);
}

void test_parser_real_adsbfi_excerpt() {
  NearbyList out;
  ParseStats s = parseAdsbResponse(kRealAdsbFiExcerpt, homeOptions(), out);
  TEST_ASSERT_TRUE(s.valid);
  TEST_ASSERT_EQUAL_INT(1, out.count);
  TEST_ASSERT_EQUAL_STRING("PIA758", out.items[0].callsign);
  TEST_ASSERT_FLOAT_WITHIN(0.1, 5.5, out.items[0].distanceKm);
}

void test_parser_empty_sky_is_ok_not_error() {
  NearbyList out;
  TEST_ASSERT_TRUE(parseAdsbResponse(R"({"ac":[],"msg":"No error","now":1797797690002,"total":0})", homeOptions(),
                                      out).valid);
  TEST_ASSERT_EQUAL_INT(0, out.count);
  TEST_ASSERT_TRUE(parseAdsbResponse(R"({"msg":"No error","now":1797797690002})", homeOptions(),
                                                       out).valid);
}

void test_parser_rejects_bad_payloads() {
  NearbyList out;
  TEST_ASSERT_FALSE(parseAdsbResponse(R"({"ac":[{"hex":"abc","lat":51.4)", homeOptions(),
                                                            out).valid);
  TEST_ASSERT_FALSE(parseAdsbResponse("<html>502 Bad Gateway</html>", homeOptions(), out).valid);
  TEST_ASSERT_FALSE(parseAdsbResponse(R"({"detail":"Too Many Requests"})", homeOptions(), out).valid);
  TEST_ASSERT_EQUAL_INT(0, out.count);
}

void test_normalise_callsign() {
  char cs[9];
  TEST_ASSERT_TRUE(normaliseCallsign(" baw12a  ", cs, sizeof(cs)));
  TEST_ASSERT_EQUAL_STRING("BAW12A", cs);
  TEST_ASSERT_FALSE(normaliseCallsign("        ", cs, sizeof(cs)));
  TEST_ASSERT_FALSE(normaliseCallsign("BAW-12", cs, sizeof(cs)));
  TEST_ASSERT_FALSE(normaliseCallsign("ABCDEFGHI", cs, sizeof(cs)));
  TEST_ASSERT_EQUAL_STRING("", cs);
}

// ---------------------------------------------------------------- routes

void test_adsbdb_route_parsing() {
  RouteInfo r;
  TEST_ASSERT_EQUAL(RouteParse::Found, parseAdsbdbRoute(200, kAdsbdbFound, r));
  TEST_ASSERT_EQUAL_STRING("British Airways", r.airline);
  TEST_ASSERT_EQUAL_STRING("LHR", r.originIata);
  TEST_ASSERT_EQUAL_STRING("London", r.originCity);
  TEST_ASSERT_EQUAL_STRING("NCE", r.destIata);
  TEST_ASSERT_EQUAL_STRING("Nice", r.destCity);
  TEST_ASSERT_TRUE(r.hasDestPos);
  TEST_ASSERT_FLOAT_WITHIN(1e-4, 43.6584, r.destLat);
  TEST_ASSERT_FLOAT_WITHIN(1e-4, 7.21587, r.destLon);
  TEST_ASSERT_EQUAL(RouteParse::NotFound, parseAdsbdbRoute(404, R"({"response":"unknown callsign"})", r));
  TEST_ASSERT_EQUAL(RouteParse::Error, parseAdsbdbRoute(429, "", r));
  TEST_ASSERT_EQUAL(RouteParse::Error, parseAdsbdbRoute(503, "oops", r));
  TEST_ASSERT_EQUAL(RouteParse::Error, parseAdsbdbRoute(200, R"({"response":{"flightroute":)", r));
}

void test_hexdb_route_parsing() {
  // Live response for KMM102 (adsbdb has no route for it).
  static const char kHexdb[] =
      R"JSON({"callsign": "KMM102", "origin": {"icao": "LMML", "iata": "MLA", "name": "Malta International Airport (Luqa Airport)", "country_code": "MT", "region": "Luqa", "latitude": 35.8575, "longitude": 14.4775}, "destination": {"icao": "EGLL", "iata": "LHR", "name": "Heathrow Airport", "country_code": "GB", "region": "England", "latitude": 51.4775, "longitude": -0.461389}, "airports": [], "updated_at": "2025-05-18T18:30:22Z"})JSON";
  RouteInfo r;
  TEST_ASSERT_EQUAL(RouteParse::Found, parseHexdbRoute(200, kHexdb, r));
  TEST_ASSERT_TRUE(r.fromHexdb);
  TEST_ASSERT_EQUAL_STRING("MLA", r.originIata);
  TEST_ASSERT_EQUAL_STRING("Malta International", r.originCity);
  TEST_ASSERT_EQUAL_STRING("LHR", r.destIata);
  TEST_ASSERT_EQUAL_STRING("Heathrow", r.destCity);
  TEST_ASSERT_TRUE(r.hasDestPos);
  TEST_ASSERT_FLOAT_WITHIN(1e-4, 51.4775, r.destLat);

  // No IATA code: ICAO; no name: region.
  TEST_ASSERT_EQUAL(RouteParse::Found,
                    parseHexdbRoute(200, R"({"origin":{"icao":"EGLL","iata":"","name":"Heathrow Airport"},
                                             "destination":{"icao":"LXGB","region":"Gibraltar"}})",
                                    r));
  TEST_ASSERT_EQUAL_STRING("EGLL", r.originIata);
  TEST_ASSERT_EQUAL_STRING("Gibraltar", r.destCity);
  TEST_ASSERT_FALSE(r.hasDestPos);

  TEST_ASSERT_EQUAL(RouteParse::NotFound,
                    parseHexdbRoute(404, R"({"error":{"status":404,"code":"route_not_found"}})", r));
  TEST_ASSERT_EQUAL(RouteParse::NotFound, parseHexdbRoute(200, R"({"origin":{"iata":"MLA"}})", r));
  TEST_ASSERT_EQUAL(RouteParse::Error, parseHexdbRoute(429, "", r));
  TEST_ASSERT_EQUAL(RouteParse::Error, parseHexdbRoute(403, "", r));
}

// Fake fetcher for lookupRoute(): scripted results per source, counting calls.
RouteParse fakeResult[2];
int fakeCalls[2];
RouteParse fakeFetch(RouteSource src, const char*, RouteInfo& out, uint32_t& retryAfterMs) {
  const int i = static_cast<int>(src);
  ++fakeCalls[i];
  out = RouteInfo();
  std::strcpy(out.originIata, i ? "MLA" : "LHR");
  std::strcpy(out.destIata, i ? "LHR" : "NCE");
  out.fromHexdb = i == 1;
  retryAfterMs = fakeResult[i] == RouteParse::Error ? 60000 : 0;
  return fakeResult[i];
}

void test_hexdb_only_after_adsbdb_has_no_route() {
  auto run = [](RouteParse adsbdb, RouteParse hexdb, RouteCache& cache, SourceGate& a, SourceGate& h,
                uint64_t now = 0) {
    fakeResult[0] = adsbdb;
    fakeResult[1] = hexdb;
    fakeCalls[0] = fakeCalls[1] = 0;
    return lookupRoute("TST1", now, cache, a, h, fakeFetch);
  };
  {  // adsbdb hit: hexdb never asked
    RouteCache c;
    SourceGate a(2000, 120000, 1800000), h(2000, 120000, 1800000);
    TEST_ASSERT_TRUE(run(RouteParse::Found, RouteParse::Found, c, a, h));
    TEST_ASSERT_EQUAL_INT(0, fakeCalls[1]);
    TEST_ASSERT_FALSE(c.find("TST1", 0)->fromHexdb);
  }
  {  // adsbdb error (transport, 5xx, 429): back off adsbdb, no hexdb, nothing cached
    RouteCache c;
    SourceGate a(2000, 120000, 1800000), h(2000, 120000, 1800000);
    run(RouteParse::Error, RouteParse::Found, c, a, h);
    TEST_ASSERT_EQUAL_INT(0, fakeCalls[1]);
    TEST_ASSERT_TRUE(c.shouldFetch("TST1", 0));
    TEST_ASSERT_FALSE(a.ready(59999));  // Retry-After obeyed
    TEST_ASSERT_FALSE(run(RouteParse::Found, RouteParse::Found, c, a, h, 1000));  // nothing sent while backing off
    TEST_ASSERT_EQUAL_INT(0, fakeCalls[0]);
  }
  {  // adsbdb miss: exactly one hexdb request, its hit cached with its source
    RouteCache c;
    SourceGate a(2000, 120000, 1800000), h(2000, 120000, 1800000);
    run(RouteParse::NotFound, RouteParse::Found, c, a, h);
    TEST_ASSERT_EQUAL_INT(1, fakeCalls[0]);
    TEST_ASSERT_EQUAL_INT(1, fakeCalls[1]);
    TEST_ASSERT_TRUE(c.find("TST1", 0)->fromHexdb);
    TEST_ASSERT_EQUAL_STRING("MLA", c.find("TST1", 0)->originIata);
  }
  {  // double miss: cached as unknown, not retried
    RouteCache c;
    SourceGate a(2000, 120000, 1800000), h(2000, 120000, 1800000);
    run(RouteParse::NotFound, RouteParse::NotFound, c, a, h);
    TEST_ASSERT_NULL(c.find("TST1", 0));
    TEST_ASSERT_FALSE(c.shouldFetch("TST1", 0));
  }
  {  // hexdb error: hexdb backs off; the callsign waits only until hexdb may be asked again
    RouteCache c;
    SourceGate a(2000, 120000, 1800000), h(2000, 120000, 1800000);
    run(RouteParse::NotFound, RouteParse::Error, c, a, h);
    TEST_ASSERT_FALSE(c.shouldFetch("TST1", 119999));  // adsbdb not re-asked every poll
    TEST_ASSERT_TRUE(c.shouldFetch("TST1", 120000));   // hexdb backoff over: tried again
    TEST_ASSERT_FALSE(h.ready(119999));
    run(RouteParse::NotFound, RouteParse::Found, c, a, h, 120000);
    TEST_ASSERT_EQUAL_INT(1, fakeCalls[1]);
    TEST_ASSERT_TRUE(c.find("TST1", 120000)->fromHexdb);
  }
  {  // adsbdb miss while hexdb is backing off: not a double miss, so not cached for 6 h
    RouteCache c;
    SourceGate a(2000, 120000, 1800000), h(2000, 120000, 1800000);
    h.onAttempt(0);
    h.onFailure(0, 300000);  // hexdb asked us to wait 5 min
    run(RouteParse::NotFound, RouteParse::Found, c, a, h, 10000);
    TEST_ASSERT_EQUAL_INT(1, fakeCalls[0]);
    TEST_ASSERT_EQUAL_INT(0, fakeCalls[1]);
    TEST_ASSERT_FALSE(c.shouldFetch("TST1", 299999));
    TEST_ASSERT_TRUE(c.shouldFetch("TST1", 300000));  // retried once hexdb is ready
    run(RouteParse::NotFound, RouteParse::Found, c, a, h, 300000);
    TEST_ASSERT_EQUAL_INT(1, fakeCalls[1]);
    TEST_ASSERT_EQUAL_STRING("MLA", c.find("TST1", 300000)->originIata);
  }
}

void test_copy_utf8_does_not_split_characters() {
  char buf[6];
  copyUtf8(buf, sizeof(buf), "C\xC3\xB4te d'Azur");  // "Côte..."
  TEST_ASSERT_EQUAL_STRING("C\xC3\xB4te", buf);
  char tiny[3];
  copyUtf8(tiny, sizeof(tiny), "C\xC3\xB4");  // would cut inside "ô"
  TEST_ASSERT_EQUAL_STRING("C", tiny);
}

void test_route_cache_hits_and_misses() {
  RouteCache cache;
  RouteInfo r;
  parseAdsbdbRoute(200, kAdsbdbFound, r);
  uint64_t t = 1000;
  TEST_ASSERT_TRUE(cache.shouldFetch("BAW352", t));
  cache.recordFound("BAW352", r, t);
  TEST_ASSERT_FALSE(cache.shouldFetch("BAW352", t + 60000));
  TEST_ASSERT_NOT_NULL(cache.find("BAW352", t + 60000));
  TEST_ASSERT_NULL(cache.find("BAW352", t + RouteCache::kFoundTtlMs));

  cache.recordNotFound("ZZZ999", t);
  TEST_ASSERT_FALSE(cache.shouldFetch("ZZZ999", t + 1000));
  TEST_ASSERT_NULL(cache.find("ZZZ999", t + 1000));
  TEST_ASSERT_TRUE(cache.shouldFetch("ZZZ999", t + RouteCache::kMissTtlMs));
  TEST_ASSERT_FALSE(cache.shouldFetch("", t));
}

void test_route_cache_evicts_least_recently_used() {
  RouteCache cache;
  RouteInfo r;
  char cs[9];
  for (int i = 0; i < RouteCache::kCapacity; ++i) {
    std::snprintf(cs, sizeof(cs), "CS%d", i);
    cache.recordFound(cs, r, 1000 + i);
  }
  TEST_ASSERT_NOT_NULL(cache.find("CS0", 5000));  // touch CS0 so CS1 becomes oldest
  cache.recordFound("NEW1", r, 6000);
  TEST_ASSERT_NOT_NULL(cache.find("CS0", 7000));
  TEST_ASSERT_NULL(cache.find("CS1", 7000));
  TEST_ASSERT_NOT_NULL(cache.find("NEW1", 7000));
}

// ---------------------------------------------------------------- scheduling / rate limits

void test_retry_after_parsing() {
  uint32_t ms = 0;
  TEST_ASSERT_TRUE(parseRetryAfter("120", 0, ms));
  TEST_ASSERT_EQUAL_UINT32(120000, ms);
  TEST_ASSERT_TRUE(parseRetryAfter("999999", 0, ms));
  TEST_ASSERT_EQUAL_UINT32(3600000, ms);  // capped
  const int64_t target = unixFromUtc(1994, 11, 6, 8, 49, 37);
  TEST_ASSERT_EQUAL_INT64(784111777, target);
  TEST_ASSERT_TRUE(parseRetryAfter("Sun, 06 Nov 1994 08:49:37 GMT", target - 30, ms));
  TEST_ASSERT_EQUAL_UINT32(30000, ms);
  TEST_ASSERT_FALSE(parseRetryAfter("Sun, 06 Nov 1994 08:49:37 GMT", 0, ms));  // clock unknown
  TEST_ASSERT_FALSE(parseRetryAfter("soon", 1, ms));
  TEST_ASSERT_FALSE(parseRetryAfter("12abc", 1, ms));
  TEST_ASSERT_FALSE(parseRetryAfter(nullptr, 1, ms));
}

void test_http_status_classification() {
  TEST_ASSERT_EQUAL(FetchOutcome::Success, classifyHttpStatus(200));
  TEST_ASSERT_EQUAL(FetchOutcome::RateLimited, classifyHttpStatus(429));
  TEST_ASSERT_EQUAL(FetchOutcome::ServerError, classifyHttpStatus(503));
  TEST_ASSERT_EQUAL(FetchOutcome::ClientError, classifyHttpStatus(404));
  TEST_ASSERT_EQUAL(FetchOutcome::NetworkError, classifyHttpStatus(-1));
}

void test_planner_primary_cadence() {
  FetchPlanner p(30000, 400);
  uint64_t t = 0;
  TEST_ASSERT_EQUAL(DataSource::AdsbFi, p.next(t));
  p.onAttempt(DataSource::AdsbFi, t);
  p.onResult(DataSource::AdsbFi, FetchOutcome::Success, t + 500, 0);
  TEST_ASSERT_EQUAL(DataSource::None, p.next(t + 29000));
  TEST_ASSERT_EQUAL(DataSource::AdsbFi, p.next(t + 30500));
}

void test_planner_falls_back_within_daily_budget() {
  FetchPlanner p(30000, 400);
  TEST_ASSERT_EQUAL_UINT32(216000, p.fallbackMinIntervalMs());  // 86400 s / 400
  uint64_t t = 0;
  p.onAttempt(DataSource::AdsbFi, t);
  p.onResult(DataSource::AdsbFi, FetchOutcome::ServerError, t, 0);
  TEST_ASSERT_EQUAL(DataSource::AdsbLol, p.next(t));  // immediately try the fallback
  p.onAttempt(DataSource::AdsbLol, t);
  p.onResult(DataSource::AdsbLol, FetchOutcome::Success, t, 0);

  // Next poll: primary has recovered from its 30 s backoff and is preferred again.
  t += 30000;
  TEST_ASSERT_EQUAL(DataSource::AdsbFi, p.next(t));
  p.onAttempt(DataSource::AdsbFi, t);
  p.onResult(DataSource::AdsbFi, FetchOutcome::NetworkError, t, 0);
  // Fallback was used <216 s ago: wait rather than exceed the adsb.lol budget.
  TEST_ASSERT_EQUAL(DataSource::None, p.next(t));
  TEST_ASSERT_EQUAL(DataSource::None, p.next(t + 59999));  // primary backoff now 60 s
  TEST_ASSERT_EQUAL(DataSource::AdsbFi, p.next(t + 60000));

  // Over any 24 h period fallback-only operation cannot exceed the budget.
  FetchPlanner q(30000, 400);
  int fallbackCalls = 0;
  for (uint64_t now = 0; now < 86400000ULL; now += 1000) {
    DataSource s = q.next(now);
    if (s == DataSource::None) continue;
    q.onAttempt(s, now);
    if (s == DataSource::AdsbLol) {
      ++fallbackCalls;
      q.onResult(s, FetchOutcome::Success, now, 0);
    } else {
      q.onResult(s, FetchOutcome::ServerError, now, 0);
    }
  }
  TEST_ASSERT_TRUE(fallbackCalls <= 400);
  TEST_ASSERT_TRUE(fallbackCalls > 300);
}

void test_planner_obeys_retry_after_and_backoff_cap() {
  FetchPlanner p(30000, 0);  // fallback disabled
  uint64_t t = 0;
  p.onAttempt(DataSource::AdsbFi, t);
  p.onResult(DataSource::AdsbFi, FetchOutcome::RateLimited, t, 300000);
  TEST_ASSERT_EQUAL(DataSource::None, p.next(t + 299999));
  TEST_ASSERT_EQUAL(DataSource::AdsbFi, p.next(t + 300000));

  SourceGate g(1000, 30000, 600000);
  for (int i = 0; i < 20; ++i) g.onFailure(0, 0);
  TEST_ASSERT_EQUAL_UINT64(600000, g.nextAllowedMs());
}

// ---------------------------------------------------------------- screen model

AppStatus statusWithSnapshot(const char* json) {
  AppStatus st;
  st.wifiConnected = true;
  st.hasSnapshot = true;
  parseAdsbResponse(json, homeOptions(), st.snapshot);
  st.snapshotSource = DataSource::AdsbFi;
  st.snapshotMs = 100000;
  st.nowMs = 100000;
  std::strcpy(st.snapshotTime, "14:32");
  return st;
}

void test_screen_waiting_states() {
  AppStatus st;
  TEST_ASSERT_EQUAL_STRING("Connecting to Wi-Fi", buildScreenModel(st).headline.c_str());
  st.wifiConnected = true;

  TEST_ASSERT_EQUAL_STRING("Looking for aircraft", buildScreenModel(st).headline.c_str());
  std::strcpy(st.lastError, "adsb.fi HTTP 503");
  ScreenModel m = buildScreenModel(st);
  TEST_ASSERT_EQUAL(ScreenModel::Kind::Waiting, m.kind);
  TEST_ASSERT_EQUAL_STRING("No flight data yet", m.headline.c_str());
  TEST_ASSERT_EQUAL_STRING("adsb.fi HTTP 503", m.detail.c_str());
}

void test_screen_flights_with_route() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  RouteInfo r;
  parseAdsbdbRoute(200, kAdsbdbFound, r);
  st.routes[0] = &r;
  ScreenModel m = buildScreenModel(st);
  TEST_ASSERT_EQUAL(ScreenModel::Kind::Flights, m.kind);
  TEST_ASSERT_FALSE(m.stale);
  TEST_ASSERT_EQUAL_STRING("", m.banner.c_str());
  TEST_ASSERT_EQUAL_STRING("PIA758", m.heroIdent.c_str());
  TEST_ASSERT_EQUAL_STRING("British Airways", m.heroAirline.c_str());
  TEST_ASSERT_EQUAL_STRING("LHR", m.originCode.c_str());
  TEST_ASSERT_EQUAL_STRING("Nice", m.destCity.c_str());
  TEST_ASSERT_EQUAL_STRING("B772  AP-BGK", m.heroAircraft.c_str());
  TEST_ASSERT_EQUAL_STRING("2,225 ft", m.heroAlt.c_str());
  TEST_ASSERT_EQUAL_STRING("183 kt", m.heroSpeed.c_str());
  TEST_ASSERT_EQUAL_STRING("1.1 km", m.heroDist.c_str());
  TEST_ASSERT_EQUAL_STRING("N 0\xC2\xB0", m.heroDir.c_str());
  TEST_ASSERT_EQUAL_STRING("7 aircraft within 15 km", m.listHeader.c_str());
  TEST_ASSERT_EQUAL_INT(6, m.rowCount);  // 7 in radius, 6 visible
  TEST_ASSERT_EQUAL_STRING("G-HELI", m.rows[1].ident.c_str());  // no callsign -> registration
  TEST_ASSERT_EQUAL_STRING("--", m.rows[1].alt.c_str());
  TEST_ASSERT_EQUAL_STRING("Data: adsb.fi | Routes: adsbdb.com", m.credit.c_str());
  TEST_ASSERT_EQUAL_STRING("Updated 14:32", m.updated.c_str());

  // The map gets every aircraft in the radius, not just the listed ones.
  TEST_ASSERT_EQUAL_INT(7, m.blipCount);
  TEST_ASSERT_EQUAL_INT(270, m.blips[0].trackDeg);  // hero, 270.3 rounded to 10 degrees
  TEST_ASSERT_EQUAL_INT(-1, m.blips[1].trackDeg);  // G-HELI has no track
  TEST_ASSERT_FLOAT_WITHIN(0.5, 90.0, m.blips[1].bearingDeg);
}

void test_screen_map_positions_only_matter_in_map_view() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  ScreenModel a = buildScreenModel(st);
  ScreenModel b = a;
  b.blips[6].bearingDeg += 5;  // an aircraft not in the side list moves
  TEST_ASSERT_TRUE(a.contentKey() == b.contentKey());
  TEST_ASSERT_FALSE(a.contentKey(true) == b.contentKey(true));
  TEST_ASSERT_FALSE(a.contentKey() == a.contentKey(true));

  // A full trail that shifts by one point (same count, hero unmoved) still redraws the map.
  a.trailCount = kTrailPoints;
  for (int i = 0; i < kTrailPoints; ++i) a.trail[i] = PolarPoint{static_cast<float>(i + 1), 90};
  b = a;
  for (int i = 0; i < kTrailPoints; ++i) b.trail[i].distanceKm += 1;
  TEST_ASSERT_TRUE(a.contentKey() == b.contentKey());
  TEST_ASSERT_FALSE(a.contentKey(true) == b.contentKey(true));
}

void test_screen_credit_follows_actual_source_and_route_absence() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  st.snapshotSource = DataSource::AdsbLol;
  ScreenModel m = buildScreenModel(st);
  TEST_ASSERT_EQUAL_STRING("Data: adsb.lol (ODbL)", m.credit.c_str());
  TEST_ASSERT_EQUAL_STRING("", m.originCode.c_str());
}

void test_screen_empty_vs_stale() {
  AppStatus st = statusWithSnapshot(R"({"ac":[],"now":1})");
  std::strcpy(st.lastSeenCallsign, "BAW352");
  std::strcpy(st.lastSeenTime, "14:20");
  ScreenModel m = buildScreenModel(st);
  TEST_ASSERT_EQUAL(ScreenModel::Kind::Empty, m.kind);
  TEST_ASSERT_EQUAL_STRING("Clear skies", m.headline.c_str());
  TEST_ASSERT_EQUAL_STRING("No aircraft within 15 km - last: BAW352 at 14:20", m.detail.c_str());

  st.nowMs = st.snapshotMs + st.staleAfterMs + 1;
  std::strcpy(st.lastError, "adsb.fi timeout");
  m = buildScreenModel(st);
  TEST_ASSERT_TRUE(m.stale);
  TEST_ASSERT_EQUAL_STRING("No current data", m.headline.c_str());
  TEST_ASSERT_EQUAL_STRING("STALE - last data 14:32 - adsb.fi timeout", m.banner.c_str());

  // A stale flight snapshot keeps its content but is marked.
  AppStatus f = statusWithSnapshot(kMixedResponse);
  f.nowMs = f.snapshotMs + f.staleAfterMs + 1;
  f.wifiConnected = false;
  m = buildScreenModel(f);
  TEST_ASSERT_EQUAL(ScreenModel::Kind::Flights, m.kind);
  TEST_ASSERT_EQUAL_STRING("PIA758", m.heroIdent.c_str());
  TEST_ASSERT_EQUAL_STRING("STALE - last data 14:32 - Wi-Fi down", m.banner.c_str());
}

void test_screen_content_key_ignores_clock_only_changes() {
  AppStatus a = statusWithSnapshot(kMixedResponse);
  AppStatus b = a;
  std::strcpy(b.snapshotTime, "14:33");
  TEST_ASSERT_TRUE(buildScreenModel(a).contentKey() == buildScreenModel(b).contentKey());
  b.snapshot.items[0].altitudeFt += 100;
  TEST_ASSERT_FALSE(buildScreenModel(a).contentKey() == buildScreenModel(b).contentKey());
}

// ---------------------------------------------------------------- radar geometry

void test_radar_offset_north_up_and_clamped() {
  Offset o = radarOffset(15.0, 0, 15.0, 100);  // due north on the outer ring
  TEST_ASSERT_EQUAL_INT(0, o.dx);
  TEST_ASSERT_EQUAL_INT(-100, o.dy);
  o = radarOffset(7.5, 90, 15.0, 100);  // east, half range
  TEST_ASSERT_EQUAL_INT(50, o.dx);
  TEST_ASSERT_EQUAL_INT(0, o.dy);
  o = radarOffset(15.0, 225, 15.0, 100);  // south-west
  TEST_ASSERT_EQUAL_INT(-71, o.dx);
  TEST_ASSERT_EQUAL_INT(71, o.dy);
  o = radarOffset(30.0, 180, 15.0, 100);  // beyond range: clamped to the ring
  TEST_ASSERT_EQUAL_INT(0, o.dx);
  TEST_ASSERT_EQUAL_INT(100, o.dy);
  o = radarOffset(0.0, 123, 15.0, 100);
  TEST_ASSERT_EQUAL_INT(0, o.dx);
  TEST_ASSERT_EQUAL_INT(0, o.dy);
}

void test_radar_matches_parsed_aircraft_position() {
  NearbyList out;
  parseAdsbResponse(kMixedResponse, homeOptions(), out);
  // aaa002 is due east of home at ~3.7 km.
  const Aircraft& heli = out.items[1];
  Offset o = radarOffset(heli.distanceKm, heli.bearingDeg, 15.0, 100);
  TEST_ASSERT_INT_WITHIN(1, 25, o.dx);
  TEST_ASSERT_INT_WITHIN(1, 0, o.dy);
}

void test_plane_icon_rotates_with_track() {
  Triangle t[kPlaneTriangles];
  TEST_ASSERT_EQUAL_INT(kPlaneTriangles, planeIcon(0, 10, t));
  TEST_ASSERT_EQUAL_INT(0, t[0].a.dx);  // nose points up (north)
  TEST_ASSERT_EQUAL_INT(-10, t[0].a.dy);
  planeIcon(90, 10, t);
  TEST_ASSERT_EQUAL_INT(10, t[0].a.dx);  // nose points right (east)
  TEST_ASSERT_EQUAL_INT(0, t[0].a.dy);
  planeIcon(180, 10, t);
  TEST_ASSERT_EQUAL_INT(0, t[0].a.dx);
  TEST_ASSERT_EQUAL_INT(10, t[0].a.dy);
  // Wing tips stay symmetric about the fuselage after rotation.
  planeIcon(45, 10, t);
  TEST_ASSERT_EQUAL_INT(-t[2].a.dx, t[2].b.dy);
}

// One aircraft per hex at the given distance (bearing 90), in list order.
void setAircraft(NearbyList& list, std::initializer_list<const char*> hexes, double distKm) {
  list.clear();
  for (const char* hex : hexes) {
    Aircraft& a = list.items[list.count++];
    a = Aircraft();
    std::strcpy(a.hex, hex);
    a.distanceKm = distKm;
    a.bearingDeg = 90;
  }
}

void test_trail_keeps_recent_positions_oldest_first() {
  static NearbyList list;
  TrailStore trails;
  for (int i = 0; i < kTrailPoints + 3; ++i) {
    setAircraft(list, {"abc123"}, i);
    trails.update(list, i * 30000ULL);
  }
  trails.update(list, 450000);  // same position again: not a new point
  const Trail* t = trails.find("abc123");
  TEST_ASSERT_NOT_NULL(t);
  TEST_ASSERT_EQUAL_INT(kTrailPoints, t->count);
  TEST_ASSERT_EQUAL_FLOAT(3, t->points[0].distanceKm);  // the 3 oldest were dropped
  TEST_ASSERT_EQUAL_FLOAT(kTrailPoints + 2, t->points[kTrailPoints - 1].distanceKm);
  TEST_ASSERT_NULL(trails.find("ffffff"));
  TEST_ASSERT_NULL(trails.find(""));
}

void test_trail_expires_and_reuses_slots() {
  static NearbyList list;
  TrailStore trails(60000);
  setAircraft(list, {"old001"}, 5);
  trails.update(list, 0);
  setAircraft(list, {"new001"}, 5);
  trails.update(list, 30000);
  TEST_ASSERT_NOT_NULL(trails.find("old001"));  // unseen, but not for long
  trails.update(list, 70000);
  TEST_ASSERT_NULL(trails.find("old001"));  // expired

  // When every slot is taken, a newcomer replaces the least recently seen aircraft,
  // never one in the current snapshot.
  static char hexes[kMaxAircraft][8];
  list.clear();
  for (int i = 0; i < kMaxAircraft; ++i) {
    std::snprintf(hexes[i], sizeof(hexes[i]), "a%05d", i);
    Aircraft& a = list.items[list.count++];
    a = Aircraft();
    std::strcpy(a.hex, hexes[i]);
    a.distanceKm = 1;
  }
  trails.update(list, 80000);  // new001 (seen at 70000) is now the least recent
  TEST_ASSERT_NULL(trails.find("new001"));
  std::strcpy(list.items[0].hex, "b00000");  // a00000 leaves, b00000 arrives
  list.items[1].distanceKm = 2;
  trails.update(list, 90000);
  TEST_ASSERT_NULL(trails.find("a00000"));
  TEST_ASSERT_EQUAL_INT(1, trails.find("b00000")->count);
  TEST_ASSERT_EQUAL_INT(2, trails.find(hexes[1])->count);  // history kept
}

void test_screen_highlight_and_trail() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  TrailStore trails;
  trails.update(st.snapshot, 0);
  st.heroTrail = trails.find(heroAircraft(st)->hex);
  ScreenModel m = buildScreenModel(st);
  TEST_ASSERT_EQUAL_INT(0, m.highlight);  // nearest by default
  TEST_ASSERT_EQUAL_INT(1, m.trailCount);
  TEST_ASSERT_EQUAL_FLOAT(m.blips[0].distanceKm, m.trail[0].distanceKm);

  st.highlighted = 1;
  m = buildScreenModel(st);
  TEST_ASSERT_EQUAL_INT(1, m.highlight);
  TEST_ASSERT_EQUAL_STRING("G-HELI", m.heroIdent.c_str());
  TEST_ASSERT_EQUAL_INT(1, m.highlightedRow);
  TEST_ASSERT_EQUAL_STRING("PIA758", m.rows[0].ident.c_str());  // nearest stays first
  TEST_ASSERT_EQUAL_STRING("G-HELI", m.rows[m.highlightedRow].ident.c_str());

  st.highlighted = 99;  // out of range: back to the nearest
  TEST_ASSERT_EQUAL_STRING("PIA758", buildScreenModel(st).heroIdent.c_str());
}

void test_selection_follows_hex_until_aircraft_leaves() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  stepHighlight(st, 1);
  NearbyList next = st.snapshot;
  // The chosen aircraft now has a callsign and is the farthest away.
  for (int i = 1; i < next.count - 1; ++i) next.items[i] = st.snapshot.items[i + 1];
  next.items[next.count - 1] = st.snapshot.items[1];
  std::strcpy(next.items[next.count - 1].callsign, "NEW123");
  replaceSnapshot(st, next);
  TEST_ASSERT_EQUAL_STRING("aaa002", heroAircraft(st)->hex);
  const ScreenModel m = buildScreenModel(st);
  TEST_ASSERT_EQUAL_INT(next.count - 1, m.highlight);
  TEST_ASSERT_EQUAL_INT(6, m.rowCount);
  TEST_ASSERT_EQUAL_STRING("NEW123", m.rows[m.highlightedRow].ident.c_str());

  --next.count;
  replaceSnapshot(st, next);
  TEST_ASSERT_EQUAL_STRING("aaa001", heroAircraft(st)->hex);
  next.clear();
  replaceSnapshot(st, next);
  stepHighlight(st, -1);
  TEST_ASSERT_NULL(heroAircraft(st));
}

void test_knob_steps_wrap_and_change_the_overview_key() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  st.snapshot.items[1] = st.snapshot.items[0];  // identical rendered details
  const std::string before = buildScreenModel(st).contentKey();
  stepHighlight(st, st.snapshot.count + 1);
  TEST_ASSERT_EQUAL_INT(1, buildScreenModel(st).highlightedRow);
  TEST_ASSERT_TRUE(before != buildScreenModel(st).contentKey());
  stepHighlight(st, -2);
  TEST_ASSERT_EQUAL_INT(st.snapshot.count - 1, buildScreenModel(st).highlight);
  stepHighlight(st, 1);
  TEST_ASSERT_TRUE(before == buildScreenModel(st).contentKey());
}

void test_list_rows_show_routes_with_ident_fallback() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  RouteInfo r;
  parseAdsbdbRoute(200, kAdsbdbFound, r);
  st.routes[1] = &r;
  ScreenModel m = buildScreenModel(st);
  TEST_ASSERT_EQUAL_STRING("LHR", m.rows[1].origin.c_str());
  TEST_ASSERT_EQUAL_STRING("NCE", m.rows[1].dest.c_str());
  TEST_ASSERT_EQUAL_STRING("EC35", m.rows[1].type.c_str());  // details kept beside the route
  TEST_ASSERT_EQUAL_STRING("", m.rows[0].origin.c_str());     // unknown: falls back to the ident
  TEST_ASSERT_EQUAL_STRING("PIA758", m.rows[0].ident.c_str());
  TEST_ASSERT_EQUAL_STRING("", m.originCode.c_str());         // the hero's own route is separate
  TEST_ASSERT_EQUAL_STRING("Data: adsb.fi | Routes: adsbdb.com", m.credit.c_str());
  const std::string withRoute = m.contentKey();
  st.routes[1] = nullptr;
  TEST_ASSERT_TRUE(withRoute != buildScreenModel(st).contentKey());

  // The list window follows the highlight past the sixth row.
  st.highlighted = 6;
  TEST_ASSERT_EQUAL_INT(1, firstListed(st));
  st.highlighted = 99;
  TEST_ASSERT_EQUAL_INT(0, firstListed(st));
}

void test_destination_marker_on_radar_or_ring() {
  // Far destination due east of a plane at the centre: on the ring.
  Offset o = destinationMarker({0, 0}, 90, 800, 15, 100);
  TEST_ASSERT_EQUAL_INT(100, o.dx);
  TEST_ASSERT_EQUAL_INT(0, o.dy);
  // From a plane north of centre, the eastward line meets the ring at x = sqrt(100^2 - 50^2).
  o = destinationMarker({0, -50}, 90, 800, 15, 100);
  TEST_ASSERT_EQUAL_INT(87, o.dx);
  TEST_ASSERT_EQUAL_INT(-50, o.dy);
  // An airport inside the radius is drawn at its own position (5 km north of the plane).
  o = destinationMarker({0, 0}, 0, 5, 15, 100);
  TEST_ASSERT_EQUAL_INT(0, o.dx);
  TEST_ASSERT_EQUAL_INT(-33, o.dy);
  // A plane on the ring heading outwards stays on the ring.
  o = destinationMarker({0, -100}, 0, 800, 15, 100);
  TEST_ASSERT_EQUAL_INT(0, o.dx);
  TEST_ASSERT_EQUAL_INT(-100, o.dy);
}

void test_screen_destination_for_hero_route() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  ScreenModel m = buildScreenModel(st);
  TEST_ASSERT_FALSE(m.hasDestination);  // route unknown: nothing to draw
  const std::string without = m.contentKey(true);

  RouteInfo r;
  parseAdsbdbRoute(200, kAdsbdbFound, r);
  st.routes[0] = &r;
  m = buildScreenModel(st);
  TEST_ASSERT_TRUE(m.hasDestination);
  const Aircraft& hero = st.snapshot.items[0];
  TEST_ASSERT_FLOAT_WITHIN(0.01, bearingDeg(hero.lat, hero.lon, 43.6584, 7.21587), m.destBearingDeg);
  TEST_ASSERT_FLOAT_WITHIN(1, 144, m.destBearingDeg);  // Nice is SE of London
  TEST_ASSERT_FLOAT_WITHIN(30, 1030, m.destDistanceKm);
  TEST_ASSERT_TRUE(without != m.contentKey(true));
  TEST_ASSERT_TRUE(buildScreenModel(statusWithSnapshot(kMixedResponse)).contentKey() !=
                   m.contentKey());  // route text differs on the overview too
}

void test_route_credit_names_sources_shown() {
  AppStatus st = statusWithSnapshot(kMixedResponse);
  RouteInfo adsbdb, hexdb;
  parseAdsbdbRoute(200, kAdsbdbFound, adsbdb);
  hexdb = adsbdb;
  hexdb.fromHexdb = true;
  st.routes[1] = &hexdb;
  TEST_ASSERT_EQUAL_STRING("Data: adsb.fi | Routes: hexdb.io", buildScreenModel(st).credit.c_str());
  st.routes[0] = &adsbdb;
  TEST_ASSERT_EQUAL_STRING("Data: adsb.fi | Routes: adsbdb.com, hexdb.io", buildScreenModel(st).credit.c_str());
}

void test_format_helpers() {
  TEST_ASSERT_EQUAL_STRING("0", formatThousands(0).c_str());
  TEST_ASSERT_EQUAL_STRING("999", formatThousands(999).c_str());
  TEST_ASSERT_EQUAL_STRING("1,000", formatThousands(1000).c_str());
  TEST_ASSERT_EQUAL_STRING("-1,234,567", formatThousands(-1234567).c_str());
  TEST_ASSERT_EQUAL_STRING("14.9 km", formatDistanceKm(14.94).c_str());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_distance_known_city_pair);
  RUN_TEST(test_bearing_cardinals_and_antimeridian);
  RUN_TEST(test_compass_points);
  RUN_TEST(test_query_radius_rounds_up_to_whole_nm);
  RUN_TEST(test_parser_filters_and_sorts_nearest_first);
  RUN_TEST(test_parser_radius_is_exact);
  RUN_TEST(test_parser_real_adsbfi_excerpt);
  RUN_TEST(test_parser_empty_sky_is_ok_not_error);
  RUN_TEST(test_parser_rejects_bad_payloads);
  RUN_TEST(test_normalise_callsign);
  RUN_TEST(test_adsbdb_route_parsing);
  RUN_TEST(test_hexdb_route_parsing);
  RUN_TEST(test_hexdb_only_after_adsbdb_has_no_route);
  RUN_TEST(test_route_credit_names_sources_shown);
  RUN_TEST(test_copy_utf8_does_not_split_characters);
  RUN_TEST(test_route_cache_hits_and_misses);
  RUN_TEST(test_route_cache_evicts_least_recently_used);
  RUN_TEST(test_retry_after_parsing);
  RUN_TEST(test_http_status_classification);
  RUN_TEST(test_planner_primary_cadence);
  RUN_TEST(test_planner_falls_back_within_daily_budget);
  RUN_TEST(test_planner_obeys_retry_after_and_backoff_cap);
  RUN_TEST(test_screen_waiting_states);
  RUN_TEST(test_screen_flights_with_route);
  RUN_TEST(test_screen_credit_follows_actual_source_and_route_absence);
  RUN_TEST(test_screen_empty_vs_stale);
  RUN_TEST(test_screen_content_key_ignores_clock_only_changes);
  RUN_TEST(test_screen_map_positions_only_matter_in_map_view);
  RUN_TEST(test_radar_offset_north_up_and_clamped);
  RUN_TEST(test_radar_matches_parsed_aircraft_position);
  RUN_TEST(test_plane_icon_rotates_with_track);
  RUN_TEST(test_trail_keeps_recent_positions_oldest_first);
  RUN_TEST(test_trail_expires_and_reuses_slots);
  RUN_TEST(test_screen_highlight_and_trail);
  RUN_TEST(test_selection_follows_hex_until_aircraft_leaves);
  RUN_TEST(test_knob_steps_wrap_and_change_the_overview_key);
  RUN_TEST(test_list_rows_show_routes_with_ident_fallback);
  RUN_TEST(test_destination_marker_on_radar_or_ring);
  RUN_TEST(test_screen_destination_for_hero_route);
  RUN_TEST(test_format_helpers);
  return UNITY_END();
}
