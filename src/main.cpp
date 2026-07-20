#include <Arduino.h>
#include <WiFi.h>

#include "Config.h"
#include "Display.h"
#include "Provisioning.h"
#include "RetryPolicy.h"
#include "TimeUtil.h"
#include "UsageClient.h"
#include "UsageData.h"

static Display display;
static DeviceConfig cfg;

static Provider providers[2];     // [0]=Claude, [1]=Codex
static int enabledIdx[2];
static int nEnabled = 0;
static int visible = 0;           // index into enabledIdx (current page)
static unsigned long lastCycleMs = 0;
static unsigned long lastRenderMs = 0;
#define RENDER_INTERVAL_MS 15000UL  // refresh countdowns from cached data

// ---- WiFi reconnect state (WiFi.begin itself is asynchronous) ----
static bool wifiAttempted = false;
static unsigned long lastWifiAttemptMs = 0;
static unsigned long wifiRetryMs = WIFI_RETRY_INITIAL_MS;
static bool wifiStatusShown = false;

// ---- buttons ----
static int lastTop = HIGH, lastBottom = HIGH;
static unsigned long bottomDownMs = 0;

static bool serviceWifi() {
  if (WiFi.status() == WL_CONNECTED) {
    wifiAttempted = false;
    wifiRetryMs = WIFI_RETRY_INITIAL_MS;
    wifiStatusShown = false;
    return true;
  }

  unsigned long now = millis();
  if (wifiAttempted &&
      !RetryPolicy::elapsed(now, lastWifiAttemptMs, wifiRetryMs)) return false;

  bool retrying = wifiAttempted;
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
  lastWifiAttemptMs = now;
  wifiAttempted = true;
  if (retrying) {
    wifiRetryMs = RetryPolicy::nextBackoff(wifiRetryMs, WIFI_RETRY_MAX_MS);
  }
  wifiStatusShown = false;
  return false;
}

static void setupProviders() {
  if (cfg.usesService()) {
    // Providers are discovered from the service response; nothing to configure
    // here, and deliberately no credentials stored on the device.
    nEnabled = 0;
    visible = 0;
    return;
  }

  providers[0] = Provider{};
  providers[0].kind = ProviderKind::Claude;
  providers[0].name = "Claude";
  providers[0].plan = PLAN_CLAUDE_DEFAULT;
  providers[0].token = cfg.token;
  providers[0].enabled = cfg.token.length() > 0;

  providers[1] = Provider{};
  providers[1].kind = ProviderKind::Codex;
  providers[1].name = "Codex";
  providers[1].token = cfg.codexToken;
  providers[1].account = cfg.codexAccount;
  providers[1].enabled = cfg.codexToken.length() > 0;

  nEnabled = 0;
  for (int i = 0; i < 2; i++) {
    providers[i].pollIntervalMs = POLL_INTERVAL_MS;
    if (providers[i].enabled) enabledIdx[nEnabled++] = i;
  }
  visible = 0;
}

static void enterProvisioning(uint32_t timeoutMs) {
  display.showStatus("Setup", "Run the installer to send WiFi + token over USB.", 0xCD9A);
  if (Provisioning::runSerialMode(timeoutMs)) {
    display.showStatus("Setup", "Saved. Restarting...", 0x2DEB);
    delay(800);
    ESP.restart();
  }
}

