#include "acquisition.h"

#include <Arduino.h>
#include <esp_task_wdt.h>

#include "app_config.h"
#include "calibration_store.h"
#include "derived.h"
#include "live_store.h"
#include "pulse_counter.h"
#include "pulse_math.h"
#include "session.h"
#include "sys_state.h"
#include "temperature.h"

namespace acq {

namespace {

QueueHandle_t g_storage_q = nullptr;

daq::RecordEx buildRecord(uint32_t seq, const pulse::Totals& prev, const pulse::Totals& cur,
                          uint32_t max_gap_us) {
  daq::RecordEx rx;
  daq::Record& r = rx.rec;
  r.seq = seq;
  r.monotonic_us = static_cast<uint64_t>(cur.t_us);
  r.window_us = static_cast<uint32_t>(cur.t_us - prev.t_us);
  r.wall_ms = sys::wallMs();
  r.max_poll_gap_us = max_gap_us;
  for (int i = 0; i < daq::kPulseChannels; ++i) {
    const uint64_t d = cur.count[i] - prev.count[i];
    r.counts[i] = d > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(d);
    r.freq_hz[i] = daq::frequencyHz(r.counts[i], r.window_us);
    const bool is_torque = (i == daq::kTorque1 || i == daq::kTorque2);
    r.pulse_status[i] =
        daq::classifyPulse(is_torque, r.counts[i], r.freq_hz[i],
                           is_torque ? cfg::kTorqueBand : cfg::kSpeedBand, max_gap_us,
                           cfg::kPollGapLimitUs);
  }
  temps::latest(r.temp_c, r.temp_status);

  daq::SensorCal cal[daq::kSensors];
  calib::getAll(cal);
  rx.der = daq::computeDerived(r, cal, calib::derivedConfig());
  for (int s = 0; s < daq::kSensors; ++s) rx.cal_version[s] = cal[s].version;
  rx.session_gen = session::activeGen();  // membership decided at window end
  return rx;
}

void publish(const daq::RecordEx& rx) {
  sys::Diag& d = sys::diag();
  d.records_produced++;
  sys::updateMinMax(d.window_min_us, d.window_max_us, rx.rec.window_us);
  if (rx.rec.max_poll_gap_us > d.max_poll_gap_us.load()) {
    d.max_poll_gap_us.store(rx.rec.max_poll_gap_us);
  }
  if (rx.rec.max_poll_gap_us > cfg::kPollGapLimitUs) d.counter_gap_windows++;
  live::push(rx);
  if (xQueueSend(g_storage_q, &rx, 0) != pdTRUE) d.queue_drops++;
}

void task(void*) {
  esp_task_wdt_add(nullptr);
  if (!pulse::begin()) log_e("Pulse counter init failed");
  pulse::Totals prev = pulse::poll();
  int64_t last_poll_us = prev.t_us;
  uint32_t max_gap_us = 0;
  uint32_t polls = 0;
  uint32_t seq = 0;

  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(cfg::kPollPeriodMs));
    esp_task_wdt_reset();
    const pulse::Totals cur = pulse::poll();
    const uint32_t gap = static_cast<uint32_t>(cur.t_us - last_poll_us);
    if (gap > max_gap_us) max_gap_us = gap;
    last_poll_us = cur.t_us;
    if (++polls < cfg::kPollsPerRecord) continue;

    publish(buildRecord(++seq, prev, cur, max_gap_us));
    prev = cur;
    polls = 0;
    max_gap_us = 0;
  }
}

}  // namespace

void begin(QueueHandle_t storage_queue) {
  g_storage_q = storage_queue;
  // Core 1, above the Arduino loop; Wi-Fi/TCP run on core 0.
  xTaskCreatePinnedToCore(task, "acq", 6144, nullptr, configMAX_PRIORITIES - 3, nullptr, 1);
}

}  // namespace acq
