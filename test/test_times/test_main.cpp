#include <unity.h>

#include "fd_flight_times.h"
#include "fd_screen_model.h"

using namespace fd;

#include <cstdlib>
#include <ctime>

void setUp() {
  // Display time zone (TZ_INFO on the device); fixtures below are UTC-based.
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();
}
void tearDown() {}

namespace {

// Documented AirLabs /flight example: airport-local strings plus UTC fields.
constexpr char kFlight[] = R"({"response":{"flight_icao":"AAL6","dep_iata":"OGG","arr_iata":"DFW",
  "dep_time":"2021-07-21 18:50","dep_time_ts":1626929400,"dep_time_utc":"2021-07-22 04:50",
  "arr_time":"2021-07-22 07:04","arr_time_ts":1626955440,"arr_time_utc":"2021-07-22 12:04",
  "dep_delayed":null,"arr_delayed":null,"status":"en-route"}})";

void times_render_in_display_time_zone() {
  FlightTimes times;
  TEST_ASSERT_TRUE(parseFlightTimes(200, kFlight, times) == TimesResult::Found);
  AppStatus status;
  status.hasSnapshot = true;
  status.snapshot.count = 1;
  status.snapshotSource = DataSource::AdsbFi;
  const ScreenModel without = buildScreenModel(status);
  status.heroTimes = &times;
  const ScreenModel hero = buildScreenModel(status);
  // 04:50 / 12:04 UTC in CEST, not the airport-local 18:50 / 07:04.
  TEST_ASSERT_EQUAL_STRING("Dep 06:50", hero.heroDep.c_str());
  TEST_ASSERT_EQUAL_STRING("Arr 14:04", hero.heroArr.c_str());
  TEST_ASSERT_EQUAL_STRING("Data: adsb.fi | Times: AirLabs", hero.credit.c_str());
  TEST_ASSERT_TRUE(without.contentKey() != hero.contentKey());
  TEST_ASSERT_TRUE(without.contentKey(true) != hero.contentKey(true));
  const ScreenModel overhead = buildOverheadModel(status.snapshot.items[0], nullptr, DataSource::AdsbFi, "", &times);
  TEST_ASSERT_EQUAL_STRING(hero.heroArr.c_str(), overhead.heroArr.c_str());
  TEST_ASSERT_EQUAL_STRING(hero.credit.c_str(), overhead.credit.c_str());
}

void optional_times_and_errors() {
  FlightTimes times;
  TEST_ASSERT_TRUE(parseFlightTimes(200, R"({"response":{"dep_time":"2026-12-22 08:50",
    "dep_time_utc":"2026-12-21 22:50","dep_estimated_utc":"2026-12-21 23:01","dep_actual_ts":1797894420,
    "dep_delayed":17,"arr_time_utc":"2026-12-22 26:99","arr_estimated_utc":"2026-12-22 06:34"}})", times) ==
                   TimesResult::Found);
  TEST_ASSERT_EQUAL_STRING("Dep 23:50/00:01e/00:07a +17m", formatFlightTime("Dep", times.departure).c_str());
  TEST_ASSERT_EQUAL_STRING("Arr 07:34e", formatFlightTime("Arr", times.arrival).c_str());
  // Airport-local strings alone cannot be converted, so they show nothing.
  TEST_ASSERT_TRUE(parseFlightTimes(200, R"({"response":{"dep_time":"2026-12-21 18:50",
    "arr_time":"2026-12-22 07:04"}})", times) == TimesResult::Missing);
  TEST_ASSERT_TRUE(parseFlightTimes(200, R"({"error":{"code":"not_found"}})", times) == TimesResult::Missing);
  TEST_ASSERT_FALSE(times.departure.available());
  TEST_ASSERT_TRUE(parseFlightTimes(200, R"({"response":{"dep_time_ts":null,"arr_time_utc":null}})", times) ==
                   TimesResult::Missing);
  TEST_ASSERT_TRUE(parseFlightTimes(429, "", times) == TimesResult::HourLimit);
  TEST_ASSERT_TRUE(parseFlightTimes(429, R"({"error":{"code":"month_limit_exceeded"}})", times) ==
                   TimesResult::MonthLimit);
  TEST_ASSERT_TRUE(parseFlightTimes(200, R"({"error":{"code":"wrong_params"}})", times) == TimesResult::Error);
  TEST_ASSERT_TRUE(parseFlightTimes(200, "{", times) == TimesResult::Error);
}

void cache_holds_hits_and_misses_by_callsign() {
  FlightTimes times;
  TEST_ASSERT_TRUE(parseFlightTimes(200, kFlight, times) == TimesResult::Found);
  FlightTimesCache cache;
  const int64_t now = 1797930000;
  times.arrival = {};
  times.arrival.scheduled = now + 3600;
  cache.record("AAL6", now, times);
  cache.record("BAW1", now, {});
  TEST_ASSERT_NOT_NULL(cache.find("AAL6", now + 3599));
  TEST_ASSERT_NULL(cache.find("AAL6", now + 3600));
  TEST_ASSERT_NULL(cache.find("BAW1", now));
  TEST_ASSERT_TRUE(cache.contains("BAW1", now + 6 * 3600 - 1));
  TEST_ASSERT_FALSE(cache.contains("BAW1", now + 6 * 3600));
  TEST_ASSERT_FALSE(cache.contains("BAW2", now));
}

void quota_survives_reload_and_resets_at_utc_midnight() {
  constexpr int64_t day = 20800LL * 86400;
  uint64_t stored = 0;
  TEST_ASSERT_EQUAL_UINT64(0, reserveTimesRequest(stored, 0, 30));
  TEST_ASSERT_EQUAL_UINT64(0, reserveTimesRequest(stored, day, 0));
  for (int i = 0; i < 30; ++i) {
    const int64_t now = day + i * kTimesRequestSpacingS;
    stored = reserveTimesRequest(stored, now, 1000);
    TEST_ASSERT_EQUAL_UINT(i + 1, timesRequestsUsed(stored));
    TEST_ASSERT_EQUAL_UINT64(0, reserveTimesRequest(stored, now + kTimesRequestSpacingS - 1, 30));
  }
  TEST_ASSERT_EQUAL_UINT64(0, reserveTimesRequest(stored, day + 86399, 30));
  TEST_ASSERT_EQUAL_UINT64(0, reserveTimesRequest(stored, day - 1, 30));
  stored = reserveTimesRequest(stored, day + 86400, 30);
  TEST_ASSERT_EQUAL_UINT(1, timesRequestsUsed(stored));
  stored = reserveTimesRequest(stored, day + 2 * 86400 - 1, 30);
  TEST_ASSERT_EQUAL_UINT64(0, reserveTimesRequest(stored, day + 2 * 86400, 30));
  TEST_ASSERT_EQUAL_UINT(1, timesRequestsUsed(reserveTimesRequest(stored, day + 2 * 86400 + 119, 30)));
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(times_render_in_display_time_zone);
  RUN_TEST(optional_times_and_errors);
  RUN_TEST(cache_holds_hits_and_misses_by_callsign);
  RUN_TEST(quota_survives_reload_and_resets_at_utc_midnight);
  return UNITY_END();
}
