// Hardware-independent data types shared by firmware and host tests.
#pragma once

#include <cstddef>
#include <cstdint>

namespace daq {

constexpr int kPulseChannels = 4;
constexpr int kTempChannels = 2;
constexpr int kSensors = 2;  // ZJ1, ZJ2

// Pulse channel order is fixed and matches GPIO4..7.
enum PulseIdx : uint8_t { kTorque1 = 0, kSpeed1 = 1, kTorque2 = 2, kSpeed2 = 3 };

constexpr int torqueIdx(int sensor) { return sensor == 0 ? kTorque1 : kTorque2; }
constexpr int speedIdx(int sensor) { return sensor == 0 ? kSpeed1 : kSpeed2; }

enum class PulseStatus : uint8_t {
  kOk,          // pulses counted, window valid
  kNoSignal,    // torque carrier absent (0 Hz is never a valid torque frequency)
  kNoPulses,    // speed: no pulses -> shaft stopped OR sensor disconnected (ambiguous)
  kCounterGap,  // acquisition poll gap too long; counter wrap may have been missed
  kOutOfBand,   // pulses counted, but the frequency is outside the sensor's physical band
                // (noise, overload or miswiring); raw counts are still recorded
};

enum class TempStatus : uint8_t {
  kOk,
  kMissing,   // mapped probe not found on the bus
  kError,     // CRC / disconnected read
  kStale,     // last good reading too old
  kUnmapped,  // no probe assigned to this channel
};

// Status of a derived (calculated) value. Only kOk values may be shown as valid.
enum class ValueStatus : uint8_t {
  kOk,
  kNoSignal,       // required input channel has no valid signal
  kUncalibrated,   // no valid calibration for this sensor
  kOutOfRange,     // input frequency outside the calibrated range
  kBelowMinPower,  // efficiency: input power too small to be meaningful
  kImplausible,    // efficiency outside plausible bounds, or input channel OUT_OF_BAND
};

const char* toString(PulseStatus s);
const char* toString(TempStatus s);
const char* toString(ValueStatus s);
const char* pulseChannelName(int idx);  // "torque_1", "speed_1", ...

// One acquisition window (~1 s). Raw values only; nothing is fabricated.
struct Record {
  uint32_t seq = 0;            // monotonic per boot, starts at 1
  uint64_t monotonic_us = 0;   // esp_timer time at the end of the window
  uint32_t window_us = 0;      // measured window duration
  int64_t wall_ms = -1;        // Unix epoch ms; -1 when the clock is not synced
  uint32_t max_poll_gap_us = 0;
  uint32_t counts[kPulseChannels] = {};
  float freq_hz[kPulseChannels] = {};
  PulseStatus pulse_status[kPulseChannels] = {};
  float temp_c[kTempChannels] = {};
  TempStatus temp_status[kTempChannels] = {TempStatus::kUnmapped, TempStatus::kUnmapped};
};

struct Value {
  float v = 0.0f;
  ValueStatus st = ValueStatus::kNoSignal;
  bool ok() const { return st == ValueStatus::kOk; }
};

struct Derived {
  Value rpm[kSensors];
  Value torque_nm[kSensors];
  Value power_w[kSensors];
  Value efficiency_pct;
};

// Per-sensor calibration. torque_valid must be set explicitly by an operator;
// there is deliberately no default frequency-to-torque conversion.
struct SensorCal {
  bool torque_valid = false;
  double k_nm_per_hz = 0.0;  // M = K * (f - f0)
  double f0_hz = 0.0;
  double min_hz = 0.0;       // validity range; min_hz >= max_hz disables the check
  double max_hz = 0.0;
  double ppr = 60.0;         // speed pulses per revolution (ASSUMED 60, verify)
  uint32_t version = 0;
  char date[32] = "";
  char note[96] = "";
};

struct DerivedConfig {
  int input_sensor = 0;            // ZJ1 = gearbox input (ASSUMPTION, documented)
  double min_input_power_w = 10.0;
  double max_efficiency_pct = 105.0;
};

// A record together with values derived from it at acquisition time.
struct RecordEx {
  Record rec;
  Derived der;
  uint32_t cal_version[kSensors] = {};
  uint32_t session_gen = 0;  // recording session active at window end (0 = none)
};

}  // namespace daq
