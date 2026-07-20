#pragma once
#include <Arduino.h>

struct DeviceConfig {
  String ssid;
  String pass;
  String token;         // Claude OAuth access token (sk-ant-oat01-...)
  String codexToken;    // Codex (ChatGPT) access token (JWT)
  String codexAccount;  // Codex ChatGPT-Account-Id
  String tz;            // POSIX TZ string (optional)

  // Service mode: when serviceUrl is set the device fetches pre-digested usage
  // from the companion service and stores NO provider credentials at all. The
  // service owns the OAuth refresh, so the device never expires.
  String serviceUrl;    // e.g. "http://192.168.1.50:8787"
  String serviceSecret; // shared secret for that service

  bool   valid = false; // ssid + (serviceUrl or at least one provider token)

  bool usesService() const { return serviceUrl.length() > 0; }
};

namespace Provisioning {
// Merge a provisioning JSON line onto cfg without writing NVS. Returns false
// with a machine-readable error for malformed or incomplete configuration.
bool mergeJsonLine(const String& line, DeviceConfig& cfg, String& error);

// Load config from NVS. config.valid is false if not yet provisioned.
DeviceConfig load();

// Persist config to NVS.
bool save(const DeviceConfig& cfg);

// Wipe stored config.
void clear();

// Blocking serial-provisioning loop. Prints "PROVISION_READY" and waits for a
// single JSON line: {"ssid":"..","pass":"..","token":"..","tz":".."}.
// On success stores to NVS, prints "PROVISION_OK", and returns true.
// Honors a timeoutMs (0 = wait forever).
bool runSerialMode(uint32_t timeoutMs);

// Non-blocking: call from loop(). Accumulates serial input and, when a complete
// valid config line arrives, stores it and returns true (caller should restart).
// Lets the installer refresh the token on an already-running device (-SkipFlash).
bool pollSerialLine();
}  // namespace Provisioning
