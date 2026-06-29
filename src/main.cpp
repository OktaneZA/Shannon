#include <Arduino.h>
#include <WiFi.h>

#include "Config.h"
#include "Display.h"
#include "Provisioning.h"
#include "TimeUtil.h"
#include "UsageClient.h"
#include "UsageData.h"

static Display display;
static UsageClient usage;
static DeviceConfig cfg;

static UsageData lastData;
static bool haveData = false;
static FetchStatus lastStatus = FetchStatus::NetworkError;

static unsigned long pollIntervalMs = POLL_INTERVAL_MS;
static unsigned long lastPollMs = 0;
static unsigned long lastGoodMs = 0;
static unsigned long lastRenderMs = 0;
#define RENDER_INTERVAL_MS 30000UL  // refresh countdowns from cached data

// ---- buttons ----
static int lastTop = HIGH, lastBottom = HIGH;
static unsigned long bottomDownMs = 0;

static bool wifiConnect(uint32_t timeoutMs) {
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs) {
    delay(200);
  }
  return WiFi.status() == WL_CONNECTED;
}

static void enterProvisioning(uint32_t timeoutMs) {
  display.showStatus("Setup", "Run the installer to send WiFi + token over USB.", 0xCD9A);
  bool ok = Provisioning::runSerialMode(timeoutMs);
  if (ok) {
    display.showStatus("Setup", "Saved. Restarting...", 0x2DEB);
    delay(800);
    ESP.restart();
  }
}

static void renderCached() {
  if (!haveData) return;
  unsigned long sinceFetch = millis() - lastPollMs;
  unsigned long nextInMs = (sinceFetch < pollIntervalMs) ? (pollIntervalMs - sinceFetch) : 0;
  String footer = "next: " + String((nextInMs + 59999) / 60000) + "m";
  bool stale = (millis() - lastGoodMs) > (2 * pollIntervalMs);
  display.renderUsage(lastData, stale, footer);
  lastRenderMs = millis();
}

static void doFetchAndRender() {
  if (!wifiConnect(15000)) {
    display.showStatus("WiFi", "Connecting to " + cfg.ssid + " ...", 0xFD20);
    return;
  }
  UsageData d;
  lastStatus = usage.fetch(d);
  lastPollMs = millis();

  switch (lastStatus) {
    case FetchStatus::Ok:
      lastData = d;
      haveData = true;
      lastGoodMs = millis();
      pollIntervalMs = POLL_INTERVAL_MS;  // reset backoff
      break;
    case FetchStatus::RateLimited:
      pollIntervalMs = min(pollIntervalMs * 2, (unsigned long)POLL_BACKOFF_MAX_MS);
      if (pollIntervalMs < POLL_MIN_INTERVAL_MS) pollIntervalMs = POLL_MIN_INTERVAL_MS;
      break;
    case FetchStatus::Unauthorized:
      display.showStatus("Re-auth needed",
                         "Token expired or invalid. Re-run the installer to refresh it.",
                         0xF9A6);
      return;
    default:
      break;  // network/parse error — keep showing last good data
  }

  if (haveData) {
    renderCached();
  } else {
    display.showStatus("No data", "Could not reach usage API. Retrying...", 0xFD20);
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  display.begin();

  pinMode(PIN_BTN_TOP, INPUT_PULLUP);
  pinMode(PIN_BTN_BOTTOM, INPUT_PULLUP);

  cfg = Provisioning::load();

  // Hold the bottom (BOOT/GPIO0) button at power-up to re-provision.
  bool forceProvision = (digitalRead(PIN_BTN_BOTTOM) == LOW);

  if (!cfg.valid || forceProvision) {
    // Wait forever when unprovisioned; 2 min window when manually triggered.
    enterProvisioning(cfg.valid ? 120000UL : 0UL);
    cfg = Provisioning::load();  // reload in case timed out but already set
    if (!cfg.valid) {
      display.showStatus("Setup", "Not provisioned. Power-cycle and run the installer.", 0xF9A6);
      return;
    }
  } else {
    // Provisioned: brief window so the installer can push a token refresh
    // (install.ps1 -Refresh) before we start the slow WiFi connect.
    display.showStatus("Shannon", "Starting... (listening for config)", 0xCD9A);
    Serial.println("PROVISION_READY");
    uint32_t t0 = millis();
    while (millis() - t0 < 5000) {
      if (Provisioning::pollSerialLine()) {
        display.showStatus("Setup", "Config updated. Restarting...", 0x2DEB);
        delay(500);
        ESP.restart();
      }
      delay(10);
    }
  }

  usage.setToken(cfg.token);
  display.showStatus("Connecting", "Joining " + cfg.ssid + " ...", 0xCD9A);
  wifiConnect(20000);
  TimeUtil::begin(cfg.tz);

  // wait briefly for NTP so first render has real countdowns
  unsigned long t0 = millis();
  while (!TimeUtil::isSynced() && (millis() - t0) < 8000) delay(100);

  doFetchAndRender();
}

void loop() {
  // ---- live re-provision over serial (installer -SkipFlash refresh) ----
  if (Provisioning::pollSerialLine()) {
    display.showStatus("Setup", "New config saved. Restarting...", 0x2DEB);
    delay(600);
    ESP.restart();
  }

  // ---- buttons (active low) ----
  int top = digitalRead(PIN_BTN_TOP);
  int bottom = digitalRead(PIN_BTN_BOTTOM);

  if (lastTop == HIGH && top == LOW) {
    // top: force immediate refresh
    lastPollMs = 0;
  }
  if (lastBottom == HIGH && bottom == LOW) {
    bottomDownMs = millis();
  }
  if (lastBottom == LOW && bottom == HIGH) {
    unsigned long held = millis() - bottomDownMs;
    if (held > 2000) {
      enterProvisioning(120000UL);  // long press: re-provision
    } else {
      display.toggleDim();  // short press: dim toggle
    }
  }
  lastTop = top;
  lastBottom = bottom;

  // ---- polling ----
  if (cfg.valid && (lastPollMs == 0 || (millis() - lastPollMs) >= pollIntervalMs)) {
    doFetchAndRender();
  }

  // ---- periodic re-render so countdowns tick and the screen stays alive ----
  if (haveData && (millis() - lastRenderMs) >= RENDER_INTERVAL_MS) {
    renderCached();
  }

  delay(30);
}
