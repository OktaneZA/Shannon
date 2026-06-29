#pragma once

#include <stdint.h>

namespace Iso8601 {

// Parse an ISO-8601 timestamp into UTC epoch seconds. Accepts a trailing Z,
// numeric offsets (+01:00 / -0530), optional fractional seconds, or no suffix
// (treated as UTC). Returns false for malformed or out-of-range values.
bool parseUtc(const char* text, int64_t& epochSeconds);

}  // namespace Iso8601
