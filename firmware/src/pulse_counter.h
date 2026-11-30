// Hardware pulse counting on the four PCNT units (GPIO4..7).
#pragma once

#include <cstdint>

#include "daq_types.h"

namespace pulse {

struct Totals {
  uint64_t count[daq::kPulseChannels];  // accumulated since begin()
  int64_t t_us;                          // esp_timer time of the counter read
};

bool begin();

// Reads all four counters atomically (within a few microseconds) and
// accumulates them. Must be called at least every ~1.5 s at 20 kHz.
Totals poll();

}  // namespace pulse
