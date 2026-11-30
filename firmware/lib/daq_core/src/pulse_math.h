// Pure helpers for hardware pulse-counter arithmetic.
#pragma once

#include <cstdint>

#include "daq_types.h"

namespace daq {

// ESP32-S3 PCNT counts 0..hlim-1 and resets to 0 when it reaches hlim
// (verified on hardware: LEDC 20 kHz loopback, 6 wraps, error < 1 count).
// Valid only while fewer than hlim pulses arrive between two polls.
inline uint32_t pcntDelta(int16_t prev, int16_t cur, int16_t hlim) {
  int32_t d = static_cast<int32_t>(cur) - static_cast<int32_t>(prev);
  if (d < 0) d += hlim;
  return static_cast<uint32_t>(d);
}

inline float frequencyHz(uint32_t counts, uint32_t window_us) {
  if (window_us == 0) return 0.0f;
  return static_cast<float>(static_cast<double>(counts) * 1e6 / static_cast<double>(window_us));
}

// Classifies one pulse channel for one window. A poll gap longer than
// gap_limit_us means a counter wrap could have been missed.
inline PulseStatus classifyPulse(bool is_torque, uint32_t counts, uint32_t max_gap_us,
                                 uint32_t gap_limit_us) {
  if (max_gap_us > gap_limit_us) return PulseStatus::kCounterGap;
  if (counts == 0) return is_torque ? PulseStatus::kNoSignal : PulseStatus::kNoPulses;
  return PulseStatus::kOk;
}

}  // namespace daq
