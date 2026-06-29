#include "TimeUtil.h"

#include <time.h>

#include "Config.h"
#include "Iso8601.h"

namespace TimeUtil {

void begin(const String& tz) {
  // configTzTime applies the POSIX TZ and starts SNTP in one call.
  configTzTime(tz.length() ? tz.c_str() : DEFAULT_TZ, NTP_SERVER_1, NTP_SERVER_2);
}

bool isSynced() {
  time_t now = time(nullptr);
  return now > 1700000000;  // ~2023-11; anything earlier means clock not set yet
}

time_t parseIso8601Utc(const char* iso) {
  int64_t epoch = 0;
  return Iso8601::parseUtc(iso, epoch) ? static_cast<time_t>(epoch) : 0;
}

String formatCountdown(time_t target) {
  return formatCountdownFrom(target, time(nullptr));
}

String formatCountdownFrom(time_t target, time_t now) {
  long diff = (long)(target - now);
  if (target == 0) return "—";
  if (diff <= 0) return "now";

  long days = diff / 86400;
  long hours = (diff % 86400) / 3600;
  long mins = (diff % 3600) / 60;

  char buf[24];
  if (days > 0) {
    snprintf(buf, sizeof(buf), "%ldd %ldh", days, hours);
  } else if (hours > 0) {
    snprintf(buf, sizeof(buf), "%ldh %02ldm", hours, mins);
  } else {
    snprintf(buf, sizeof(buf), "%ldm", mins);
  }
  return String(buf);
}

String formatLocalDayTime(time_t epoch) {
  if (epoch == 0) return "—";
  struct tm lt;
  localtime_r(&epoch, &lt);
  char buf[24];
  // e.g. "Thu 4:59 AM"
  strftime(buf, sizeof(buf), "%a %I:%M %p", &lt);
  // strip a leading zero on the 12-hour clock ("04:59" -> "4:59")
  char* p = strchr(buf, ' ');
  if (p && p[1] == '0') {
    memmove(p + 1, p + 2, strlen(p + 2) + 1);
  }
  return String(buf);
}

String formatLocalClock(time_t epoch) {
  if (epoch == 0) return "--:--:--";
  struct tm lt;
  localtime_r(&epoch, &lt);
  char buf[16];
  strftime(buf, sizeof(buf), "%H:%M:%S", &lt);
  return String(buf);
}

}  // namespace TimeUtil