static void renderVisible() {
  if (nEnabled == 0) return;
  lastRenderMs = millis();
  Provider& p = providers[enabledIdx[visible]];
  if (p.haveData) {
    unsigned long since = millis() - p.lastPollMs;
    unsigned long nextIn = (since < p.pollIntervalMs) ? (p.pollIntervalMs - since) : 0;
    String footer;
    switch (p.status) {
      case FetchStatus::Unauthorized: footer = "RE-AUTH"; break;
      case FetchStatus::RateLimited:   footer = "RATE LIMITED"; break;
      case FetchStatus::NetworkError:  footer = "OFFLINE"; break;
      case FetchStatus::ParseError:    footer = "BAD RESPONSE"; break;
      default: footer = "next: " + String((nextIn + 59999) / 60000) + "m"; break;
    }
    bool stale = (millis() - p.lastGoodMs) > (2 * p.pollIntervalMs);
    display.renderProvider(p, stale, footer, p.status);
  } else if (p.status == FetchStatus::Unauthorized) {
    // In service mode a 401 is a mismatched shared secret, not an expired token.
    if (cfg.usesService()) {
      display.showStatus("Service auth",
                         "Rejected by " + cfg.serviceUrl +
                         ". Check the shared secret.", 0xF9A6);
    } else {
      display.showStatus(String(p.name) + " re-auth",
                         "Token expired. Re-run installer with -Refresh.", 0xF9A6);
    }
  } else if (p.lastPollMs == 0) {
    display.showStatus(p.name, "Loading usage...", 0xCD9A);
  } else {
    unsigned long since = millis() - p.lastPollMs;
    unsigned long nextIn = (since < p.pollIntervalMs) ? (p.pollIntervalMs - since) : 0;
    String retry = " Retrying in " + String((nextIn + 59999) / 60000) + "m.";
    if (p.status == FetchStatus::RateLimited) {
      display.showStatus(p.name, "Usage service rate limited." + retry, 0xFD20);
    } else if (p.status == FetchStatus::ParseError) {
      display.showStatus(p.name, "Unexpected response from usage service." + retry, 0xFD20);
    } else {
      display.showStatus(p.name, "Could not reach usage service." + retry, 0xFD20);
    }
  }
}

static void pollProvider(int i) {
  Provider& p = providers[i];
  FetchStatus s = UsageClient::fetch(p);
  p.lastPollMs = millis();
  if (s == FetchStatus::Ok) {
    p.lastGoodMs = millis();
    p.pollIntervalMs = POLL_INTERVAL_MS;
  } else if (s == FetchStatus::RateLimited) {
    p.pollIntervalMs = RetryPolicy::nextBackoff(p.pollIntervalMs,
                                                POLL_BACKOFF_MAX_MS);
    if (p.pollIntervalMs < POLL_MIN_INTERVAL_MS) p.pollIntervalMs = POLL_MIN_INTERVAL_MS;
  }
}

static bool anyPollDue() {
  // Service mode before the first successful poll has no providers yet.
  if (cfg.usesService() && nEnabled == 0) return true;
  for (int k = 0; k < nEnabled; k++) {
    Provider& p = providers[enabledIdx[k]];
    if (p.lastPollMs == 0 ||
        RetryPolicy::elapsed(millis(), p.lastPollMs, p.pollIntervalMs)) return true;
  }
  return false;
}

// Service mode: one request refreshes every provider at once.
static void pollService() {
  int count = 0;
  FetchStatus s = UsageClient::fetchService(cfg.serviceUrl, cfg.serviceSecret,
                                            providers, 2, count);
  unsigned long now = millis();

  if (s == FetchStatus::Ok && count > 0) {
    nEnabled = 0;
    for (int i = 0; i < count; i++) {
      providers[i].status = FetchStatus::Ok;
      providers[i].haveData = true;
      providers[i].lastPollMs = now;
      providers[i].lastGoodMs = now;
      providers[i].pollIntervalMs = POLL_INTERVAL_MS;
      enabledIdx[nEnabled++] = i;
    }
    if (visible >= nEnabled) visible = 0;
    return;
  }

  // Failure: keep whatever was last displayed, but record the status so the
  // footer shows OFFLINE/RATE LIMITED rather than silently going stale.
  if (nEnabled == 0) {
    providers[0].name = "Shannon";
    providers[0].status = s;
    providers[0].lastPollMs = now;
    providers[0].pollIntervalMs = POLL_INTERVAL_MS;
    enabledIdx[0] = 0;
    nEnabled = 1;
    visible = 0;
  } else {
    for (int k = 0; k < nEnabled; k++) {
      providers[enabledIdx[k]].status = s;
      providers[enabledIdx[k]].lastPollMs = now;
    }
  }
}

