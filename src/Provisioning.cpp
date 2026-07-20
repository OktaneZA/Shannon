#include "Provisioning.h"

#include <ArduinoJson.h>
#include <Preferences.h>

#include "Config.h"

namespace Provisioning {

DeviceConfig load() {
  Preferences p;
  DeviceConfig cfg;
  if (!p.begin(NVS_NS, /*readOnly=*/true)) return cfg;
  bool pending = p.getBool("pending", false);
  cfg.ssid = p.getString("ssid", "");
  cfg.pass = p.getString("pass", "");
  cfg.token = p.getString("token", "");
  cfg.codexToken = p.getString("x_tok", "");
  cfg.codexAccount = p.getString("x_acct", "");
  cfg.tz = p.getString("tz", DEFAULT_TZ);
  cfg.serviceUrl = p.getString("svc_url", "");
  cfg.serviceSecret = p.getString("svc_key", "");
  p.end();
  cfg.valid = !pending && cfg.ssid.length() > 0 &&
               (cfg.serviceUrl.length() > 0 ||
                cfg.token.length() > 0 || cfg.codexToken.length() > 0);
  return cfg;
}

bool save(const DeviceConfig& cfg) {
  Preferences p;
  if (!p.begin(NVS_NS, /*readOnly=*/false)) return false;

  // Mark the namespace before touching any config key. If power is lost or a
  // write fails, load() will reject the partial update rather than use it.
  if (p.putBool("pending", true) != sizeof(bool)) {
    p.end();
    return false;
  }
  p.putString("ssid", cfg.ssid);
  p.putString("pass", cfg.pass);
  p.putString("token", cfg.token);
  p.putString("x_tok", cfg.codexToken);
  p.putString("x_acct", cfg.codexAccount);
  p.putString("tz", cfg.tz.length() ? cfg.tz : String(DEFAULT_TZ));
  p.putString("svc_url", cfg.serviceUrl);
  p.putString("svc_key", cfg.serviceSecret);

  String expectedTz = cfg.tz.length() ? cfg.tz : String(DEFAULT_TZ);
  bool verified = p.getString("ssid", "") == cfg.ssid &&
                  p.getString("pass", "") == cfg.pass &&
                  p.getString("token", "") == cfg.token &&
                  p.getString("x_tok", "") == cfg.codexToken &&
                  p.getString("x_acct", "") == cfg.codexAccount &&
                  p.getString("svc_url", "") == cfg.serviceUrl &&
                  p.getString("svc_key", "") == cfg.serviceSecret &&
                  p.getString("tz", "") == expectedTz;
  if (verified) verified = p.remove("pending");
  p.end();
  return verified;
}

void clear() {
  Preferences p;
  p.begin(NVS_NS, false);
  p.clear();
  p.end();
}

bool mergeJsonLine(const String& line, DeviceConfig& cfg, String& error) {
  error = "";
  if (line.length() == 0) { error = "empty"; return false; }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, line);
  if (err) {
    error = "bad_json ";
    error += err.c_str();
    return false;
  }
  if (!doc["ssid"].isNull())          cfg.ssid = doc["ssid"].as<const char*>();
  if (!doc["pass"].isNull())          cfg.pass = doc["pass"].as<const char*>();
  if (!doc["token"].isNull())         cfg.token = doc["token"].as<const char*>();
  if (!doc["codex_token"].isNull())   cfg.codexToken = doc["codex_token"].as<const char*>();
  if (!doc["codex_account"].isNull()) cfg.codexAccount = doc["codex_account"].as<const char*>();
  if (!doc["tz"].isNull())            cfg.tz = doc["tz"].as<const char*>();
  if (!doc["service_url"].isNull())    cfg.serviceUrl = doc["service_url"].as<const char*>();
  if (!doc["service_secret"].isNull()) cfg.serviceSecret = doc["service_secret"].as<const char*>();
  if (cfg.tz.isEmpty())               cfg.tz = DEFAULT_TZ;

  // Switching to service mode drops any stored provider tokens: the device no
  // longer needs them, and leaving credentials in NVS defeats the point.
  if (!doc["service_url"].isNull() && cfg.serviceUrl.length() > 0) {
    cfg.token = "";
    cfg.codexToken = "";
    cfg.codexAccount = "";
  }

  if (cfg.ssid.isEmpty() ||
      (cfg.serviceUrl.isEmpty() && cfg.token.isEmpty() && cfg.codexToken.isEmpty())) {
    error = "missing_fields";
    return false;
  }
  cfg.valid = true;
  return true;
}

// Parse one complete line as a config object and save it. Emits PROVISION_OK /
// PROVISION_ERR. Returns true only when a valid config was persisted.
static bool tryParseAndSave(const String& line) {
  if (line.length() == 0) return false;
  // Merge onto existing config so a token-only line (refresh) keeps WiFi/tz
  // and the other provider's token.
  DeviceConfig cfg = load();
  String error;
  if (!mergeJsonLine(line, cfg, error)) {
    Serial.print("PROVISION_ERR ");
    Serial.println(error);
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
      // Accept service-mode lines too - they carry no "token" key at all.
      if (buf.length() &&
          (buf.indexOf("token") >= 0 || buf.indexOf("service_url") >= 0)) {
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
