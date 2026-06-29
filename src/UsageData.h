// Parsed usage model. Mirrors the /api/oauth/usage response buckets.
#pragma once

#include <Arduino.h>

struct UsageBucket {
  bool    present = false;
  float   utilization = 0.0f;     // 0..100
  time_t  resetsAt = 0;           // epoch seconds (UTC), 0 if unknown
};

struct UsageData {
  UsageBucket fiveHour;     // -> "Current Session"
  UsageBucket sevenDay;     // -> "Weekly - All Models"
  UsageBucket sevenDaySonnet;
  UsageBucket sevenDayOpus; // present on some accounts
  time_t      fetchedAt = 0;
  bool        valid = false;
};

enum class FetchStatus {
  Ok,
  Unauthorized,   // 401/403 — re-auth needed
  RateLimited,    // 429 — back off
  NetworkError,   // connect/TLS/timeout
  ParseError,
};