static void pollDueProviders() {
  if (!serviceWifi()) {
    if (!wifiStatusShown) {
      display.showStatus("WiFi", "Connecting to " + cfg.ssid + " ...", 0xFD20);
      wifiStatusShown = true;
    }
    return;
  }
  if (cfg.usesService()) {
    pollService();
    renderVisible();
    return;
  }
  for (int k = 0; k < nEnabled; k++) {
    Provider& p = providers[enabledIdx[k]];
    if (p.lastPollMs == 0 ||
        RetryPolicy::elapsed(millis(), p.lastPollMs, p.pollIntervalMs)) {
      pollProvider(enabledIdx[k]);
    }
  }
  renderVisible();
}

#ifndef PIO_UNIT_TESTING
void setup() {
  Serial.setRxBufferSize(4096);  // hold a full provisioning line (Codex JWT ~1KB)
  Serial.begin(115200);
  delay(200);
  display.begin();

  pinMode(PIN_BTN_TOP, INPUT_PULLUP);
  pinMode(PIN_BTN_BOTTOM, INPUT_PULLUP);

  cfg = Provisioning::load();
  bool forceProvision = (digitalRead(PIN_BTN_BOTTOM) == LOW);

  if (!cfg.valid || forceProvision) {
    enterProvisioning(cfg.valid ? 120000UL : 0UL);
    cfg = Provisioning::load();
    if (!cfg.valid) {
      display.showStatus("Setup", "Not provisioned. Power-cycle and run the installer.", 0xF9A6);
      return;
    }
  } else {
    // Provisioned: brief window so the installer can push a token refresh.
    display.showStatus("Shannon", "Starting... (listening for config)", 0xCD9A);
    Serial.println("PROVISION_READY");
    uint32_t t0 = millis();
    while (millis() - t0 < 8000) {
      if (Provisioning::pollSerialLine()) {
        display.showStatus("Setup", "Config updated. Restarting...", 0x2DEB);
        delay(500);
        ESP.restart();
      }
      delay(10);
    }
  }

  setupProviders();
  display.showStatus("Connecting", "Joining " + cfg.ssid + " ...", 0xCD9A);
  serviceWifi();
  TimeUtil::begin(cfg.tz);
  unsigned long t0 = millis();
  while (!TimeUtil::isSynced() && (millis() - t0) < 8000) delay(100);

  pollDueProviders();
  lastCycleMs = millis();
}

void loop() {
  // live re-provision over serial (installer -Refresh)
  if (Provisioning::pollSerialLine()) {
    display.showStatus("Setup", "New config saved. Restarting...", 0x2DEB);
    delay(600);
    ESP.restart();
  }

  // buttons (active low)
  int top = digitalRead(PIN_BTN_TOP);
  int bottom = digitalRead(PIN_BTN_BOTTOM);

  if (lastTop == HIGH && top == LOW) {
    // top: flip to next provider (if >1) and force-refresh it
    if (nEnabled > 1) { visible = (visible + 1) % nEnabled; lastCycleMs = millis(); }
    if (nEnabled > 0) providers[enabledIdx[visible]].lastPollMs = 0;
    renderVisible();
  }
  if (lastBottom == HIGH && bottom == LOW) bottomDownMs = millis();
  if (lastBottom == LOW && bottom == HIGH) {
    if (millis() - bottomDownMs > 2000) enterProvisioning(120000UL);  // long press
    else display.toggleDim();                                          // short press
  }
  lastTop = top;
  lastBottom = bottom;

  // WiFi reconnect and polling (per-provider cadence + 429 backoff)
  if (cfg.valid) {
    serviceWifi();
    if (anyPollDue()) pollDueProviders();
  }

  // auto-cycle pages every 20s when more than one provider is enabled
  if (nEnabled > 1 && (millis() - lastCycleMs) >= PAGE_CYCLE_MS) {
    visible = (visible + 1) % nEnabled;
    lastCycleMs = millis();
    renderVisible();
  }

  // periodic re-render so countdowns tick and the screen stays alive
  if (nEnabled > 0 && (millis() - lastRenderMs) >= RENDER_INTERVAL_MS) renderVisible();

  delay(30);
}
#endif
