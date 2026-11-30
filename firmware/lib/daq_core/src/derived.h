// Derived quantities (RPM, torque, power, efficiency) with strict validity gating.
#pragma once

#include "daq_types.h"

namespace daq {

constexpr double kGravity = 9.80665;  // m/s^2
constexpr double kPi = 3.14159265358979323846;

// RPM = 60 * f / PPR. Valid only when the speed channel status is OK.
Value computeRpm(const Record& r, int sensor, const SensorCal& cal);

// M = K * (f - f0). Valid only with an explicit calibration and a live carrier.
Value computeTorque(const Record& r, int sensor, const SensorCal& cal);

// P = 2*pi*(RPM/60)*M.
Value computePower(const Value& rpm, const Value& torque);

// eta = 100 * P_out / P_in, gated by minimum input power and plausibility.
Value computeEfficiency(const Value& p_in, const Value& p_out, const DerivedConfig& cfg);

Derived computeDerived(const Record& r, const SensorCal cal[kSensors], const DerivedConfig& cfg);

// Load-arm reference torque: M = m * g * L (force perpendicular to the arm).
double loadArmTorqueNm(double mass_kg, double arm_m);

}  // namespace daq
