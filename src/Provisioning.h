#pragma once
#include <Arduino.h>

struct DeviceConfig {
  String ssid;
  String pass;
  String token;         // Claude OAuth access token (sk-ant-oat01-...)
  String codexToken;    // Codex (ChatGPT) access token (JWT)
  String codexAccount;  // Codex ChatGPT-Account-Id
  String tz;            // POSIX TZ string (optional)
  bool   valid = false; // ssid + at least one provider token present
};

namespace Provisioning {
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
