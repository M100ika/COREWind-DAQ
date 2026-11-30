#include "live_store.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include "app_config.h"

namespace live {

namespace {

SemaphoreHandle_t g_mutex = nullptr;
daq::RecordEx* g_ring = nullptr;
size_t g_cap = 0;
size_t g_head = 0;  // next write position
size_t g_count = 0;
uint32_t g_last_push_ms = 0;
bool g_have = false;

}  // namespace

void begin() {
  g_mutex = xSemaphoreCreateMutex();
  g_ring = static_cast<daq::RecordEx*>(
      heap_caps_calloc(cfg::kHistoryCapacity, sizeof(daq::RecordEx), MALLOC_CAP_SPIRAM));
  g_cap = g_ring ? cfg::kHistoryCapacity : 0;
  if (!g_ring) log_e("History ring allocation failed (PSRAM?)");
}

void push(const daq::RecordEx& rx) {
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) != pdTRUE) return;
  if (g_cap > 0) {
    g_ring[g_head] = rx;
    g_head = (g_head + 1) % g_cap;
    if (g_count < g_cap) g_count++;
  }
  g_last_push_ms = millis();
  g_have = true;
  xSemaphoreGive(g_mutex);
}

bool latest(daq::RecordEx& out) {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  const bool have = g_have && g_count > 0;
  if (have) out = g_ring[(g_head + g_cap - 1) % g_cap];
  xSemaphoreGive(g_mutex);
  return have;
}

uint32_t latestAgeMs() {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  const uint32_t age = g_have ? millis() - g_last_push_ms : UINT32_MAX;
  xSemaphoreGive(g_mutex);
  return age;
}

size_t forEachRecent(size_t n, const std::function<void(const daq::RecordEx&)>& visit) {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  const size_t k = n < g_count ? n : g_count;
  const size_t first = (g_head + g_cap - k) % (g_cap ? g_cap : 1);
  for (size_t i = 0; i < k; ++i) visit(g_ring[(first + i) % g_cap]);
  xSemaphoreGive(g_mutex);
  return k;
}

}  // namespace live
