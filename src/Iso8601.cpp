#include "Iso8601.h"

#include <ctype.h>
#include <stddef.h>

namespace Iso8601 {
namespace {

bool digits(const char* text, size_t pos, size_t count, int& value) {
  value = 0;
  for (size_t i = 0; i < count; ++i) {
    unsigned char c = static_cast<unsigned char>(text[pos + i]);
    if (!c || !isdigit(c)) return false;
    value = value * 10 + (c - '0');
  }
  return true;
}

bool leapYear(int year) {
  return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

int daysInMonth(int year, int month) {
  static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return days[month - 1] + ((month == 2 && leapYear(year)) ? 1 : 0);
}

// Howard Hinnant's civil-date conversion, yielding days since 1970-01-01.
int64_t daysFromCivil(int year, unsigned month, unsigned day) {
  year -= month <= 2;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(year - era * 400);
  const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + doe - 719468;
}

}  // namespace

bool parseUtc(const char* text, int64_t& epochSeconds) {
  if (!text) return false;

  int year, month, day, hour, minute, second;
  if (!digits(text, 0, 4, year) || text[4] != '-' ||
      !digits(text, 5, 2, month) || text[7] != '-' ||
      !digits(text, 8, 2, day) || (text[10] != 'T' && text[10] != 't') ||
      !digits(text, 11, 2, hour) || text[13] != ':' ||
      !digits(text, 14, 2, minute) || text[16] != ':' ||
      !digits(text, 17, 2, second)) {
    return false;
  }
  if (year < 1 || month < 1 || month > 12 || day < 1 ||
      day > daysInMonth(year, month) || hour > 23 || minute > 59 || second > 59) {
    return false;
  }

  size_t pos = 19;
  if (text[pos] == '.' || text[pos] == ',') {
    ++pos;
    size_t fractionStart = pos;
    while (isdigit(static_cast<unsigned char>(text[pos]))) ++pos;
    if (pos == fractionStart) return false;
  }

  int offsetSeconds = 0;
  if (text[pos] == 'Z' || text[pos] == 'z') {
    ++pos;
  } else if (text[pos] == '+' || text[pos] == '-') {
    int sign = text[pos++] == '+' ? 1 : -1;
    int offsetHour, offsetMinute;
    if (!digits(text, pos, 2, offsetHour)) return false;
    pos += 2;
    if (text[pos] == ':') ++pos;
    if (!digits(text, pos, 2, offsetMinute)) return false;
    pos += 2;
    if (offsetHour > 23 || offsetMinute > 59) return false;
    offsetSeconds = sign * (offsetHour * 3600 + offsetMinute * 60);
  }
  if (text[pos] != '\0') return false;

  int64_t localSeconds = daysFromCivil(year, static_cast<unsigned>(month),
                                       static_cast<unsigned>(day)) * 86400 +
                         hour * 3600 + minute * 60 + second;
  epochSeconds = localSeconds - offsetSeconds;
  return true;
}

}  // namespace Iso8601
