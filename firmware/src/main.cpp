// COREWind DAQ — ESP32-S3 firmware, standalone mode.
// The ESP32 acquires the 4 pulse channels and 2 DS18B20 probes, serves the web
// GUI over its own Wi-Fi access point and records sessions to microSD.
// Raspberry Pi integration (uplink with ACK protocol) is a later phase.

#include <Arduino.h>
#include <esp_task_wdt.h>

#include "acquisition.h"
#include "app_config.h"
#include "calibration_store.h"
#include "display.h"
#include "live_store.h"
#include "net.h"
#include "pulse_counter.h"
#include "secrets_loader.h"
#include "session.h"
#include "storage.h"
#include "sys_state.h"
#include "temperature.h"
#include "web_json.h"
#include "web_server.h"

namespace {

uint32_t g_last_log_ms = 0;

void configureIdlePins() {
  pinMode(cfg::kPinSpare1, INPUT_PULLDOWN);  // reserved, not counted yet
  pinMode(cfg::kPinSpare2, INPUT_PULLDOWN);
  pinMode(cfg::kPinButton, INPUT_PULLUP);    // optional button, not used yet
  pinMode(cfg::kPinLed, OUTPUT);
  digitalWrite(cfg::kPinLed, LOW);
}

void updateLed() {
  // Slow blink = running, fast blink = recording, solid = SD problem while recording.
  const bool rec = session::get().active;
  const bool sd = storage::status().sd_mounted;
  const uint32_t period = rec ? 250 : 1000;
  const bool on = (rec && !sd) ? true : ((millis() / period) % 2) == 0;
  digitalWrite(cfg::kPinLed, on ? HIGH : LOW);
}

void logStatusLine() {
  daq::RecordEx rx;
  const bool have = live::latest(rx);
  const storage::Status st = storage::status();
  const net::Info ni = net::info();
  if (have) {
    uint8_t lvl[daq::kPulseChannels];
    pulse::levels(lvl);
    Serial.printf(
        "[status] seq=%lu win=%.1fms f=[%.0f %.0f %.0f %.0f]Hz st=[%s %s %s %s] lvl=[%u%u%u%u] "
        "T=[%s %s] sd=%d pend=%u rec=%d clients=%d heap=%u\n",
        static_cast<unsigned long>(rx.rec.seq), rx.rec.window_us / 1000.0,
        rx.rec.freq_hz[0], rx.rec.freq_hz[1], rx.rec.freq_hz[2], rx.rec.freq_hz[3],
        daq::toString(rx.rec.pulse_status[0]), daq::toString(rx.rec.pulse_status[1]),
        daq::toString(rx.rec.pulse_status[2]), daq::toString(rx.rec.pulse_status[3]),
        lvl[0], lvl[1], lvl[2], lvl[3],
        daq::toString(rx.rec.temp_status[0]), daq::toString(rx.rec.temp_status[1]),
        st.sd_mounted, static_cast<unsigned>(st.pending), session::get().active, ni.ap_clients,
        ESP.getFreeHeap());
  } else {
    Serial.println("[status] no records yet");
  }
}

// Serial console: 'j' prints the /api/live JSON, 's' the /api/status JSON.
void handleSerialCommands() {
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c != 'j' && c != 's') continue;
    JsonDocument doc;
    if (c == 'j') {
      webjson::live(doc.to<JsonObject>());
    } else {
      webjson::status(doc.to<JsonObject>());
    }
    serializeJson(doc, Serial);
    Serial.println();
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(200);
  esp_task_wdt_init(cfg::kTaskWdtSeconds, true);  // hung task -> reboot
  configureIdlePins();

  sys::begin();
  Serial.printf("\nCOREWind DAQ fw %s  device=%s  boot=%s  reset=%s\n", CW_FW_VERSION,
                sys::deviceId(), sys::bootId(), sys::resetReason());
  Serial.printf("PSRAM %u bytes, heap %u bytes\n", ESP.getPsramSize(), ESP.getFreeHeap());
  if (CW_SECRETS_ARE_DEFAULT) {
    Serial.println("WARNING: include/secrets.h missing, using placeholder passwords");
  }

  calib::begin();
  session::begin();
  live::begin();
  storage::begin();
  temps::begin();
  acq::begin(storage::recordQueue());
  net::begin();
  web::begin();
  display::begin();
}

void loop() {
  net::loop();
  updateLed();
  handleSerialCommands();
  if (millis() - g_last_log_ms >= 5000) {
    g_last_log_ms = millis();
    logStatusLine();
  }
  delay(50);
}
