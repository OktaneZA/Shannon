#pragma once
#include <Arduino.h>

namespace TimeUtil {
// Start SNTP with the given POSIX TZ string. Non-blocking; call isSynced() later.
void begin(const String& tz);
bool isSynced();

// Parse an ISO-8601 UTC timestamp ("2026-04-11T07:00:00Z" / with fractional
// seconds and/or "+00:00") into epoch seconds. Returns 0 on failure.
time_t parseIso8601Utc(const char* iso);

// "4h 47m" / "12m" / "now" — relative time until `target` from now.
String formatCountdown(time_t target);

// "Thu 4:59 AM" in local time.
String formatLocalDayTime(time_t epoch);

// "20:12:49" local clock.
String formatLocalClock(time_t epoch);
}  // namespace TimeUtil
