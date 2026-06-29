#include "UsageClient.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

#include "Config.h"
#include "TimeUtil.h"

namespace UsageClient {

// Issue an HTTPS GET. Returns HTTP code (or <0 on transport error) and fills body.
static int httpGet(const char* host, const char* path,
                   const String headers[][2], int nHeaders, String& body) {
  WiFiClientSecure client;
  client.setInsecure();  // TLS encrypted; CA validation skipped (v1)
  client.setTimeout(15);

  HTTPClient http;
  String url = String("https://") + host + path;
  if (!http.begin(client, url)) return -1;
  for (int i = 0; i < nHeaders; i++) http.addHeader(headers[i][0], headers[i][1]);

  int code = http.GET();
  if (code == 200) body = http.getString();
  http.end();
  return code;
}

static FetchStatus statusFromCode(int code) {
  if (code == 401 || code == 403) return FetchStatus::Unauthorized;
  if (code == 429) return FetchStatus::RateLimited;
  return FetchStatus::NetworkError;
}

// ---- Claude: api.anthropic.com/api/oauth/usage ----
static void claudeRow(JsonObjectConst o, UsageRow& r, const char* label, bool weekly) {
  r.label = label;
  r.weekly = weekly;
  if (o.isNull()) { r.present = false; return; }
  r.present = true;
  r.utilization = o["utilization"] | 0.0f;
  r.resetsAt = TimeUtil::parseIso8601Utc(o["resets_at"] | "");
}

static FetchStatus fetchClaude(Provider& p) {
  const String headers[][2] = {
      {"Authorization", String("Bearer ") + p.token},
      {"anthropic-beta", USAGE_BETA},
      {"accept", "*/*"},
      {"User-Agent", USAGE_UA},
  };
  String body;
  int code = httpGet(USAGE_HOST, USAGE_PATH, headers, 4, body);
  if (code != 200) return statusFromCode(code);

  return parseClaudePayload(body, p);
}

FetchStatus parseClaudePayload(const String& body, Provider& p) {
  JsonDocument doc;
  if (deserializeJson(doc, body)) return FetchStatus::ParseError;

  claudeRow(doc["five_hour"].as<JsonObjectConst>(), p.rows[0], "CURRENT SESSION", false);
  claudeRow(doc["seven_day"].as<JsonObjectConst>(), p.rows[1], "WEEKLY - ALL MODELS", true);
  if (!doc["seven_day_sonnet"].isNull() || doc["seven_day_opus"].isNull()) {
    claudeRow(doc["seven_day_sonnet"].as<JsonObjectConst>(), p.rows[2], "WEEKLY - SONNET", true);
  } else {
    claudeRow(doc["seven_day_opus"].as<JsonObjectConst>(), p.rows[2], "WEEKLY - OPUS", true);
  }
  p.rowCount = 3;
  if (p.plan.isEmpty()) p.plan = PLAN_CLAUDE_DEFAULT;
  p.fetchedAt = time(nullptr);
  return (p.rows[0].present || p.rows[1].present) ? FetchStatus::Ok : FetchStatus::ParseError;
}

// ---- Codex: chatgpt.com/backend-api/wham/usage ----
static void codexRow(JsonObjectConst o, UsageRow& r, const char* label, bool weekly) {
  r.label = label;
  r.weekly = weekly;
  if (o.isNull()) { r.present = false; return; }
  r.present = true;
  r.utilization = (float)(o["used_percent"] | 0);
  r.resetsAt = (time_t)(o["reset_at"] | 0);  // absolute epoch seconds
}

static FetchStatus fetchCodex(Provider& p) {
  const String headers[][2] = {
      {"Authorization", String("Bearer ") + p.token},
      {"ChatGPT-Account-Id", p.account},
      {"accept", "*/*"},
      {"User-Agent", CODEX_UA},
  };
  String body;
  int code = httpGet(CODEX_HOST, CODEX_PATH, headers, 4, body);
  if (code != 200) return statusFromCode(code);

  return parseCodexPayload(body, p);
}

FetchStatus parseCodexPayload(const String& body, Provider& p) {
  JsonDocument doc;
  if (deserializeJson(doc, body)) return FetchStatus::ParseError;

  const char* planType = doc["plan_type"] | "";
  if (planType[0]) {
    String pl(planType);
    pl.toUpperCase();
    p.plan = pl;
  }
  JsonObjectConst rl = doc["rate_limit"].as<JsonObjectConst>();
  codexRow(rl["primary_window"].as<JsonObjectConst>(), p.rows[0], "CURRENT SESSION", false);
  codexRow(rl["secondary_window"].as<JsonObjectConst>(), p.rows[1], "WEEKLY", true);
  p.rowCount = 2;
  p.fetchedAt = time(nullptr);
  return (p.rows[0].present || p.rows[1].present) ? FetchStatus::Ok : FetchStatus::ParseError;
}

FetchStatus fetch(Provider& p) {
  if (p.token.isEmpty()) { p.status = FetchStatus::Unauthorized; return p.status; }
  FetchStatus s = (p.kind == ProviderKind::Codex) ? fetchCodex(p) : fetchClaude(p);
  p.status = s;
  if (s == FetchStatus::Ok) p.haveData = true;
  return s;
}

}  // namespace UsageClient
