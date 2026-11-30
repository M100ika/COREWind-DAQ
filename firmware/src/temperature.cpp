#include "temperature.h"

#include <Arduino.h>
#include <DallasTemperature.h>
#include <OneWire.h>
#include <Preferences.h>

#include <cstring>

#include "app_config.h"
#include "sys_state.h"
#include "validation.h"

namespace temps {

namespace {

struct ChannelState {
  float c = 0.0f;
  bool have_reading = false;
  uint32_t last_ok_ms = 0;
  daq::TempStatus st = daq::TempStatus::kUnmapped;
};

OneWire g_ow(cfg::kPinOneWire);
DallasTemperature g_dt(&g_ow);
SemaphoreHandle_t g_mutex = nullptr;
BusInfo g_info;  // guarded by g_mutex
ChannelState g_ch[daq::kTempChannels];
char g_saved[daq::kTempChannels][17] = {};  // operator mapping from NVS
bool g_force_rescan = false;                // set by setMapping(), handled by the task

void romToHex(const uint8_t* rom, char* out) {
  for (int i = 0; i < 8; ++i) snprintf(out + 2 * i, 3, "%02X", rom[i]);
}

bool hexToRom(const char* hex, uint8_t* rom) {
  if (!daq::isValidRomHex(hex)) return false;
  for (int i = 0; i < 8; ++i) {
    char b[3] = {hex[2 * i], hex[2 * i + 1], 0};
    rom[i] = static_cast<uint8_t>(strtoul(b, nullptr, 16));
  }
  return true;
}

void loadSavedMapping() {
  Preferences p;
  p.begin("tmap", false);  // RW: creates the namespace on first boot
  if (p.isKey("t1")) p.getString("t1", g_saved[0], sizeof(g_saved[0]));
  if (p.isKey("t2")) p.getString("t2", g_saved[1], sizeof(g_saved[1]));
  p.end();
}

struct ScanResult {
  int found = 0;
  char roms[kMaxProbes][17] = {};
};

// Searches the bus (tens of ms). Touches only the bus: call WITHOUT g_mutex.
ScanResult scanBus() {
  ScanResult r;
  uint8_t rom[8];
  g_ow.reset_search();
  while (r.found < kMaxProbes && g_ow.search(rom)) {
    if (OneWire::crc8(rom, 7) != rom[7]) continue;
    romToHex(rom, r.roms[r.found++]);
  }
  // Insertion sort: deterministic auto-mapping (lowest ROM -> temp_1).
  for (int i = 1; i < r.found; ++i) {
    char key[17];
    memcpy(key, r.roms[i], sizeof(key));
    int j = i - 1;
    while (j >= 0 && strcmp(r.roms[j], key) > 0) {
      memcpy(r.roms[j + 1], r.roms[j], sizeof(key));
      --j;
    }
    memcpy(r.roms[j + 1], key, sizeof(key));
  }
  return r;
}

// Installs a scan result and recomputes the mapping. Caller holds g_mutex.
void applyScanLocked(const ScanResult& r) {
  g_info.found = r.found;
  memcpy(g_info.roms, r.roms, sizeof(g_info.roms));
  g_info.scans++;
  const bool have_saved = g_saved[0][0] != '\0' || g_saved[1][0] != '\0';
  g_info.auto_mapped = !have_saved;
  for (int ch = 0; ch < daq::kTempChannels; ++ch) {
    const char* src = have_saved ? g_saved[ch] : (ch < r.found ? r.roms[ch] : "");
    strncpy(g_info.mapped[ch], src, sizeof(g_info.mapped[ch]) - 1);
    g_info.mapped[ch][sizeof(g_info.mapped[ch]) - 1] = '\0';
  }
}

// A DS18B20 that lost power reports its reset value 85.0 C with a valid CRC.
// Accept exactly 85.0 only if the channel was already hot.
bool isPowerOnValue(float c, const ChannelState& prev) {
  return c == 85.0f && !(prev.have_reading && prev.c >= 80.0f);
}

bool isPresentLocked(const char* hex) {
  for (int i = 0; i < g_info.found; ++i) {
    if (strcmp(g_info.roms[i], hex) == 0) return true;
  }
  return false;
}

bool needsRescanLocked() {
  for (int ch = 0; ch < daq::kTempChannels; ++ch) {
    if (g_info.mapped[ch][0] == '\0' || !isPresentLocked(g_info.mapped[ch])) return true;
  }
  return false;
}

void readChannels() {
  char mapped[daq::kTempChannels][17];
  bool present[daq::kTempChannels];
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  for (int ch = 0; ch < daq::kTempChannels; ++ch) {
    memcpy(mapped[ch], g_info.mapped[ch], sizeof(mapped[ch]));
    present[ch] = mapped[ch][0] != '\0' && isPresentLocked(mapped[ch]);
  }
  xSemaphoreGive(g_mutex);

  for (int ch = 0; ch < daq::kTempChannels; ++ch) {
    daq::TempStatus st;
    float c = 0.0f;
    uint8_t rom[8];
    if (mapped[ch][0] == '\0') {
      st = daq::TempStatus::kUnmapped;
    } else if (!present[ch] || !hexToRom(mapped[ch], rom)) {
      st = daq::TempStatus::kMissing;
    } else {
      c = g_dt.getTempC(rom);  // CRC-checked; -127 on failure
      xSemaphoreTake(g_mutex, portMAX_DELAY);
      const ChannelState prev = g_ch[ch];
      xSemaphoreGive(g_mutex);
      if (c <= DEVICE_DISCONNECTED_C + 1.0f || isPowerOnValue(c, prev)) {
        st = daq::TempStatus::kError;
        sys::diag().temp_read_errors++;
      } else {
        st = daq::TempStatus::kOk;
      }
    }
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    g_ch[ch].st = st;
    if (st == daq::TempStatus::kOk) {
      g_ch[ch].c = c;
      g_ch[ch].have_reading = true;
      g_ch[ch].last_ok_ms = millis();
    }
    xSemaphoreGive(g_mutex);
  }
}

void task(void*) {
  g_dt.begin();
  g_dt.setResolution(12);
  g_dt.setWaitForConversion(false);
  loadSavedMapping();
  const ScanResult first = scanBus();
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  applyScanLocked(first);
  xSemaphoreGive(g_mutex);
  uint32_t last_scan = millis();

  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    const bool rescan =
        g_force_rescan || (needsRescanLocked() && millis() - last_scan > cfg::kTempRescanMs);
    g_force_rescan = false;
    xSemaphoreGive(g_mutex);
    if (rescan) {
      const ScanResult r = scanBus();  // bus search without holding the mutex
      xSemaphoreTake(g_mutex, portMAX_DELAY);
      applyScanLocked(r);
      xSemaphoreGive(g_mutex);
      last_scan = millis();
      g_dt.begin();  // refresh library device list after hot-plug
    }

    g_dt.requestTemperatures();
    vTaskDelay(pdMS_TO_TICKS(cfg::kTempConversionMs));
    readChannels();
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(cfg::kTempPeriodMs));
  }
}

}  // namespace

