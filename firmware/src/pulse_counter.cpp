#include "pulse_counter.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/pcnt.h>
#include <esp_timer.h>
#include <soc/gpio_periph.h>

#include "app_config.h"
#include "pulse_math.h"

namespace pulse {

namespace {

constexpr pcnt_unit_t kUnits[daq::kPulseChannels] = {PCNT_UNIT_0, PCNT_UNIT_1, PCNT_UNIT_2,
                                                     PCNT_UNIT_3};
int16_t g_last[daq::kPulseChannels] = {};
Totals g_totals = {};
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;

bool configureUnit(int idx) {
  pcnt_config_t c = {};
  c.pulse_gpio_num = cfg::kPinPulse[idx];
  c.ctrl_gpio_num = PCNT_PIN_NOT_USED;
  c.lctrl_mode = PCNT_MODE_KEEP;
  c.hctrl_mode = PCNT_MODE_KEEP;
  c.pos_mode = PCNT_COUNT_INC;  // count rising edges only
  c.neg_mode = PCNT_COUNT_DIS;
  c.counter_h_lim = cfg::kPcntHighLimit;
  c.counter_l_lim = -1;
  c.unit = kUnits[idx];
  c.channel = PCNT_CHANNEL_0;
  if (pcnt_unit_config(&c) != ESP_OK) return false;
  pcnt_set_filter_value(kUnits[idx], cfg::kPcntFilterApbCycles);
  pcnt_filter_enable(kUnits[idx]);
  pcnt_counter_pause(kUnits[idx]);
  pcnt_counter_clear(kUnits[idx]);
  return true;
}

#ifdef CW_SELFTEST_SIGNALS
// Drives LEDC square waves on the (unconnected) self-test pins and keeps the
// pad input enabled so PCNT counts the generated signal.
void startSelftestSignals() {
  for (int i = 0; i < daq::kPulseChannels; ++i) {
    const uint8_t ch = static_cast<uint8_t>(i * 2);  // channels 0,2,4,6 -> separate timers
    const uint32_t f = cfg::kSelftestHz[i];
    uint8_t bits = 1;
    while (bits < 14 && (80000000UL >> (bits + 1)) / f >= 2) ++bits;
    const double actual = ledcSetup(ch, f, bits);
    ledcAttachPin(cfg::kPinPulse[i], ch);
    ledcWrite(ch, 1U << (bits - 1));
    PIN_INPUT_ENABLE(GPIO_PIN_MUX_REG[cfg::kPinPulse[i]]);
    log_w("SELFTEST: GPIO%d generates %.3f Hz (%u bits)", cfg::kPinPulse[i], actual, bits);
  }
}
#endif

}  // namespace

bool begin() {
  bool ok = true;
  for (int i = 0; i < daq::kPulseChannels; ++i) {
    if (!configureUnit(i)) {
      log_e("PCNT unit %d (GPIO%d) config failed", i, cfg::kPinPulse[i]);
      ok = false;
    }
  }
  // The IDF PCNT driver enables the internal pull-up on the input; harmless next
  // to the external 4.7k pull-up of the LM393 open-collector output.
#ifdef CW_SELFTEST_SIGNALS
  startSelftestSignals();
#endif
  for (int i = 0; i < daq::kPulseChannels; ++i) pcnt_counter_resume(kUnits[i]);
  g_totals.t_us = esp_timer_get_time();
  return ok;
}

Totals poll() {
  int16_t raw[daq::kPulseChannels];
  portENTER_CRITICAL(&g_mux);
  const int64_t t0 = esp_timer_get_time();
  for (int i = 0; i < daq::kPulseChannels; ++i) pcnt_get_counter_value(kUnits[i], &raw[i]);
  const int64_t t1 = esp_timer_get_time();
  portEXIT_CRITICAL(&g_mux);

  for (int i = 0; i < daq::kPulseChannels; ++i) {
    g_totals.count[i] += daq::pcntDelta(g_last[i], raw[i], cfg::kPcntHighLimit);
    g_last[i] = raw[i];
  }
  g_totals.t_us = (t0 + t1) / 2;
  return g_totals;
}

void levels(uint8_t out[daq::kPulseChannels]) {
  for (int i = 0; i < daq::kPulseChannels; ++i) {
    out[i] = static_cast<uint8_t>(gpio_get_level(static_cast<gpio_num_t>(cfg::kPinPulse[i])));
  }
}

}  // namespace pulse
