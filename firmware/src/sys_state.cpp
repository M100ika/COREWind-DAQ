#include "sys_state.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <sys/time.h>

#include "validation.h"

namespace sys {

namespace {

char g_device_id[32] = "esp32-s3-unknown";
char g_boot_id[24] = "b0-00000000";
uint32_t g_boot_count = 0;
std::atomic<bool> g_clock_synced{false};
std::atomic<int64_t> g_last_sync_ms{-1};
Diag g_diag;

const char* resetReasonString(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_EXT: return "EXTERNAL";
    case ESP_RST_SW: return "SOFTWARE";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INT_WDT";
    case ESP_RST_TASK_WDT: return "TASK_WDT";
    case ESP_RST_WDT: return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    case ESP_RST_SDIO: return "SDIO";
    default: return "UNKNOWN";
  }
}

}  // namespace

void begin() {
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
#ifdef CW_SELFTEST_SIGNALS
  // Self-test data must never be mistaken for measurements: tag the device id.
  snprintf(g_device_id, sizeof(g_device_id), "esp32-s3-%02x%02x%02x-selftest", mac[3], mac[4],
           mac[5]);
#else
  snprintf(g_device_id, sizeof(g_device_id), "esp32-s3-%02x%02x%02x", mac[3], mac[4], mac[5]);
#endif

  Preferences p;
  p.begin("sys", false);
  g_boot_count = p.getUInt("boots", 0) + 1;
  p.putUInt("boots", g_boot_count);
  p.end();

  snprintf(g_boot_id, sizeof(g_boot_id), "b%lu-%08lx", static_cast<unsigned long>(g_boot_count),
           static_cast<unsigned long>(esp_random()));
}

const char* deviceId() { return g_device_id; }
const char* bootId() { return g_boot_id; }
uint32_t bootCount() { return g_boot_count; }
const char* resetReason() { return resetReasonString(esp_reset_reason()); }
uint64_t uptimeUs() { return static_cast<uint64_t>(esp_timer_get_time()); }

bool clockSynced() { return g_clock_synced.load(); }

int64_t wallMs() {
  if (!g_clock_synced.load()) return -1;
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

bool syncClock(int64_t client_ms) {
  if (!daq::isPlausibleWallMs(client_ms)) return false;
  const int64_t now = wallMs();
  if (now >= 0 && llabs(now - client_ms) <= 2000) return true;
  struct timeval tv;
  tv.tv_sec = static_cast<time_t>(client_ms / 1000);
  tv.tv_usec = static_cast<suseconds_t>((client_ms % 1000) * 1000);
  settimeofday(&tv, nullptr);
  g_clock_synced.store(true);
  g_last_sync_ms.store(client_ms);
  log_i("Wall clock set from client: %lld ms", static_cast<long long>(client_ms));
  return true;
}

int64_t lastClockSyncMs() { return g_last_sync_ms.load(); }

uint32_t nextRunCounter() {
  Preferences p;
  p.begin("sys", false);
  const uint32_t n = p.getUInt("runs", 0) + 1;
  p.putUInt("runs", n);
  p.end();
  return n;
}

Diag& diag() { return g_diag; }

void updateMinMax(std::atomic<uint32_t>& min, std::atomic<uint32_t>& max, uint32_t v) {
  uint32_t cur = min.load();
  while (v < cur && !min.compare_exchange_weak(cur, v)) {
  }
  cur = max.load();
  while (v > cur && !max.compare_exchange_weak(cur, v)) {
  }
}

}  // namespace sys
