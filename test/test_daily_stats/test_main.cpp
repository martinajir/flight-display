#include <cstdio>
#include <cstring>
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

fd::RouteInfo route(const char* airline, const char* dest, const char* origin = "") {
  fd::RouteInfo info;
  std::strcpy(info.airline, airline);
  std::strcpy(info.destIata, dest);
  std::strcpy(info.originIata, origin);
  return info;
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

void rankings_keep_the_top_five() {
  fd::DailyStats stats;
  stats.setDate(20261221);
  const char* types[] = {"A320", "A320", "B738", "B738", "E190", "A333", "B77W", "C172"};
  for (unsigned i = 0; i < 8; ++i) stats.observe(sample(i, "", types[i]));
  const auto day = stats.summary();
  TEST_ASSERT_EQUAL_STRING("A320", day.types[0].code);
  TEST_ASSERT_EQUAL_STRING("B738", day.types[1].code);
  TEST_ASSERT_EQUAL_STRING("A333", day.types[2].code);  // ties ordered by code
  TEST_ASSERT_EQUAL_STRING("B77W", day.types[3].code);
  TEST_ASSERT_EQUAL_STRING("C172", day.types[4].code);  // E190 is sixth
}

void routes_name_airlines_and_count_airports_once_per_aircraft() {
  fd::DailyStats stats;
  stats.setDate(20261221);
  const auto a = sample(1, "BAW1"), b = sample(2, "BAW2"), c = sample(3, "EZY3"), d = sample(4, "RYR4");
  for (const auto& ac : {a, b, c, d}) stats.observe(ac);
  stats.observeRoute(a, route("British Airways", "NCE", "LHR"));
  stats.observeRoute(a, route("British Airways", "NCE", "LHR"));  // same aircraft again
  stats.observeRoute(a, route("British Airways", "AMS", "LGW"));  // airports already counted
  stats.observeRoute(b, route("British Airways", "NCE", "LHR"));
  stats.observeRoute(c, route("", "AMS", "LGW"));
  stats.observeRoute(sample(9, "KLM9"), route("KLM", "DUB", "AMS"));  // never observed
  const auto day = stats.summary();
  TEST_ASSERT_EQUAL_STRING("BAW", day.airlines[0].code);
  TEST_ASSERT_EQUAL_STRING("British Airways", day.airlines[0].name);
  TEST_ASSERT_EQUAL_STRING("EZY", day.airlines[1].code);
  TEST_ASSERT_EQUAL_STRING("", day.airlines[1].name);  // shown as the prefix
  TEST_ASSERT_EQUAL_STRING("NCE", day.destinations[0].code);
  TEST_ASSERT_EQUAL_UINT16(2, day.destinations[0].count);
  TEST_ASSERT_EQUAL_STRING("AMS", day.destinations[1].code);
  TEST_ASSERT_EQUAL_UINT16(1, day.destinations[1].count);
  TEST_ASSERT_EQUAL_UINT16(0, day.destinations[2].count);
  TEST_ASSERT_EQUAL_STRING("LHR", day.origins[0].code);
  TEST_ASSERT_EQUAL_UINT16(2, day.origins[0].count);
  TEST_ASSERT_EQUAL_STRING("LGW", day.origins[1].code);
  TEST_ASSERT_EQUAL_UINT16(1, day.origins[1].count);
  TEST_ASSERT_EQUAL_UINT16(0, day.origins[2].count);
}

void local_date_resets_all_counts() {
  fd::DailyStats stats;
  const auto ac = sample(1, "AAA123", "A320");
  stats.observe(ac);
  TEST_ASSERT_EQUAL_UINT16(0, stats.summary().unique);  // no date yet

  stats.setDate(20261231);
  stats.observe(ac);
  stats.observeRoute(ac, route("Alpha Air", "NCE", "LHR"));
  stats.setDate(20261231);
  TEST_ASSERT_EQUAL_UINT16(1, stats.summary().destinations[0].count);

  stats.setDate(20270101);
  const auto after = stats.summary();
  TEST_ASSERT_EQUAL_INT(20270101, after.date);
  TEST_ASSERT_EQUAL_UINT16(0, after.unique);
  TEST_ASSERT_EQUAL_UINT16(0, after.airlines[0].count);
  TEST_ASSERT_EQUAL_UINT16(0, after.types[0].count);
  TEST_ASSERT_EQUAL_UINT16(0, after.origins[0].count);
  TEST_ASSERT_EQUAL_UINT16(0, after.destinations[0].count);
  stats.observe(ac);
  TEST_ASSERT_EQUAL_UINT16(1, stats.summary().unique);
}

void bounded_storage_keeps_known_ids() {
  fd::DailyStats stats;
  stats.setDate(20261221);
  for (unsigned i = 0; i < fd::DailyStats::kMaxUnique; ++i) stats.observe(sample(i));
  TEST_ASSERT_FALSE(stats.summary().uniqueLimited);
  stats.observe(sample(0, "AAA123"));
  TEST_ASSERT_FALSE(stats.summary().uniqueLimited);
  stats.observe(sample(fd::DailyStats::kMaxUnique, "ZZZ12"));
  const auto day = stats.summary();
  TEST_ASSERT_EQUAL_UINT16(fd::DailyStats::kMaxUnique, day.unique);
  TEST_ASSERT_TRUE(day.uniqueLimited);
  TEST_ASSERT_TRUE(day.ranksLimited);
  TEST_ASSERT_EQUAL_STRING("AAA", day.airlines[0].code);
  TEST_ASSERT_EQUAL_UINT16(0, day.airlines[1].count);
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
    std::snprintf(entry, sizeof(entry), R"(,{"hex":"%06x","lat":0,"lon":%s,"alt_baro":1000})",
                  static_cast<unsigned>(i), i == fd::kMaxAircraft ? "0.1" : "0.01");
    body += entry;
  }
  TEST_ASSERT_FALSE(fd::parseAdsbResponse(body, opts, list, &stats).valid);
  TEST_ASSERT_EQUAL_UINT16(0, stats.summary().unique);
  body += "]}";
  TEST_ASSERT_TRUE(fd::parseAdsbResponse(body, opts, list, &stats).valid);
  TEST_ASSERT_EQUAL_INT(fd::kMaxAircraft, list.count);
  TEST_ASSERT_EQUAL_UINT16(fd::kMaxAircraft + 1, stats.summary().unique);
}

}  // namespace

void setUp() {}
void tearDown() {}

int main() {
  UNITY_BEGIN();
  RUN_TEST(unique_and_ranked_by_first_known_metadata_per_hex);
  RUN_TEST(rankings_keep_the_top_five);
  RUN_TEST(routes_name_airlines_and_count_airports_once_per_aircraft);
  RUN_TEST(local_date_resets_all_counts);
  RUN_TEST(bounded_storage_keeps_known_ids);
  RUN_TEST(parser_counts_all_accepted_aircraft_not_just_displayed_rows);
  return UNITY_END();
}
