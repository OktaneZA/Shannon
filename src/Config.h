// Compile-time configuration. Secrets (WiFi + OAuth token) are NOT here —
// they are provisioned at install time over serial and stored in NVS.
#pragma once

// ---- Usage endpoint (undocumented; mirrors OktaneZA/ClaudeCodeUsage) ----
#define USAGE_HOST   "api.anthropic.com"
#define USAGE_PATH   "/api/oauth/usage"
#define USAGE_BETA   "oauth-2025-04-20"          // anthropic-beta header
#define USAGE_UA     "claude-code/1.0.0"          // User-Agent (429 safeguard)

// ---- Polling ----
#define POLL_INTERVAL_MS      300000UL            // 5 min normal cadence
#define POLL_MIN_INTERVAL_MS  180000UL            // never poll faster than 3 min
#define POLL_BACKOFF_MAX_MS   1800000UL           // back off up to 30 min on 429

// ---- Time ----
// POSIX TZ string. Overridable at provisioning time (stored in NVS key "tz").
// Default: UTC. Example AU Eastern: "AEST-10AEDT,M10.1.0,M4.1.0/3"
#define DEFAULT_TZ   "UTC0"
#define NTP_SERVER_1 "pool.ntp.org"
#define NTP_SERVER_2 "time.nist.gov"

// ---- Thresholds for the colour states (percent) ----
#define WARN_PCT   50.0f
#define CRIT_PCT   80.0f

// ---- Buttons (LilyGo T-Display-S3) ----
#define PIN_BTN_TOP     14    // forces an immediate refresh
#define PIN_BTN_BOTTOM   0    // toggles backlight / dim (also BOOT)
#define PIN_LCD_POWER   15    // PWR_ON — drive HIGH to power the panel
#define PIN_LCD_BL      38    // backlight (active high); driven via LEDC directly

// ---- NVS namespace ----
#define NVS_NS "tokendev"
