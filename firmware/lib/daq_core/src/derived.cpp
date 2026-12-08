#include "derived.h"

namespace daq {

namespace {

Value make(double v, ValueStatus st) {
  Value out;
  out.v = static_cast<float>(v);
  out.st = st;
  return out;
}

// Status of a derived value whose input channel is not OK.
ValueStatus inputStatus(PulseStatus st) {
  return st == PulseStatus::kOutOfBand ? ValueStatus::kImplausible : ValueStatus::kNoSignal;
}

}  // namespace

Value computeRpm(const Record& r, int sensor, const SensorCal& cal) {
  const int idx = speedIdx(sensor);
  if (r.pulse_status[idx] != PulseStatus::kOk) return make(0.0, inputStatus(r.pulse_status[idx]));
  if (!(cal.ppr > 0.0)) return make(0.0, ValueStatus::kUncalibrated);
  return make(60.0 * static_cast<double>(r.freq_hz[idx]) / cal.ppr, ValueStatus::kOk);
}

Value computeTorque(const Record& r, int sensor, const SensorCal& cal) {
  const int idx = torqueIdx(sensor);
  if (r.pulse_status[idx] != PulseStatus::kOk) return make(0.0, inputStatus(r.pulse_status[idx]));
  if (!cal.torque_valid || cal.k_nm_per_hz == 0.0) return make(0.0, ValueStatus::kUncalibrated);
  const double f = r.freq_hz[idx];
  const double m = cal.k_nm_per_hz * (f - cal.f0_hz);
  const bool range_enabled = cal.min_hz < cal.max_hz;
  if (range_enabled && (f < cal.min_hz || f > cal.max_hz)) {
    return make(m, ValueStatus::kOutOfRange);
  }
  return make(m, ValueStatus::kOk);
}

Value computePower(const Value& rpm, const Value& torque) {
  if (!rpm.ok()) return make(0.0, rpm.st);
  if (!torque.ok()) return make(0.0, torque.st);
  const double p = 2.0 * kPi * (static_cast<double>(rpm.v) / 60.0) * static_cast<double>(torque.v);
  return make(p, ValueStatus::kOk);
}

Value computeEfficiency(const Value& p_in, const Value& p_out, const DerivedConfig& cfg) {
  if (!p_in.ok()) return make(0.0, p_in.st);
  if (!p_out.ok()) return make(0.0, p_out.st);
  if (static_cast<double>(p_in.v) < cfg.min_input_power_w) {
    return make(0.0, ValueStatus::kBelowMinPower);
  }
  const double eta = 100.0 * static_cast<double>(p_out.v) / static_cast<double>(p_in.v);
  if (eta < 0.0 || eta > cfg.max_efficiency_pct) return make(eta, ValueStatus::kImplausible);
  return make(eta, ValueStatus::kOk);
}

Derived computeDerived(const Record& r, const SensorCal cal[kSensors], const DerivedConfig& cfg) {
  Derived d;
  for (int s = 0; s < kSensors; ++s) {
    d.rpm[s] = computeRpm(r, s, cal[s]);
    d.torque_nm[s] = computeTorque(r, s, cal[s]);
    d.power_w[s] = computePower(d.rpm[s], d.torque_nm[s]);
  }
  const int in = (cfg.input_sensor == 1) ? 1 : 0;
  const int out = 1 - in;
  d.efficiency_pct = computeEfficiency(d.power_w[in], d.power_w[out], cfg);
  return d;
}

double loadArmTorqueNm(double mass_kg, double arm_m) { return mass_kg * kGravity * arm_m; }

}  // namespace daq
