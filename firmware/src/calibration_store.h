// Per-sensor calibration persisted in NVS (survives power loss and reflashing
// unless NVS is erased).
#pragma once

#include "daq_types.h"

namespace calib {

void begin();

void getAll(daq::SensorCal out[daq::kSensors]);
daq::SensorCal get(int sensor);  // sensor index 0 or 1

// Stores a new calibration; version is assigned automatically (previous + 1).
// Returns the stored calibration via out (may be nullptr).
bool save(int sensor, const daq::SensorCal& c, daq::SensorCal* out);

daq::DerivedConfig derivedConfig();

}  // namespace calib
