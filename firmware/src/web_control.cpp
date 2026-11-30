// Control endpoints (all require the operator password) and the session archive.
#include <Arduino.h>
#include <SD.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "calibration_store.h"
#include "csv_format.h"
#include "sd_card.h"
#include "session.h"
#include "session_files.h"
#include "storage.h"
#include "sys_state.h"
#include "temperature.h"
#include "validation.h"
#include "web_common.h"
#include "web_json.h"

namespace web {

namespace {

using JsonHandler = std::function<void(AsyncWebServerRequest*, JsonObject)>;

constexpr size_t kMaxBody = 2048;

// Request body buffer kept in request->_tempObject (the library frees it).
// Own implementation: the library's JSON handler parses an unterminated buffer.
struct Body {
  size_t len;
  bool overflow;
  char data[1];  // kMaxBody bytes allocated
};

void collectBody(AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index,
                 size_t total) {
  if (index == 0 && req->_tempObject == nullptr) {
    Body* b = static_cast<Body*>(malloc(sizeof(Body) + kMaxBody));
    if (b == nullptr) return;
    b->len = 0;
    b->overflow = total > kMaxBody;
    req->_tempObject = b;
  }
  Body* b = static_cast<Body*>(req->_tempObject);
  if (b == nullptr || b->overflow) return;
  if (index + len > kMaxBody || index != b->len) {
    b->overflow = true;
    return;
  }
  memcpy(b->data + index, data, len);
  b->len = index + len;
}

void postJson(AsyncWebServer& server, const char* uri, bool auth, JsonHandler fn) {
  server.on(
      uri, HTTP_POST,
      [auth, fn](AsyncWebServerRequest* req) {
        const Body* b = static_cast<const Body*>(req->_tempObject);
        if (b != nullptr && b->overflow) {
          sendError(req, 413, "too_large", "Слишком большой запрос");
          return;
        }
        if (auth && !requireAuth(req)) return;
        JsonDocument doc;
        if (b == nullptr || deserializeJson(doc, b->data, b->len) != DeserializationError::Ok ||
            !doc.is<JsonObject>()) {
          sendError(req, 400, "bad_json", "Ожидался JSON-объект");
          return;
        }
        fn(req, doc.as<JsonObject>());
      },
      nullptr, collectBody);
}

bool readFinite(JsonObject b, const char* key, double& out) {
  if (!b[key].is<double>() && !b[key].is<long>()) return false;
  out = b[key].as<double>();
  return std::isfinite(out);
}

// Control requests set the clock only while it is unsynced (first contact).
// A running clock is changed only through POST /api/time, which is logged.
void applyClientTime(JsonObject b) {
  if (sys::clockSynced() || !b["client_time_ms"].is<double>()) return;
  if (sys::syncClock(static_cast<int64_t>(b["client_time_ms"].as<double>())) &&
      session::get().active) {
    storage::postEvent(storage::EventKind::kSession, "CLOCK_SYNC", "wall clock set from browser");
  }
}

void handleSessionStart(AsyncWebServerRequest* req, JsonObject b) {
  const int gearbox = b["gearbox"] | 0;
  const int regime = b["regime"] | 0;
  const char* op = b["operator"] | "";
  const char* notes = b["notes"] | "";
  if (!daq::isValidGearbox(gearbox) || !daq::isValidRegime(regime)) {
    sendError(req, 400, "bad_params", "Редуктор 1–4, режим 1–9");
    return;
  }
  if (!daq::isValidFreeText(op, daq::kOperatorMaxLen) ||
      !daq::isValidFreeText(notes, daq::kNotesMaxLen)) {
    sendError(req, 400, "bad_text", "Слишком длинный текст или недопустимые символы");
    return;
  }
  applyClientTime(b);
  const char* reason = "";
  if (!storage::readyForNewSession(&reason)) {
    const bool no_sd = strcmp(reason, "sd_unavailable") == 0;
    sendError(req, 409, reason,
              no_sd ? "SD-карта недоступна: запись невозможна"
                    : "Данные предыдущей сессии ещё сохраняются, повторите через пару секунд");
    return;
  }
  session::Meta m;
  if (!session::start(gearbox, regime, op, notes, &m)) {
    sendError(req, 409, "already_active", "Сессия уже идёт, предыдущая ещё сохраняется на SD, или не удалось сохранить состояние");
    return;
  }
  JsonDocument doc;
  webjson::sessionMeta(doc["session"].to<JsonObject>(), m);
  sendJson(req, 200, doc);
}

void handleSessionStop(AsyncWebServerRequest* req, JsonObject b) {
  applyClientTime(b);
  if (!session::stop()) {
    sendError(req, 409, "not_active", "Нет активной сессии");
    return;
  }
  JsonDocument doc;
  webjson::sessionMeta(doc["session"].to<JsonObject>(), session::get());
  sendJson(req, 200, doc);
}

void handleSessionNote(AsyncWebServerRequest* req, JsonObject b) {
  const char* text = b["text"] | "";
  if (strlen(text) == 0 || !daq::isValidFreeText(text, daq::kNotesMaxLen)) {
    sendError(req, 400, "bad_text", "Пустая или слишком длинная заметка");
    return;
  }
  if (!session::get().active) {
    sendError(req, 409, "not_active", "Нет активной сессии");
    return;
  }
  if (!storage::postEvent(storage::EventKind::kSession, "NOTE", text)) {
    sendError(req, 503, "busy", "Очередь записи переполнена, повторите");
    return;
  }
  JsonDocument doc;
  sendJson(req, 200, doc);
}

bool parseCalibration(JsonObject b, daq::SensorCal& c, const char** err) {
  c.torque_valid = b["torque_valid"] | false;
  if (!readFinite(b, "ppr", c.ppr) || c.ppr <= 0.0 || c.ppr > 10000.0) {
    *err = "PPR должен быть в диапазоне (0; 10000]";
    return false;
  }
  if (!readFinite(b, "k_nm_per_hz", c.k_nm_per_hz)) c.k_nm_per_hz = 0.0;
  if (!readFinite(b, "f0_hz", c.f0_hz)) c.f0_hz = 0.0;
  if (!readFinite(b, "min_hz", c.min_hz)) c.min_hz = 0.0;
  if (!readFinite(b, "max_hz", c.max_hz)) c.max_hz = 0.0;
  if (c.torque_valid) {
    if (c.k_nm_per_hz == 0.0 || std::fabs(c.k_nm_per_hz) > 1000.0) {
      *err = "K должен быть ненулевым, |K| ≤ 1000 Н·м/Гц";
      return false;
    }
    if (c.f0_hz <= 0.0 || c.f0_hz >= 1e6) {
      *err = "f0 должна быть в диапазоне (0; 1 000 000) Гц";
      return false;
    }
  }
  if (c.min_hz < 0.0 || c.max_hz < 0.0 || c.max_hz >= 1e6) {
    *err = "Недопустимый диапазон частот";
    return false;
  }
  const char* note = b["note"] | "";
  if (!daq::isValidFreeText(note, sizeof(c.note) - 1)) {
    *err = "Комментарий слишком длинный";
    return false;
  }
  strncpy(c.note, note, sizeof(c.note) - 1);
  return true;
}

void handleCalibration(AsyncWebServerRequest* req, JsonObject b) {
  const int sensor = b["sensor"] | 0;
  if (sensor != 1 && sensor != 2) {
    sendError(req, 400, "bad_sensor", "Датчик: 1 (ZJ1) или 2 (ZJ2)");
    return;
  }
  daq::SensorCal c;
  const char* err = "";
  if (!parseCalibration(b, c, &err)) {
    sendError(req, 400, "bad_calibration", err);
    return;
  }
  applyClientTime(b);
  if (!daq::formatIsoUtc(sys::wallMs(), c.date, sizeof(c.date)) || c.date[0] == '\0') {
    strncpy(c.date, "unknown (clock not synced)", sizeof(c.date) - 1);
  }
  daq::SensorCal saved;
  if (!calib::save(sensor - 1, c, &saved)) {
    sendError(req, 500, "nvs_error", "Не удалось сохранить калибровку");
    return;
  }
  char text[200];
  snprintf(text, sizeof(text), "sensor=%d valid=%d k=%.9g f0=%.4f min=%.1f max=%.1f ppr=%.3f v=%lu %s",
           sensor, saved.torque_valid, saved.k_nm_per_hz, saved.f0_hz, saved.min_hz, saved.max_hz,
           saved.ppr, static_cast<unsigned long>(saved.version), saved.note);
  const bool logged = storage::postEvent(storage::EventKind::kCalibration, "CAL_SAVE", text);
  JsonDocument doc;
  doc["version"] = saved.version;
  doc["logged_to_sd_queue"] = logged;
  sendJson(req, 200, doc);
}

void handleTempMap(AsyncWebServerRequest* req, JsonObject b) {
  const char* t1 = b["temp_1"] | "";
  const char* t2 = b["temp_2"] | "";
  if (!temps::setMapping(t1, t2)) {
    sendError(req, 400, "bad_rom", "Неверный ROM-адрес или одинаковые адреса");
    return;
  }
  JsonDocument doc;
  sendJson(req, 200, doc);
}

void handleTime(AsyncWebServerRequest* req, JsonObject b) {
  // First sync after boot is open (no RTC); changing a synced clock needs auth.
  const bool was_synced = sys::clockSynced();
  if (was_synced && !requireAuth(req)) return;
  const int64_t before = sys::wallMs();
  const double ms = b["client_time_ms"] | -1.0;
  if (!sys::syncClock(static_cast<int64_t>(ms))) {
    sendError(req, 400, "bad_time", "Недопустимое время клиента");
    return;
  }
  const int64_t step = was_synced ? sys::wallMs() - before : 0;
  if (session::get().active && !was_synced) {
    storage::postEvent(storage::EventKind::kSession, "CLOCK_SYNC", "wall clock set from browser");
  } else if (session::get().active && llabs(step) > 2000) {
    char text[64];
    snprintf(text, sizeof(text), "wall clock stepped by %lld ms", static_cast<long long>(step));
    storage::postEvent(storage::EventKind::kSession, "CLOCK_STEP", text);
  }
  JsonDocument doc;
  doc["clock_synced"] = sys::clockSynced();
  sendJson(req, 200, doc);
}

// "YYYYMMDD-HHMMSS_G1_R3_N0007" -> start time; "_G<g>_R<r>_" -> gearbox/regime.
void describeRunId(JsonObject o, const char* id) {
  int g = 0;
  int r = 0;
  const char* p = strstr(id, "_G");
  if (p != nullptr && sscanf(p, "_G%d_R%d", &g, &r) == 2) {
    o["gearbox"] = g;
    o["regime"] = r;
  }
  const bool timed = strlen(id) > 15 && id[8] == '-' && id[15] == '_';
  if (timed) {
    char iso[24];
    snprintf(iso, sizeof(iso), "%.4s-%.2s-%.2sT%.2s:%.2s:%.2sZ", id, id + 4, id + 6, id + 9,
             id + 11, id + 13);
    o["start_wall_utc"] = webjson::copied(iso);
  } else {
    o["start_wall_utc"] = nullptr;
  }
}

void handleSessionList(AsyncWebServerRequest* req) {
  constexpr int kMaxList = 500;
  if (!sdcard::mounted()) {
    sendError(req, 503, "sd_unavailable", "SD-карта недоступна");
    return;
  }
  std::unique_ptr<sfiles::ListEntry[]> list(new (std::nothrow) sfiles::ListEntry[kMaxList]);
  if (!list) {
    sendError(req, 503, "no_memory", "Недостаточно памяти");
    return;
  }
  if (!sdcard::lock(2000)) {
    sendError(req, 503, "busy", "SD-карта занята, повторите");
    return;
  }
  const int n = sdcard::mounted() ? sfiles::listSessions(sdcard::fatDrive(), list.get(), kMaxList)
                                  : -1;
  sdcard::unlock();
  if (n < 0) {
    sendError(req, 503, "sd_unavailable", "Не удалось прочитать каталог сессий");
    return;
  }
  std::sort(list.get(), list.get() + n, [](const sfiles::ListEntry& a, const sfiles::ListEntry& b) {
    return strcmp(a.run_id, b.run_id) > 0;
  });
  JsonDocument doc;
  JsonArray arr = doc["sessions"].to<JsonArray>();
  for (int i = 0; i < n; ++i) {
    JsonObject o = arr.add<JsonObject>();
    o["run_id"] = webjson::copied(list[i].run_id);
    o["csv_bytes"] = list[i].csv_bytes;
    describeRunId(o, list[i].run_id);
  }
  doc["truncated"] = n == kMaxList;
  doc["active_run"] = webjson::copied(session::get().run_id);
  sendJson(req, 200, doc);
}

// Counts open downloads so the card is not unmounted under an open handle.
class TrackedFileResponse : public AsyncFileResponse {
 public:
  TrackedFileResponse(fs::FS& fs, const String& path, const char* type)
      : AsyncFileResponse(fs, path, type, true) {
    sdcard::downloadOpened();
  }
  ~TrackedFileResponse() override { sdcard::downloadClosed(); }
};

void handleDownload(AsyncWebServerRequest* req) {
  const String run = req->hasParam("run") ? req->getParam("run")->value() : String();
  const String kind = req->hasParam("kind") ? req->getParam("kind")->value() : String("csv");
  sfiles::Kind k = sfiles::Kind::kCsv;
  const char* type = "text/csv; charset=utf-8";
  if (kind == "json") {
    k = sfiles::Kind::kMeta;
    type = "application/json";
  } else if (kind == "events") {
    k = sfiles::Kind::kEvents;
  } else if (kind != "csv") {
    sendError(req, 400, "bad_kind", "kind: csv | json | events");
    return;
  }
  char p[96];
  if (!sfiles::path(run.c_str(), k, p, sizeof(p))) {
    sendError(req, 400, "bad_run", "Недопустимый идентификатор сессии");
    return;
  }
  if (!sdcard::lock(2000)) {
    sendError(req, 503, "busy", "SD-карта занята, повторите");
    return;
  }
  if (!sdcard::mounted()) {
    sdcard::unlock();
    sendError(req, 503, "sd_unavailable", "SD-карта недоступна");
    return;
  }
  if (!SD.exists(p)) {
    sdcard::unlock();
    sendError(req, 404, "not_found", "Файл не найден");
    return;
  }
  // Opened under the lock; the download counter blocks unmounting until done.
  AsyncWebServerResponse* res = new TrackedFileResponse(SD, p, type);
  sdcard::unlock();
  req->send(res);
}

}  // namespace

void registerControlRoutes(AsyncWebServer& server) {
  postJson(server, "/api/session/start", true, handleSessionStart);
  postJson(server, "/api/session/stop", true, handleSessionStop);
  postJson(server, "/api/session/note", true, handleSessionNote);
  postJson(server, "/api/calibration", true, handleCalibration);
  postJson(server, "/api/temps/map", true, handleTempMap);
  postJson(server, "/api/time", false, handleTime);
  // More specific URI first: "/api/sessions" would also match "/api/sessions/...".
  server.on("/api/sessions/download", HTTP_GET, handleDownload);
  server.on("/api/sessions", HTTP_GET, handleSessionList);
}

}  // namespace web
