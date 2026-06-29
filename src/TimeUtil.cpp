#include "TimeUtil.h"

#include <time.h>

#include "Config.h"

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
  if (!iso || !*iso) return 0;
  int y, mo, d, h, mi, s;
  // Accept "YYYY-MM-DDTHH:MM:SS" with optional fraction/zone we ignore.
  if (sscanf(iso, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6) return 0;

  struct tm tmv = {};
  tmv.tm_year = y - 1900;
  tmv.tm_mon = mo - 1;
  tmv.tm_mday = d;
  tmv.tm_hour = h;
  tmv.tm_min = mi;
  tmv.tm_sec = s;

  // The timestamp is UTC; convert with the UTC-based timegm equivalent.
  // newlib lacks timegm(), so compute via the TZ trick.
  char* oldtz = getenv("TZ");
  String saved = oldtz ? String(oldtz) : String();
  setenv("TZ", "UTC0", 1);
  tzset();
  time_t result = mktime(&tmv);
  if (saved.length()) {
    setenv("TZ", saved.c_str(), 1);
  } else {
    setenv("TZ", DEFAULT_TZ, 1);
  }
  tzset();
  return result;
}

String formatCountdown(time_t target) {
  time_t now = time(nullptr);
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
