#include "session.h"

#include <Arduino.h>
#include <Preferences.h>

#include <cstring>

#include "sys_state.h"
#include "validation.h"

namespace session {

namespace {

constexpr uint32_t kMagic = 0x53455331;  // "SES1"

struct Blob {
  uint32_t magic;
  uint16_t size;
  Meta meta;
};

SemaphoreHandle_t g_mutex = nullptr;
Meta g_meta;
bool g_resumed = false;
uint32_t g_gen_counter = 1;  // gen 1 is used by a session restored at boot

bool persist(const Meta& m) {
  Blob b = {};
  b.magic = kMagic;
  b.size = sizeof(Meta);
  b.meta = m;
  Preferences p;
  if (!p.begin("session", false)) return false;
  const size_t n = p.putBytes("cur", &b, sizeof(b));
  p.end();
  return n == sizeof(b);
}

void copyText(char* dst, size_t size, const char* src) {
  strncpy(dst, src ? src : "", size - 1);
  dst[size - 1] = '\0';
}

}  // namespace

void begin() {
  g_mutex = xSemaphoreCreateMutex();
  Preferences p;
  p.begin("session", false);  // RW: creates the namespace on first boot
  Blob b = {};
  const size_t n = p.isKey("cur") ? p.getBytes("cur", &b, sizeof(b)) : 0;
  p.end();
  const bool valid = n == sizeof(b) && b.magic == kMagic && b.size == sizeof(Meta) &&
                     daq::isValidRunId(b.meta.run_id);
  if (valid && (b.meta.active || !b.meta.finalized)) {
    g_meta = b.meta;
    g_meta.gen = 1;
    g_resumed = b.meta.active;
    log_w("Session %s: %s after reboot", g_meta.run_id,
          b.meta.active ? "resuming recording" : "completing interrupted save");
  }
}

Meta get() {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  Meta m = g_meta;
  xSemaphoreGive(g_mutex);
  return m;
}

bool resumedAfterBoot() { return g_resumed; }

bool start(int gearbox, int regime, const char* operator_name, const char* notes, Meta* out) {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  if (g_meta.active || !g_meta.finalized) {  // previous run not yet saved completely
    xSemaphoreGive(g_mutex);
    return false;
  }
  Meta m;
  m.active = true;
  m.finalized = false;
  m.gen = ++g_gen_counter;
  m.gearbox = gearbox;
  m.regime = regime;
  m.run_counter = sys::nextRunCounter();
  m.start_wall_ms = sys::wallMs();
  copyText(m.operator_name, sizeof(m.operator_name), operator_name);
  copyText(m.notes, sizeof(m.notes), notes);
  copyText(m.start_boot_id, sizeof(m.start_boot_id), sys::bootId());
  daq::makeRunId(m.run_id, sizeof(m.run_id), m.start_wall_ms, sys::bootCount(), gearbox, regime,
                 m.run_counter);
  const bool ok = persist(m);
  if (ok) {
    g_meta = m;
    g_resumed = false;
  }
  xSemaphoreGive(g_mutex);
  if (ok && out != nullptr) *out = m;
  return ok;
}

uint32_t activeGen() {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  const uint32_t gen = g_meta.active ? g_meta.gen : 0;
  xSemaphoreGive(g_mutex);
  return gen;
}

void markFinalized(const char* run_id) {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  if (!g_meta.active && !g_meta.finalized && strcmp(g_meta.run_id, run_id) == 0) {
    Meta m = g_meta;
    m.finalized = true;
    if (persist(m)) g_meta = m;
  }
  xSemaphoreGive(g_mutex);
}

bool stop() {
  xSemaphoreTake(g_mutex, portMAX_DELAY);
  if (!g_meta.active) {
    xSemaphoreGive(g_mutex);
    return false;
  }
  Meta m = g_meta;
  m.active = false;
  const bool ok = persist(m);
  if (ok) g_meta = m;
  xSemaphoreGive(g_mutex);
  return ok;
}

}  // namespace session
