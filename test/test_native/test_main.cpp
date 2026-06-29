#include <unity.h>

#include "Iso8601.h"
#include "RetryPolicy.h"

void setUp() {}
void tearDown() {}

void test_iso8601_offsets_represent_same_instant() {
  int64_t utc, east, west, fractional;
  TEST_ASSERT_TRUE(Iso8601::parseUtc("2026-04-11T07:00:00Z", utc));
  TEST_ASSERT_TRUE(Iso8601::parseUtc("2026-04-11T08:00:00+01:00", east));
  TEST_ASSERT_TRUE(Iso8601::parseUtc("2026-04-11T01:30:00-0530", west));
  TEST_ASSERT_TRUE(Iso8601::parseUtc("2026-04-11T07:00:00.987Z", fractional));
  TEST_ASSERT_EQUAL_INT64(utc, east);
  TEST_ASSERT_EQUAL_INT64(utc, west);
  TEST_ASSERT_EQUAL_INT64(utc, fractional);
}

void test_iso8601_validates_calendar_and_zone() {
  int64_t epoch;
  TEST_ASSERT_TRUE(Iso8601::parseUtc("2024-02-29T23:59:59Z", epoch));
  TEST_ASSERT_FALSE(Iso8601::parseUtc("2023-02-29T23:59:59Z", epoch));
  TEST_ASSERT_FALSE(Iso8601::parseUtc("2026-13-01T00:00:00Z", epoch));
  TEST_ASSERT_FALSE(Iso8601::parseUtc("2026-01-01T24:00:00Z", epoch));
  TEST_ASSERT_FALSE(Iso8601::parseUtc("2026-01-01T00:00:00+01:99", epoch));
  TEST_ASSERT_FALSE(Iso8601::parseUtc("not-a-date", epoch));
}

void test_elapsed_handles_millis_rollover() {
  TEST_ASSERT_FALSE(RetryPolicy::elapsed(0x00000010u, 0xFFFFFFF0u, 33u));
  TEST_ASSERT_TRUE(RetryPolicy::elapsed(0x00000011u, 0xFFFFFFF0u, 33u));
}

void test_backoff_doubles_and_caps_without_overflow() {
  TEST_ASSERT_EQUAL_UINT32(20000u, RetryPolicy::nextBackoff(10000u, 300000u));
  TEST_ASSERT_EQUAL_UINT32(300000u, RetryPolicy::nextBackoff(200000u, 300000u));
  TEST_ASSERT_EQUAL_UINT32(300000u, RetryPolicy::nextBackoff(300000u, 300000u));
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu,
                           RetryPolicy::nextBackoff(0xF0000000u, 0xFFFFFFFFu));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_iso8601_offsets_represent_same_instant);
  RUN_TEST(test_iso8601_validates_calendar_and_zone);
  RUN_TEST(test_elapsed_handles_millis_rollover);
  RUN_TEST(test_backoff_doubles_and_caps_without_overflow);
  return UNITY_END();
}
