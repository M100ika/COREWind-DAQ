#include "storage.h"

#include <Arduino.h>
#include <esp_task_wdt.h>

#include <cstdio>
#include <cstring>

#include "app_config.h"
#include "backlog.h"
#include "csv_format.h"
#include "sd_card.h"
#include "session.h"
#include "session_files.h"
#include "sys_state.h"
#include "validation.h"

namespace storage {

namespace {

struct Event {
  EventKind kind;
  char type[16];
  char text[200];
  int64_t wall_ms;
  uint64_t mono_ms;
  char run_id[48];
};

enum class Origin { kStart, kResume, kRecover };

struct RunContext {
  bool active = false;        // a run is being persisted (or waits for the card)
  bool opened = false;        // files created and START/RESUME/RECOVER logged
  bool stop_pending = false;  // session stopped; finalize once everything is written
  Origin origin = Origin::kStart;
  uint32_t gen = 0;           // records tagged with this gen belong to the run
  session::Meta meta;
  FILE* csv = nullptr;
  uint32_t last_seq = 0;
};

QueueHandle_t g_rec_q = nullptr;
QueueHandle_t g_evt_q = nullptr;
SemaphoreHandle_t g_status_mutex = nullptr;
Status g_status;
Backlog g_backlog;
RunContext g_run;

uint32_t g_lost_pending = 0;  // backlog overflow, not yet logged
uint32_t g_lost_first = 0;
uint32_t g_lost_last = 0;
uint32_t g_queue_drops_seen = 0;
uint32_t g_queue_drops_pending = 0;
uint32_t g_rows_written = 0;
uint32_t g_next_mount_ms = 0;
uint32_t g_next_probe_ms = 0;
char g_last_error[64] = "";

char g_line[1024];
char g_buf[16384];  // one batch (kSdWriteBatch rows) is written in a single call

void setError(const char* msg) {
  strncpy(g_last_error, msg, sizeof(g_last_error) - 1);
  log_w("storage: %s", msg);
}

void closeCsv() {
  if (g_run.csv != nullptr) {
    fclose(g_run.csv);
    g_run.csv = nullptr;
  }
}

void failCard(const char* why) {
  setError(why);
  sys::diag().sd_write_errors++;
  closeCsv();
  sdcard::markFailed();  // unmounts once no download holds a file handle
  g_next_mount_ms = millis() + cfg::kSdRetryMs;
}

void handleRecord(const daq::RecordEx& rx) {
  if (!g_run.active || rx.session_gen == 0 || rx.session_gen != g_run.gen) return;
  uint32_t dropped = 0;
  if (g_backlog.push(rx, &dropped)) {
    sys::diag().lost_records++;
    if (g_lost_pending == 0) g_lost_first = dropped;
    g_lost_last = dropped;
    g_lost_pending++;
  }
}

void trackQueueDrops() {
  const uint32_t drops = sys::diag().queue_drops.load();
  if (drops != g_queue_drops_seen) {
    if (g_run.active && !g_run.stop_pending) g_queue_drops_pending += drops - g_queue_drops_seen;
    g_queue_drops_seen = drops;
  }
}

void syncSession(const session::Meta& m) {
  if (!g_run.active) {
    const bool unfinished = !m.active && !m.finalized && daq::isValidRunId(m.run_id);
    if (!m.active && !unfinished) return;
    g_run = RunContext();
    g_run.active = true;
    g_run.meta = m;
    g_run.gen = m.gen;
    if (unfinished) {
      g_run.origin = Origin::kRecover;  // stopped, but the save was cut by a reboot
      g_run.stop_pending = true;
    } else if (session::resumedAfterBoot() && strcmp(m.start_boot_id, sys::bootId()) != 0) {
      g_run.origin = Origin::kResume;
    }
    return;
  }
  if (!m.active || m.gen != g_run.gen) g_run.stop_pending = true;
}

void maintainCard() {
  const uint32_t now = millis();
  if (sdcard::unmountPending()) {
    sdcard::completeUnmount();
    return;
  }
  if (!sdcard::mounted()) {
    if (static_cast<int32_t>(now - g_next_mount_ms) >= 0) {
      if (!sdcard::mount()) setError("SD card not available");
      g_next_mount_ms = now + cfg::kSdRetryMs;
    }
    return;
  }
  if (g_run.csv == nullptr && static_cast<int32_t>(now - g_next_probe_ms) >= 0) {
    g_next_probe_ms = now + cfg::kSdProbeMs;
    if (!sdcard::probe()) failCard("SD probe failed (card removed?)");
  }
}

bool logRunEvent(const char* type, const char* text, uint32_t seq) {
  char p[96];
  if (!sfiles::path(g_run.meta.run_id, sfiles::Kind::kEvents, p, sizeof(p))) return false;
  return sfiles::appendEvent(p, sys::wallMs(), sys::uptimeUs() / 1000, sys::bootId(), seq, type,
                             text);
}

bool logOpenEvent(const char* csv_path) {
  char text[256];
  char last[120] = "no data rows on card";
  if (g_run.origin == Origin::kStart) {
    snprintf(text, sizeof(text), "gearbox=%d regime=%d operator=%s", g_run.meta.gearbox,
             g_run.meta.regime, g_run.meta.operator_name);
    return logRunEvent("START", text, 0);
  }
  sfiles::lastRowSummary(csv_path, last, sizeof(last));
  if (g_run.origin == Origin::kResume) {
    snprintf(text, sizeof(text), "recording resumed after reboot; records held in RAM at reset "
             "are lost; %s", last);
    return logRunEvent("RESUME", text, 0);
  }
  snprintf(text, sizeof(text), "session was stopped but its save was interrupted by a reboot; "
           "records held in RAM are lost; %s", last);
  return logRunEvent("RECOVER", text, 0);
}

bool openRun() {
  char csv_path[96];
  char meta_path[96];
  if (!sfiles::path(g_run.meta.run_id, sfiles::Kind::kCsv, csv_path, sizeof(csv_path)) ||
      !sfiles::path(g_run.meta.run_id, sfiles::Kind::kMeta, meta_path, sizeof(meta_path))) {
    setError("invalid run id");
    g_run = RunContext();
    return false;
  }
  if (!g_run.opened) {
    if (g_run.origin == Origin::kStart && !sfiles::writeStartMeta(g_run.meta)) {
      failCard("meta write failed");
      return false;
    }
    if (!logOpenEvent(csv_path)) {
      failCard("events write failed");
      return false;
    }
    g_run.opened = true;
  }
  if (g_run.csv == nullptr) {
    g_run.csv = sfiles::openCsvForAppend(csv_path, daq::csvHeader());
    if (g_run.csv == nullptr) {
      failCard("CSV open failed");
      return false;
    }
  }
  return true;
}

void reportLosses() {
  if (!g_run.opened) return;
  char text[120];
  if (g_lost_pending > 0) {
    snprintf(text, sizeof(text), "count=%lu first_seq=%lu last_seq=%lu reason=backlog_full",
             static_cast<unsigned long>(g_lost_pending), static_cast<unsigned long>(g_lost_first),
             static_cast<unsigned long>(g_lost_last));
    if (logRunEvent("LOST_RECORDS", text, g_lost_last)) g_lost_pending = 0;
  }
  if (g_queue_drops_pending > 0) {
    snprintf(text, sizeof(text), "count=%lu reason=queue_full (gaps visible in seq)",
             static_cast<unsigned long>(g_queue_drops_pending));
    if (logRunEvent("LOST_RECORDS", text, g_run.last_seq)) g_queue_drops_pending = 0;
  }
}

void writeBacklog() {
  if (g_backlog.empty() || g_run.csv == nullptr) return;
  const daq::RowContext ctx{g_run.meta.run_id, sys::deviceId(), sys::bootId()};
  size_t n = 0;
  size_t len = 0;
  while (n < g_backlog.size() && n < static_cast<size_t>(cfg::kSdWriteBatch)) {
    const size_t l = daq::formatCsvRow(g_line, sizeof(g_line), ctx, g_backlog.at(n));
    if (l == 0) {  // cannot happen with a 1 KB line buffer; report, never silent
      setError("CSV row formatting overflow");
      sys::diag().lost_records++;
      ++n;
      continue;
    }
    if (len + l > sizeof(g_buf)) break;
    memcpy(g_buf + len, g_line, l);
    len += l;
    ++n;
  }
  // Records leave the backlog only after fwrite + fflush + fsync succeeded.
  // A failure may leave part of the batch on the card; the retry then repeats
  // those rows (duplicates are identified by boot_id + seq).
  if (!sfiles::writeDurable(g_run.csv, g_buf, len)) {
    failCard("CSV write/fsync failed");
    return;
  }
  g_run.last_seq = g_backlog.at(n - 1).rec.seq;
  g_backlog.popFront(n);
  g_rows_written += n;
}

void writeEvents() {
  Event e;
  while (xQueuePeek(g_evt_q, &e, 0) == pdTRUE) {
    bool ok = true;
    if (e.kind == EventKind::kCalibration) {
      ok = sfiles::appendEvent(sfiles::kCalibrationLog, e.wall_ms, e.mono_ms, sys::bootId(), 0,
                               e.type, e.text);
    } else if (g_run.opened && strcmp(e.run_id, g_run.meta.run_id) == 0) {
      char p[96];
      ok = sfiles::path(e.run_id, sfiles::Kind::kEvents, p, sizeof(p)) &&
           sfiles::appendEvent(p, e.wall_ms, e.mono_ms, sys::bootId(), g_run.last_seq, e.type,
                               e.text);
    } else if (g_run.active && strcmp(e.run_id, g_run.meta.run_id) == 0) {
      return;  // run files not opened yet; keep the event
    } else {
      log_w("Dropping event %s for inactive run %s", e.type, e.run_id);
    }
    if (!ok) {
      failCard("event write failed");
      return;
    }
    xQueueReceive(g_evt_q, &e, 0);
  }
}

void finalizeIfStopped() {
  if (!g_run.stop_pending || !g_run.opened || !g_backlog.empty()) return;
  // Records of this run may still sit in the queue; notes must be written first.
  if (uxQueueMessagesWaiting(g_rec_q) > 0 || uxQueueMessagesWaiting(g_evt_q) > 0) return;
  if (g_lost_pending > 0 || g_queue_drops_pending > 0) return;
  closeCsv();
  sfiles::StopInfo stop;
  stop.wall_ms = sys::wallMs();
  strncpy(stop.boot_id, sys::bootId(), sizeof(stop.boot_id) - 1);
  stop.last_seq = g_run.last_seq;
  stop.recovered = g_run.origin == Origin::kRecover;
  if (!logRunEvent("STOP", stop.recovered ? "completed after reboot" : "", g_run.last_seq) ||
      !sfiles::finalizeMeta(g_run.meta, stop)) {
    failCard("stop write failed");
    return;
  }
  session::markFinalized(g_run.meta.run_id);
  log_i("Session %s closed", g_run.meta.run_id);
  g_run = RunContext();
  sdcard::refreshInfo();
}

void publishStatus() {
  Status s;
  s.sd_mounted = sdcard::mounted();
  s.file_open = g_run.csv != nullptr;
  if (g_run.active) strncpy(s.open_run, g_run.meta.run_id, sizeof(s.open_run) - 1);
  s.pending = g_backlog.size();
  s.backlog_capacity = g_backlog.capacity();
  s.rows_written = g_rows_written;
  s.lost_records = sys::diag().lost_records.load();
  s.write_errors = sys::diag().sd_write_errors.load();
  s.events_pending = uxQueueMessagesWaiting(g_evt_q);
  strncpy(s.last_error, g_last_error, sizeof(s.last_error) - 1);
  xSemaphoreTake(g_status_mutex, portMAX_DELAY);
  g_status = s;
  xSemaphoreGive(g_status_mutex);
}

void task(void*) {
  esp_task_wdt_add(nullptr);
  daq::RecordEx rx;
  for (;;) {
    esp_task_wdt_reset();
    syncSession(session::get());
    if (xQueueReceive(g_rec_q, &rx, pdMS_TO_TICKS(200)) == pdTRUE) {
      do {
        handleRecord(rx);
      } while (xQueueReceive(g_rec_q, &rx, 0) == pdTRUE);
    }
    syncSession(session::get());
    trackQueueDrops();

    if (sdcard::lock(1000)) {
      maintainCard();
      if (sdcard::mounted() && g_run.active && openRun()) {
        reportLosses();
        writeBacklog();
      }
      if (sdcard::mounted()) writeEvents();
      if (sdcard::mounted()) finalizeIfStopped();
      sdcard::unlock();
    }
    publishStatus();
  }
}

}  // namespace

void begin() {
  g_status_mutex = xSemaphoreCreateMutex();
  g_rec_q = xQueueCreate(64, sizeof(daq::RecordEx));
  g_evt_q = xQueueCreate(16, sizeof(Event));
  if (!g_backlog.allocate(cfg::kBacklogCapacity)) log_e("Backlog allocation failed");
  sdcard::begin();
  xTaskCreatePinnedToCore(task, "storage", 8192, nullptr, 3, nullptr, 1);
}

QueueHandle_t recordQueue() { return g_rec_q; }

Status status() {
  xSemaphoreTake(g_status_mutex, portMAX_DELAY);
  Status s = g_status;
  xSemaphoreGive(g_status_mutex);
  return s;
}

bool readyForNewSession(const char** reason) {
  const Status s = status();
  if (!s.sd_mounted) {
    *reason = "sd_unavailable";
    return false;
  }
  if (s.open_run[0] != '\0' || s.pending > 0) {
    *reason = "previous_session_not_flushed";
    return false;
  }
  return true;
}

bool postEvent(EventKind kind, const char* type, const char* text) {
  Event e = {};
  e.kind = kind;
  strncpy(e.type, type, sizeof(e.type) - 1);
  strncpy(e.text, text ? text : "", sizeof(e.text) - 1);
  e.wall_ms = sys::wallMs();
  e.mono_ms = sys::uptimeUs() / 1000;
  const session::Meta m = session::get();
  strncpy(e.run_id, m.run_id, sizeof(e.run_id) - 1);
  return xQueueSend(g_evt_q, &e, 0) == pdTRUE;
}

}  // namespace storage
