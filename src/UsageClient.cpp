#include "UsageClient.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

#include "Config.h"
#include "TimeUtil.h"

static void parseBucket(JsonObjectConst obj, UsageBucket& b) {
  if (obj.isNull()) {
    b.present = false;
    return;
  }
  b.present = true;
  b.utilization = obj["utilization"] | 0.0f;
  const char* reset = obj["resets_at"] | "";
  b.resetsAt = TimeUtil::parseIso8601Utc(reset);
}

FetchStatus UsageClient::fetch(UsageData& out) {
  if (_token.isEmpty()) return FetchStatus::Unauthorized;

  WiFiClientSecure client;
  // TLS is still encrypted; we skip CA validation for simplicity (v1).
  // To pin the root CA later, replace with client.setCACert(rootPem).
  client.setInsecure();
  client.setTimeout(15);  // seconds

  HTTPClient http;
  String url = String("https://") + USAGE_HOST + USAGE_PATH;
  if (!http.begin(client, url)) {
    return FetchStatus::NetworkError;
  }
  http.addHeader("Authorization", String("Bearer ") + _token);
  http.addHeader("anthropic-beta", USAGE_BETA);
  http.addHeader("accept", "*/*");
  http.addHeader("User-Agent", USAGE_UA);
  http.setUserAgent(USAGE_UA);

  int code = http.GET();
  if (code == 401 || code == 403) {
    http.end();
    return FetchStatus::Unauthorized;
  }
  if (code == 429) {
    http.end();
    return FetchStatus::RateLimited;
  }
  if (code != 200) {
    http.end();
    return FetchStatus::NetworkError;
  }

  String body = http.getString();
  http.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) return FetchStatus::ParseError;

  parseBucket(doc["five_hour"].as<JsonObjectConst>(), out.fiveHour);
  parseBucket(doc["seven_day"].as<JsonObjectConst>(), out.sevenDay);
  parseBucket(doc["seven_day_sonnet"].as<JsonObjectConst>(), out.sevenDaySonnet);
  parseBucket(doc["seven_day_opus"].as<JsonObjectConst>(), out.sevenDayOpus);

  out.fetchedAt = time(nullptr);
  out.valid = out.fiveHour.present || out.sevenDay.present;
  return out.valid ? FetchStatus::Ok : FetchStatus::ParseError;
}
