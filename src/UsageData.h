// Parsed usage model — generalised across providers (Claude, Codex).
#pragma once

#include <Arduino.h>

enum class FetchStatus {
  Ok,
  Unauthorized,   // 401/403 — re-auth needed (re-run installer -Refresh)
  RateLimited,    // 429 — back off
  NetworkError,   // connect/TLS/timeout
  ParseError,
};

enum class ProviderKind { Claude, Codex };

// One displayed limit row (a usage window).
// label/name are owned Strings: in service mode they come from the JSON payload,
// which is freed once parsing returns, so they cannot be borrowed pointers.
struct UsageRow {
  bool        present = false;
  float       utilization = 0.0f;  // 0..100
  time_t      resetsAt = 0;        // epoch seconds (UTC), 0 if unknown
  String      label;               // e.g. "CURRENT SESSION"
  bool        weekly = false;      // controls reset-line formatting
};

// A monitored account/provider plus its latest usage + poll state.
struct Provider {
  ProviderKind kind = ProviderKind::Claude;
  String       name;               // "Claude" / "Codex"
  String       plan;               // "MAX" / "PLUS" / "PRO"
  String       token;              // OAuth access token (no "Bearer ")
  String       account;            // Codex ChatGPT-Account-Id (unused for Claude)
  bool         enabled = false;

  UsageRow     rows[3];
  int          rowCount = 0;
  time_t       fetchedAt = 0;
  bool         haveData = false;
  FetchStatus  status = FetchStatus::NetworkError;

  // poll scheduling (set/used by main)
  unsigned long pollIntervalMs = 300000UL;
  unsigned long lastPollMs = 0;
  unsigned long lastGoodMs = 0;
};
