#include "Provisioning.h"

#include <ArduinoJson.h>
#include <Preferences.h>

#include "Config.h"

namespace Provisioning {

DeviceConfig load() {
  Preferences p;
  DeviceConfig cfg;
  p.begin(NVS_NS, /*readOnly=*/true);
  cfg.ssid = p.getString("ssid", "");
  cfg.pass = p.getString("pass", "");
  cfg.token = p.getString("token", "");
  cfg.codexToken = p.getString("x_tok", "");
  cfg.codexAccount = p.getString("x_acct", "");
  cfg.tz = p.getString("tz", DEFAULT_TZ);
  p.end();
  cfg.valid = cfg.ssid.length() > 0 &&
              (cfg.token.length() > 0 || cfg.codexToken.length() > 0);
  return cfg;
}

bool save(const DeviceConfig& cfg) {
  Preferences p;
  if (!p.begin(NVS_NS, /*readOnly=*/false)) return false;
  p.putString("ssid", cfg.ssid);
  p.putString("pass", cfg.pass);
  p.putString("token", cfg.token);
  p.putString("x_tok", cfg.codexToken);
  p.putString("x_acct", cfg.codexAccount);
  p.putString("tz", cfg.tz.length() ? cfg.tz : String(DEFAULT_TZ));
  p.end();
  return true;
}

void clear() {
  Preferences p;
  p.begin(NVS_NS, false);
  p.clear();
  p.end();
}

// Parse one complete line as a config object and save it. Emits PROVISION_OK /
// PROVISION_ERR. Returns true only when a valid config was persisted.
static bool tryParseAndSave(const String& line) {
  if (line.length() == 0) return false;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, line);
  if (err) {
    Serial.print("PROVISION_ERR bad_json ");
    Serial.println(err.c_str());
    return false;
  }
  // Merge onto existing config so a token-only line (refresh) keeps WiFi/tz
  // and the other provider's token.
  DeviceConfig cfg = load();
  if (!doc["ssid"].isNull())          cfg.ssid = doc["ssid"].as<const char*>();
  if (!doc["pass"].isNull())          cfg.pass = doc["pass"].as<const char*>();
  if (!doc["token"].isNull())         cfg.token = doc["token"].as<const char*>();
  if (!doc["codex_token"].isNull())   cfg.codexToken = doc["codex_token"].as<const char*>();
  if (!doc["codex_account"].isNull()) cfg.codexAccount = doc["codex_account"].as<const char*>();
  if (!doc["tz"].isNull())            cfg.tz = doc["tz"].as<const char*>();
  if (cfg.tz.isEmpty())               cfg.tz = DEFAULT_TZ;
  if (cfg.ssid.isEmpty() || (cfg.token.isEmpty() && cfg.codexToken.isEmpty())) {
    Serial.println("PROVISION_ERR missing_fields");
    return false;
  }
  if (save(cfg)) {
    Serial.println("PROVISION_OK");
    return true;
  }
  Serial.println("PROVISION_ERR nvs_write_failed");
  return false;
}

bool runSerialMode(uint32_t timeoutMs) {
  Serial.println("PROVISION_READY");
  uint32_t start = millis();
  String line;
  while (timeoutMs == 0 || (millis() - start) < timeoutMs) {
    while (Serial.available()) {
      char c = (char)Serial.read();
      if (c == '\n' || c == '\r') {
        if (tryParseAndSave(line)) return true;
        line = "";
        continue;
      }
      line += c;
      if (line.length() > 4096) line = "";  // guard
    }
    delay(10);
  }
  Serial.println("PROVISION_TIMEOUT");
  return false;
}

bool pollSerialLine() {
  static String buf;
  bool saved = false;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (buf.length() && buf.indexOf("token") >= 0) {
        saved = tryParseAndSave(buf);
      }
      buf = "";
      if (saved) return true;
    } else {
      buf += c;
      if (buf.length() > 4096) buf = "";
    }
  }
  return false;
}

}  // namespace Provisioning
