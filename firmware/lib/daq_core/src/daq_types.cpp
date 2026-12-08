#include "daq_types.h"

namespace daq {

const char* toString(PulseStatus s) {
  switch (s) {
    case PulseStatus::kOk: return "OK";
    case PulseStatus::kNoSignal: return "NO_SIGNAL";
    case PulseStatus::kNoPulses: return "NO_PULSES";
    case PulseStatus::kCounterGap: return "COUNTER_GAP";
    case PulseStatus::kOutOfBand: return "OUT_OF_BAND";
  }
  return "UNKNOWN";
}

const char* toString(TempStatus s) {
  switch (s) {
    case TempStatus::kOk: return "OK";
    case TempStatus::kMissing: return "MISSING";
    case TempStatus::kError: return "ERROR";
    case TempStatus::kStale: return "STALE";
    case TempStatus::kUnmapped: return "UNMAPPED";
  }
  return "UNKNOWN";
}

const char* toString(ValueStatus s) {
  switch (s) {
    case ValueStatus::kOk: return "OK";
    case ValueStatus::kNoSignal: return "NO_SIGNAL";
    case ValueStatus::kUncalibrated: return "UNCALIBRATED";
    case ValueStatus::kOutOfRange: return "OUT_OF_RANGE";
    case ValueStatus::kBelowMinPower: return "BELOW_MIN_POWER";
    case ValueStatus::kImplausible: return "IMPLAUSIBLE";
  }
  return "UNKNOWN";
}

const char* pulseChannelName(int idx) {
  static const char* const kNames[kPulseChannels] = {"torque_1", "speed_1", "torque_2", "speed_2"};
  if (idx < 0 || idx >= kPulseChannels) return "invalid";
  return kNames[idx];
}

}  // namespace daq
