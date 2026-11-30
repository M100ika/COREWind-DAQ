#include "calibration_store.h"

#include <Arduino.h>
#include <Preferences.h>

#include "app_config.h"

namespace calib {

namespace {

constexpr uint32_t kMagic = 0x43414C31;  // "CAL1"
constexpr uint16_t kLayout = 1;

struct Blob {
  uint32_t magic;
  uint16_t layout;
  uint16_t size;
  daq::SensorCal cal;
};

SemaphoreHandle_t g_mutex = nullptr;
daq::SensorCal g_cal[daq::kSensors];

const char* key(int sensor) { return sensor == 0 ? "zj1" : "zj2"; }

bool load(int sensor, daq::SensorCal& out) {
  Preferences p;
  p.begin("cal", false);  // RW: creates the namespace on first boot
  Blob b = {};
  const size_t n = p.isKey(key(sensor)) ? p.getBytes(key(sensor), &b, sizeof(b)) : 0;
  p.end();
  if (n != sizeof(b) || b.magic != kMagic || b.layout != kLayout || b.size != sizeof(b.cal)) {
    return false;
  }
  b.cal.date[sizeof(b.cal.date) - 1] = '\0';
  b.cal.note[sizeof(b.cal.note) - 1] = '\0';
  out = b.cal;
  return true;
}

bool store(int sensor, const daq::SensorCal& c) {
  Blob b = {};
  b.magic = kMagic;
  b.layout = kLayout;
  b.size = sizeof(b.cal);
  b.cal = c;
  Preferences p;
  if (!p.begin("cal", false)) return false;
  const size_t n = p.putBytes(key(sensor), &b, sizeof(b));
  p.end();
  return n == sizeof(b);
}

}  // namespace

void begin() {
  g_mutex = xSemaphoreCreateMutex();
  for (int s = 0; s < daq::kSensors; ++s) {
    if (!load(s, g_cal[s])) {
      g_cal[s] = daq::SensorCal();  // uncalibrated, PPR 60 (assumed)
      log_w("ZJ%d: no stored calibration, torque/power/efficiency disabled", s + 1);
    } else {
      log_i("ZJ%d: calibration v%lu valid=%d", s + 1, static_cast<unsigned long>(g_cal[s].version),
            g_cal[s].torque_valid);
    }
  }
}

void getAll(daq::SensorCal out[daq::kSensors]) {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  for (int s = 0; s < daq::kSensors; ++s) out[s] = g_cal[s];
  xSemaphoreGive(g_mutex);
}

daq::SensorCal get(int sensor) {
  daq::SensorCal all[daq::kSensors];
  getAll(all);
  return all[sensor == 1 ? 1 : 0];
}

bool save(int sensor, const daq::SensorCal& c, daq::SensorCal* out) {
  if (sensor < 0 || sensor >= daq::kSensors) return false;
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  daq::SensorCal next = c;
  next.version = g_cal[sensor].version + 1;
  const bool ok = store(sensor, next);
  if (ok) g_cal[sensor] = next;
  xSemaphoreGive(g_mutex);
  if (ok && out != nullptr) *out = next;
  return ok;
}

daq::DerivedConfig derivedConfig() {
  daq::DerivedConfig d;
  d.input_sensor = cfg::kEfficiencyInputSensor;
  d.min_input_power_w = cfg::kMinInputPowerW;
  d.max_efficiency_pct = cfg::kMaxEfficiencyPct;
  return d;
}

}  // namespace calib
