#pragma once

#include <stdint.h>

namespace RetryPolicy {

inline bool elapsed(uint32_t now, uint32_t since, uint32_t interval) {
  return static_cast<uint32_t>(now - since) >= interval;
}

inline uint32_t nextBackoff(uint32_t current, uint32_t maximum) {
  if (current >= maximum || current > maximum / 2) return maximum;
  return current * 2;
}

}  // namespace RetryPolicy
