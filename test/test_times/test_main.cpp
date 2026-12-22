#include <unity.h>

#include <cstring>
#include <utility>

#include "fd_flight_times.h"
#include "fd_screen_model.h"

using namespace fd;

void setUp() {}
void tearDown() {}

namespace {

// Free-plan response: scheduled times in each airport's local time.
constexpr char kFreeFlight[] = R"({"response":{"dep_iata":"OGG","arr_iata":"DFW",
  "dep_time":"2026-12-21 18:50","arr_time":"2026-12-22 07:04","flight_iata":"AA6",
  "flight_number":"6","airline_iata":"AA"}})";

void times_render_on_selected_hero_only() {
  FlightTimes times;
  TEST_ASSERT_TRUE(parseFlightTimes(200, kFreeFlight, times) == TimesResult::Found);
  AppStatus status;
  status.hasSnapshot = true;
  status.snapshot.count = 1;
  status.snapshotSource = DataSource::AdsbFi;
  const ScreenModel without = buildScreenModel(status);
  status.heroTimes = &times;
  const ScreenModel hero = buildScreenModel(status);
  TEST_ASSERT_EQUAL_STRING("Dep 18:50", hero.heroDep.c_str());
  TEST_ASSERT_EQUAL_STRING("Arr 07:04", hero.heroArr.c_str());
  TEST_ASSERT_EQUAL_STRING("Data: adsb.fi | Times: AirLabs (airport local)", hero.credit.c_str());
  TEST_ASSERT_TRUE(without.contentKey() != hero.contentKey());
}

void selection_lasts_until_the_plane_leaves() {
  AppStatus status;
  NearbyList list;
  list.count = 2;
  std::strcpy(list.items[0].hex, "aaaaaa");
  std::strcpy(list.items[1].hex, "bbbbbb");
  replaceSnapshot(status, list);
  TEST_ASSERT_FALSE(status.userSelected);  // default nearest highlight
  stepHighlight(status, 1);
  TEST_ASSERT_TRUE(status.userSelected);
  std::swap(list.items[0], list.items[1]);
  replaceSnapshot(status, list);  // still present, now nearest
  TEST_ASSERT_TRUE(status.userSelected);
  TEST_ASSERT_EQUAL_INT(0, status.highlighted);
  std::strcpy(list.items[0].hex, "cccccc");
  replaceSnapshot(status, list);  // gone: falls back to the nearest
  TEST_ASSERT_FALSE(status.userSelected);
}

void misses_and_errors() {
  FlightTimes times;
  TEST_ASSERT_TRUE(parseFlightTimes(200, R"({"error":{"code":"not_found"}})", times) == TimesResult::Missing);
  TEST_ASSERT_TRUE(parseFlightTimes(404, "", times) == TimesResult::Missing);
  TEST_ASSERT_TRUE(parseFlightTimes(200, R"({"response":{"dep_time":null,"arr_time":"2026-12-22 7:04"}})", times) ==
                   TimesResult::Missing);
  TEST_ASSERT_TRUE(parseFlightTimes(429, R"({"error":{"code":"hour_limit_exceeded"}})", times) == TimesResult::Error);
  TEST_ASSERT_TRUE(parseFlightTimes(200, R"({"error":{"code":"month_limit_exceeded"}})", times) ==
                   TimesResult::Error);
  TEST_ASSERT_TRUE(parseFlightTimes(200, "{", times) == TimesResult::Error);
  TEST_ASSERT_TRUE(parseFlightTimes(-1, nullptr, times) == TimesResult::Error);
}

void cache_keeps_hits_and_misses_for_six_hours() {
  FlightTimes times;
  TEST_ASSERT_TRUE(parseFlightTimes(200, kFreeFlight, times) == TimesResult::Found);
  FlightTimesCache cache;
  const int64_t now = 1797930000;
  cache.record("AAL6", now, times);
  cache.record("BAW1", now, {});
  TEST_ASSERT_EQUAL_STRING("18:50", cache.find("AAL6", now + 6 * 3600 - 1)->dep);
  TEST_ASSERT_NULL(cache.find("AAL6", now + 6 * 3600));
  TEST_ASSERT_EQUAL_STRING("", cache.find("BAW1", now)->dep);
  TEST_ASSERT_NULL(cache.find("BAW2", now));
}

void budget_resets_each_utc_day() {
  constexpr int64_t day = 20800LL * 86400;
  TEST_ASSERT_EQUAL_UINT(30, timesUsedToday(20800, 30, day + 86399));
  TEST_ASSERT_EQUAL_UINT(0, timesUsedToday(20800, 30, day + 86400));
  TEST_ASSERT_EQUAL_UINT(0, timesUsedToday(20799, 12, day));
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(times_render_on_selected_hero_only);
  RUN_TEST(selection_lasts_until_the_plane_leaves);
  RUN_TEST(misses_and_errors);
  RUN_TEST(cache_keeps_hits_and_misses_for_six_hours);
  RUN_TEST(budget_resets_each_utc_day);
  return UNITY_END();
}