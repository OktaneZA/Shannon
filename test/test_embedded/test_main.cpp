#include <Arduino.h>
#include <unity.h>

#include "Provisioning.h"
#include "TimeUtil.h"
#include "UsageClient.h"

void setUp() {}
void tearDown() {}

void test_countdown_boundaries() {
  TEST_ASSERT_EQUAL_STRING("now", TimeUtil::formatCountdownFrom(100, 100).c_str());
  TEST_ASSERT_EQUAL_STRING("12m", TimeUtil::formatCountdownFrom(820, 100).c_str());
  TEST_ASSERT_EQUAL_STRING("1h 01m", TimeUtil::formatCountdownFrom(3760, 100).c_str());
  TEST_ASSERT_EQUAL_STRING("2d 3h", TimeUtil::formatCountdownFrom(183700, 100).c_str());
}

void test_claude_payload_parsing() {
  Provider provider;
  String body = R"({"five_hour":{"utilization":4.5,"resets_at":"2026-04-11T08:00:00+01:00"},"seven_day":{"utilization":12,"resets_at":"2026-04-12T07:00:00Z"},"seven_day_sonnet":null})";
  TEST_ASSERT_EQUAL_INT((int)FetchStatus::Ok,
                        (int)UsageClient::parseClaudePayload(body, provider));
  TEST_ASSERT_EQUAL_INT(3, provider.rowCount);
  TEST_ASSERT_TRUE(provider.rows[0].present);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 4.5f, provider.rows[0].utilization);
  TEST_ASSERT_FALSE(provider.rows[2].present);
}

void test_codex_payload_parsing() {
  Provider provider;
  String body = R"({"plan_type":"plus","rate_limit":{"primary_window":{"used_percent":7,"reset_at":1775890800},"secondary_window":{"used_percent":21,"reset_at":1776495600}}})";
  TEST_ASSERT_EQUAL_INT((int)FetchStatus::Ok,
                        (int)UsageClient::parseCodexPayload(body, provider));
  TEST_ASSERT_EQUAL_STRING("PLUS", provider.plan.c_str());
  TEST_ASSERT_EQUAL_INT(2, provider.rowCount);
  TEST_ASSERT_EQUAL_FLOAT(7.0f, provider.rows[0].utilization);
  TEST_ASSERT_EQUAL_INT64(1775890800, provider.rows[0].resetsAt);
}

void test_payload_parse_errors() {
  Provider provider;
  TEST_ASSERT_EQUAL_INT((int)FetchStatus::ParseError,
                        (int)UsageClient::parseClaudePayload("{", provider));
  TEST_ASSERT_EQUAL_INT((int)FetchStatus::ParseError,
                        (int)UsageClient::parseCodexPayload("{}", provider));
}

void test_provisioning_refresh_merges_existing_values() {
  DeviceConfig cfg;
  cfg.ssid = "desk-wifi";
  cfg.pass = "secret";
  cfg.token = "old-claude";
  cfg.tz = "UTC0";
  String error;
  TEST_ASSERT_TRUE(Provisioning::mergeJsonLine(
      R"({"codex_token":"new-codex","codex_account":"acct"})", cfg, error));
  TEST_ASSERT_EQUAL_STRING("desk-wifi", cfg.ssid.c_str());
  TEST_ASSERT_EQUAL_STRING("old-claude", cfg.token.c_str());
  TEST_ASSERT_EQUAL_STRING("new-codex", cfg.codexToken.c_str());
  TEST_ASSERT_EQUAL_STRING("acct", cfg.codexAccount.c_str());
}

void test_provisioning_rejects_bad_or_incomplete_json() {
  DeviceConfig cfg;
  String error;
  TEST_ASSERT_FALSE(Provisioning::mergeJsonLine("{", cfg, error));
  TEST_ASSERT_TRUE(error.startsWith("bad_json"));
  error = "";
  TEST_ASSERT_FALSE(Provisioning::mergeJsonLine(R"({"ssid":"wifi"})", cfg, error));
  TEST_ASSERT_EQUAL_STRING("missing_fields", error.c_str());
}

void setup() {
  delay(2000);
  UNITY_BEGIN();
  RUN_TEST(test_countdown_boundaries);
  RUN_TEST(test_claude_payload_parsing);
  RUN_TEST(test_codex_payload_parsing);
  RUN_TEST(test_payload_parse_errors);
  RUN_TEST(test_provisioning_refresh_merges_existing_values);
  RUN_TEST(test_provisioning_rejects_bad_or_incomplete_json);
  UNITY_END();
}

void loop() {}
