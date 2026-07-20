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

  // Two rows only, matching Codex and the service: the per-model breakdown is
  // deliberately dropped so both providers render identically.
  claudeRow(doc["five_hour"].as<JsonObjectConst>(), p.rows[0], "CURRENT SESSION", false);
  claudeRow(doc["seven_day"].as<JsonObjectConst>(), p.rows[1], "WEEKLY", true);
  p.rows[2].present = false;
  p.rowCount = 2;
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

// ---- service mode: one call, every provider already digested ----

FetchStatus parseServicePayload(const String& body, Provider* providers,
                                int maxProviders, int& outCount) {
  outCount = 0;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return FetchStatus::ParseError;

  JsonArrayConst arr = doc["providers"].as<JsonArrayConst>();
  if (arr.isNull()) return FetchStatus::ParseError;

  time_t now = time(nullptr);
  for (JsonObjectConst po : arr) {
    if (outCount >= maxProviders) break;
    Provider& p = providers[outCount];

    const char* name = po["name"] | "";
    if (!name[0]) continue;
    p.name = name;
    p.kind = (String(name) == "Codex") ? ProviderKind::Codex : ProviderKind::Claude;
    p.plan = po["plan"] | "";
    p.enabled = true;
    p.token = "";       // service mode holds no credentials on the device
    p.account = "";

    int n = 0;
    for (JsonObjectConst ro : po["rows"].as<JsonArrayConst>()) {
      if (n >= 3) break;
      UsageRow& r = p.rows[n];
      r.present = true;
      r.label = ro["label"] | "";
      r.weekly = ro["weekly"] | false;
      r.utilization = ro["pct"] | 0.0f;
      r.resetsAt = (time_t)(ro["resets_at"] | 0);
      n++;
    }
    for (int i = n; i < 3; i++) providers[outCount].rows[i].present = false;
    p.rowCount = n;
    p.fetchedAt = now;
    if (n > 0) outCount++;
  }

  return outCount > 0 ? FetchStatus::Ok : FetchStatus::ParseError;
}

FetchStatus fetchService(const String& url, const String& secret,
                         Provider* providers, int maxProviders, int& outCount) {
  outCount = 0;
  if (url.isEmpty()) return FetchStatus::NetworkError;

  String full = url;
  if (full.endsWith("/")) full.remove(full.length() - 1);
  full += "/usage";

  // Plain HTTP on the LAN: the payload is usage percentages, not credentials.
  HTTPClient http;
  if (!http.begin(full)) return FetchStatus::NetworkError;
  http.setTimeout(15000);
  if (secret.length()) http.addHeader("Authorization", String("Bearer ") + secret);
  http.addHeader("accept", "application/json");

  int code = http.GET();
  String body;
  if (code == 200) body = http.getString();
  http.end();

  if (code != 200) return statusFromCode(code);
  return parseServicePayload(body, providers, maxProviders, outCount);
}

FetchStatus fetch(Provider& p) {
  if (p.token.isEmpty()) { p.status = FetchStatus::Unauthorized; return p.status; }
  FetchStatus s = (p.kind == ProviderKind::Codex) ? fetchCodex(p) : fetchClaude(p);
  p.status = s;
  if (s == FetchStatus::Ok) p.haveData = true;
  return s;
}

}  // namespace UsageClient