void begin() {
  g_mutex = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(task, "temps", 4096, nullptr, 2, nullptr, 0);
}

void latest(float out_c[daq::kTempChannels], daq::TempStatus out_st[daq::kTempChannels]) {
  const uint32_t now = millis();
  // Called by the acquisition task: never wait long for the temperature task.
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(20)) != pdTRUE) {
    for (int ch = 0; ch < daq::kTempChannels; ++ch) {
      out_c[ch] = 0.0f;
      out_st[ch] = daq::TempStatus::kStale;
    }
    return;
  }
  for (int ch = 0; ch < daq::kTempChannels; ++ch) {
    const ChannelState& s = g_ch[ch];
    out_c[ch] = s.c;
    out_st[ch] = s.st;
    if (s.st == daq::TempStatus::kOk && now - s.last_ok_ms > cfg::kTempStaleMs) {
      out_st[ch] = daq::TempStatus::kStale;
    }
  }
  xSemaphoreGive(g_mutex);
}

BusInfo busInfo() {
  float c[daq::kTempChannels];
  daq::TempStatus st[daq::kTempChannels];
  latest(c, st);
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  BusInfo copy = g_info;
  xSemaphoreGive(g_mutex);
  for (int ch = 0; ch < daq::kTempChannels; ++ch) {
    copy.last_c[ch] = c[ch];
    copy.status[ch] = st[ch];
  }
  return copy;
}

bool setMapping(const char* rom1, const char* rom2) {
  const char* roms[daq::kTempChannels] = {rom1 ? rom1 : "", rom2 ? rom2 : ""};
  for (const char* r : roms) {
    if (r[0] != '\0' && !daq::isValidRomHex(r)) return false;
  }
  if (roms[0][0] != '\0' && strcasecmp(roms[0], roms[1]) == 0) return false;

  Preferences p;
  p.begin("tmap", false);
  p.putString("t1", roms[0]);
  p.putString("t2", roms[1]);
  p.end();

  xSemaphoreTake(g_mutex, portMAX_DELAY);
  for (int ch = 0; ch < daq::kTempChannels; ++ch) {
    strncpy(g_saved[ch], roms[ch], sizeof(g_saved[ch]) - 1);
    g_saved[ch][sizeof(g_saved[ch]) - 1] = '\0';
    for (char* q = g_saved[ch]; *q; ++q) *q = static_cast<char>(toupper(*q));
    g_ch[ch] = ChannelState();
  }
  g_force_rescan = true;  // the bus is only touched by the temperature task
  xSemaphoreGive(g_mutex);
  return true;
}

}  // namespace temps
