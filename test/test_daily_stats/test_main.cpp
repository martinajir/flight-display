#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <unity.h>

#include "fd_adsb_parser.h"
#include "fd_daily_stats.h"

namespace {

fd::Aircraft sample(unsigned id, const char* callsign = "", const char* type = "") {
  fd::Aircraft ac;
  std::snprintf(ac.hex, sizeof(ac.hex), "%06x", id);
  std::strcpy(ac.callsign, callsign);
  std::strcpy(ac.typeCode, type);
  return ac;
}

void unique_and_ranked_by_first_known_metadata_per_hex() {
  fd::DailyStats stats;
  stats.setDate(20261221);
  stats.observe(sample(1));
  stats.observe(sample(1, "ZZZ11", "A320"));
  stats.observe(sample(1, "AAA75", "B738"));
  stats.observe(sample(2, "ZZZ12", "E190"));
  stats.observe(sample(3, "AAA22", "A320"));
  stats.observe(sample(4, "ABCDEF", "B738"));
  const auto day = stats.summary();
  TEST_ASSERT_EQUAL_UINT16(4, day.unique);
  TEST_ASSERT_EQUAL_STRING("ZZZ", day.airlines[0].code);
  TEST_ASSERT_EQUAL_UINT16(2, day.airlines[0].count);
  TEST_ASSERT_EQUAL_STRING("AAA", day.airlines[1].code);
  TEST_ASSERT_EQUAL_UINT16(0, day.airlines[2].count);
  TEST_ASSERT_EQUAL_STRING("A320", day.types[0].code);
  TEST_ASSERT_EQUAL_UINT16(2, day.types[0].count);
  TEST_ASSERT_EQUAL_STRING("B738", day.types[1].code);
  TEST_ASSERT_EQUAL_STRING("E190", day.types[2].code);
}

void local_date_resets_counts_and_pass_records() {
  fd::DailyStats stats;
  fd::Aircraft first = sample(1, "AAA123", "A320");
  first.hasAltitude = true;
  first.altitudeFt = 1200;
  first.hasGroundSpeed = true;
  first.groundSpeedKt = 250;
  stats.observe(first);
  TEST_ASSERT_EQUAL_UINT16(0, stats.summary().unique);

  stats.setDate(20261231);
  stats.observe(first);
  stats.setDate(20261231);
  auto second = sample(2, "ZZZ12");
  second.hasGroundSpeed = true;
  second.groundSpeedKt = 325.5f;
  stats.observe(second);
  auto third = sample(3, "ZZZ13");
  third.hasAltitude = true;
  third.altitudeFt = 900;
  third.hasGroundSpeed = true;
  third.groundSpeedKt = std::numeric_limits<float>::infinity();
  stats.observe(third);
  const auto before = stats.summary();
  TEST_ASSERT_EQUAL_UINT16(3, before.unique);
  TEST_ASSERT_EQUAL_STRING("ZZZ13", before.lowest.callsign);
  TEST_ASSERT_EQUAL_INT32(900, before.lowest.altitudeFt);
  TEST_ASSERT_EQUAL_STRING("ZZZ12", before.fastest.callsign);
  TEST_ASSERT_EQUAL_FLOAT(325.5f, before.fastest.groundSpeedKt);

  stats.setDate(20270101);
  const auto after = stats.summary();
  TEST_ASSERT_EQUAL_INT(20270101, after.date);
  TEST_ASSERT_EQUAL_UINT16(0, after.unique);
  TEST_ASSERT_EQUAL_UINT16(0, after.airlines[0].count);
  TEST_ASSERT_EQUAL_UINT16(0, after.types[0].count);
  TEST_ASSERT_FALSE(after.lowest.hasAltitude);
  TEST_ASSERT_FALSE(after.fastest.hasGroundSpeed);
  stats.observe(first);
  TEST_ASSERT_EQUAL_UINT16(1, stats.summary().unique);
}

void bounded_storage_keeps_known_ids_and_updates_extremes() {
  fd::DailyStats stats;
  stats.setDate(20261221);
  for (unsigned i = 0; i < fd::DailyStats::kMaxUnique; ++i) stats.observe(sample(i));
  TEST_ASSERT_FALSE(stats.summary().uniqueLimited);
  stats.observe(sample(0, "AAA123"));
  TEST_ASSERT_FALSE(stats.summary().uniqueLimited);
  auto overflow = sample(fd::DailyStats::kMaxUnique, "ZZZ12");
  overflow.hasAltitude = true;
  overflow.altitudeFt = 700;
  stats.observe(overflow);
  const auto day = stats.summary();
  TEST_ASSERT_EQUAL_UINT16(fd::DailyStats::kMaxUnique, day.unique);
  TEST_ASSERT_TRUE(day.uniqueLimited);
  TEST_ASSERT_TRUE(day.ranksLimited);
  TEST_ASSERT_EQUAL_STRING("AAA", day.airlines[0].code);
  TEST_ASSERT_EQUAL_STRING("ZZZ12", day.lowest.callsign);
}

void parser_counts_all_accepted_aircraft_not_just_displayed_rows() {
  fd::DailyStats stats;
  stats.setDate(20261221);
  const fd::FilterOptions opts;
  fd::NearbyList list;
  std::string body = R"({"ac":[{"hex":"abcdef","alt_baro":"ground","lat":0,"lon":0},)";
  body += R"({"hex":"abc123","lat":0,"lon":1},{"hex":"def123","lat":0,"lon":0,"seen_pos":90})";
  for (int i = 0; i <= fd::kMaxAircraft; ++i) {
    char entry[100];
    std::snprintf(entry, sizeof(entry), R"(,{"hex":"%06x","lat":0,"lon":%s,"alt_baro":%d})",
                  static_cast<unsigned>(i), i == fd::kMaxAircraft ? "0.1" : "0.01",
                  i == fd::kMaxAircraft ? 500 : 1000);
    body += entry;
  }
  TEST_ASSERT_FALSE(fd::parseAdsbResponse(body, opts, list, &stats).valid);
  TEST_ASSERT_EQUAL_UINT16(0, stats.summary().unique);
  body += "]}";
  TEST_ASSERT_TRUE(fd::parseAdsbResponse(body, opts, list, &stats).valid);
  TEST_ASSERT_EQUAL_INT(fd::kMaxAircraft, list.count);
  TEST_ASSERT_EQUAL_UINT16(fd::kMaxAircraft + 1, stats.summary().unique);
  TEST_ASSERT_EQUAL_INT32(500, stats.summary().lowest.altitudeFt);
}

}  // namespace

void setUp() {}
void tearDown() {}

int main() {
  UNITY_BEGIN();
  RUN_TEST(unique_and_ranked_by_first_known_metadata_per_hex);
  RUN_TEST(local_date_resets_counts_and_pass_records);
  RUN_TEST(bounded_storage_keeps_known_ids_and_updates_extremes);
  RUN_TEST(parser_counts_all_accepted_aircraft_not_just_displayed_rows);
  return UNITY_END();
}
