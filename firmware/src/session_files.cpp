#include "session_files.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ff.h>
#include <unistd.h>

#include <cstring>
#include <memory>

#include "calibration_store.h"
#include "csv_format.h"
#include "sd_card.h"
#include "sys_state.h"
#include "validation.h"

namespace sfiles {

namespace {

constexpr size_t kMaxMetaBytes = 8192;

// RFC 4180 quoting for free text.
void csvQuote(const char* in, char* out, size_t size) {
  size_t j = 0;
  if (size < 3) {
    if (size) out[0] = '\0';
    return;
  }
  out[j++] = '"';
  for (const char* p = in ? in : ""; *p && j + 3 < size; ++p) {
    if (*p == '"') out[j++] = '"';
    out[j++] = *p;
  }
  out[j++] = '"';
  out[j] = '\0';
}

void putIso(JsonObject obj, const char* key, int64_t wall_ms) {
  if (wall_ms < 0) {
    obj[key] = nullptr;
    return;
  }
  char iso[32];
  daq::formatIsoUtc(wall_ms, iso, sizeof(iso));
  obj[key] = JsonString(iso, JsonString::Copied);
}

void fillStartMeta(JsonObject root, const session::Meta& m, const char* cal_key) {
  root["schema_version"] = 1;
  root["csv_schema_version"] = daq::kCsvSchemaVersion;
  root["run_id"] = JsonString(m.run_id, JsonString::Copied);
  root["device_id"] = JsonString(sys::deviceId(), JsonString::Copied);
  root["firmware"] = CW_FW_VERSION;
  root["gearbox"] = m.gearbox;
  root["regime"] = m.regime;
  root["operator"] = JsonString(m.operator_name, JsonString::Copied);
  root["notes"] = JsonString(m.notes, JsonString::Copied);
  putIso(root, "start_wall_utc", m.start_wall_ms);
  root["start_boot_id"] = JsonString(m.start_boot_id, JsonString::Copied);
  root["clock_source"] = "operator browser (no RTC)";
  root["stopped"] = false;

  daq::SensorCal cal[daq::kSensors];
  calib::getAll(cal);
  JsonArray cals = root[cal_key].to<JsonArray>();
  for (int s = 0; s < daq::kSensors; ++s) {
    JsonObject c = cals.add<JsonObject>();
    c["sensor"] = s + 1;
    c["torque_valid"] = cal[s].torque_valid;
    c["k_nm_per_hz"] = cal[s].k_nm_per_hz;
    c["f0_hz"] = cal[s].f0_hz;
    c["min_hz"] = cal[s].min_hz;
    c["max_hz"] = cal[s].max_hz;
    c["ppr"] = cal[s].ppr;
    c["version"] = cal[s].version;
    c["date"] = JsonString(cal[s].date, JsonString::Copied);
    c["note"] = JsonString(cal[s].note, JsonString::Copied);
  }
  const daq::DerivedConfig dc = calib::derivedConfig();
  root["efficiency_input_sensor"] = dc.input_sensor + 1;
  root["min_input_power_w"] = dc.min_input_power_w;
}

FILE* openRel(const char* rel, const char* mode) {
  char full[128];
  if (!sdcard::vfsPath(rel, full, sizeof(full))) return nullptr;
  return fopen(full, mode);
}

// Write to <rel>.tmp, then replace <rel>. A crash leaves either file intact.
bool writeAtomic(const char* rel, const String& body) {
  char full[128];
  char tmp[136];
  if (!sdcard::vfsPath(rel, full, sizeof(full))) return false;
  snprintf(tmp, sizeof(tmp), "%s.tmp", full);
  FILE* f = fopen(tmp, "w");
  if (f == nullptr) return false;
  const bool ok = writeDurable(f, body.c_str(), body.length());
  if (fclose(f) != 0 || !ok) return false;
  unlink(full);  // FAT rename does not overwrite
  return rename(tmp, full) == 0;
}

// Restores <rel> from <rel>.tmp if a crash happened between unlink and rename.
void recoverTmp(const char* rel) {
  char full[128];
  char tmp[136];
  if (!sdcard::vfsPath(rel, full, sizeof(full))) return;
  snprintf(tmp, sizeof(tmp), "%s.tmp", full);
  if (access(full, F_OK) != 0 && access(tmp, F_OK) == 0) rename(tmp, full);
}

}  // namespace

bool path(const char* run_id, Kind kind, char* out, size_t size) {
  if (!daq::isValidRunId(run_id)) return false;
  const char* ext = kind == Kind::kCsv ? ".csv" : kind == Kind::kMeta ? ".json" : ".events.csv";
  const int n = snprintf(out, size, "%s/%s%s", kSessionsDir, run_id, ext);
  return n > 0 && static_cast<size_t>(n) < size;
}

bool writeDurable(FILE* f, const char* data, size_t len) {
  if (f == nullptr) return false;
  if (len > 0 && fwrite(data, 1, len, f) != len) return false;
  if (fflush(f) != 0) return false;
  return fsync(fileno(f)) == 0;
}

bool writeStartMeta(const session::Meta& m) {
  char rel[96];
  if (!path(m.run_id, Kind::kMeta, rel, sizeof(rel))) return false;
  JsonDocument doc;
  fillStartMeta(doc.to<JsonObject>(), m, "calibration_at_start");
  String body;
  serializeJsonPretty(doc, body);
  return writeAtomic(rel, body);
}

bool finalizeMeta(const session::Meta& m, const StopInfo& stop) {
  char rel[96];
  if (!path(m.run_id, Kind::kMeta, rel, sizeof(rel))) return false;
  recoverTmp(rel);
  JsonDocument doc;
  bool loaded = false;
  if (FILE* f = openRel(rel, "r")) {
    std::unique_ptr<char[]> buf(new (std::nothrow) char[kMaxMetaBytes]);
    if (buf) {
      const size_t n = fread(buf.get(), 1, kMaxMetaBytes, f);
      loaded = n > 0 && n < kMaxMetaBytes && deserializeJson(doc, buf.get(), n) == DeserializationError::Ok;
    }
    fclose(f);
  }
  JsonObject root = doc.as<JsonObject>();
  if (!loaded || root.isNull()) {
    // Start metadata never reached the card: rebuild, and say so.
    doc.clear();
    root = doc.to<JsonObject>();
    fillStartMeta(root, m, "calibration_at_stop");
    root["metadata_rebuilt_at_stop"] = true;
  }
  root["stopped"] = true;
  putIso(root, "stop_wall_utc", stop.wall_ms);
  root["stop_boot_id"] = JsonString(stop.boot_id, JsonString::Copied);
  root["stop_last_seq"] = stop.last_seq;
  root["stop_completed_after_reboot"] = stop.recovered;
  String body;
  serializeJsonPretty(doc, body);
  return writeAtomic(rel, body);
}

bool appendEvent(const char* rel_path, int64_t wall_ms, uint64_t mono_ms, const char* boot_id,
                 uint32_t seq, const char* type, const char* text) {
  FILE* f = openCsvForAppend(rel_path, kEventsHeader);
  if (f == nullptr) return false;
  char iso[32];
  daq::formatIsoUtc(wall_ms, iso, sizeof(iso));
  char quoted[440];
  csvQuote(text, quoted, sizeof(quoted));
  char line[560];
  const int n = snprintf(line, sizeof(line), "%s,%llu,%s,%lu,%s,%s\n", iso,
                         static_cast<unsigned long long>(mono_ms), boot_id,
                         static_cast<unsigned long>(seq), type, quoted);
  const bool ok = n > 0 && static_cast<size_t>(n) < sizeof(line) && writeDurable(f, line, n);
  return fclose(f) == 0 && ok;
}

FILE* openCsvForAppend(const char* rel_path, const char* header) {
  long size = 0;
  bool needs_newline = false;
  if (FILE* r = openRel(rel_path, "r")) {
    if (fseek(r, 0, SEEK_END) == 0) size = ftell(r);
    if (size > 0 && fseek(r, -1, SEEK_END) == 0) needs_newline = fgetc(r) != '\n';
    fclose(r);
  }
  FILE* f = openRel(rel_path, "a");
  if (f == nullptr) return nullptr;
  bool ok = true;
  if (needs_newline) ok = writeDurable(f, "\n", 1);
  if (ok && size <= 0) ok = writeDurable(f, header, strlen(header));
  if (!ok) {
    fclose(f);
    return nullptr;
  }
  return f;
}

bool lastRowSummary(const char* rel_csv, char* out, size_t size) {
  FILE* f = openRel(rel_csv, "r");
  if (f == nullptr) return false;
  char buf[1100];
  long end = 0;
  if (fseek(f, 0, SEEK_END) == 0) end = ftell(f);
  const long start = end > static_cast<long>(sizeof(buf) - 1) ? end - (sizeof(buf) - 1) : 0;
  size_t n = 0;
  if (fseek(f, start, SEEK_SET) == 0) n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = '\0';
  // Last complete line: text between the last two '\n'.
  char* last_nl = strrchr(buf, '\n');
  if (last_nl == nullptr) return false;
  *last_nl = '\0';
  char* line = strrchr(buf, '\n');
  line = line ? line + 1 : (start == 0 ? buf : nullptr);
  if (line == nullptr || strncmp(line, "run_id,", 7) == 0) return false;
  const char* field[6] = {};
  int k = 0;
  field[k++] = line;
  for (char* p = line; *p && k < 6; ++p) {
    if (*p == ',') {
      *p = '\0';
      field[k++] = p + 1;
    }
  }
  if (k < 6) return false;
  snprintf(out, size, "last saved row: boot_id=%s seq=%s wall_time_utc=%s", field[2], field[3],
           field[5][0] ? field[5] : "unknown");
  return true;
}

int listSessions(int fat_drive, ListEntry* out, int max) {
  if (fat_drive < 0) return -1;
  char dir[24];
  snprintf(dir, sizeof(dir), "%d:%s", fat_drive, kSessionsDir);
  FF_DIR d;
  if (f_opendir(&d, dir) != FR_OK) return -1;
  FILINFO fi;
  int n = 0;
  while (n < max && f_readdir(&d, &fi) == FR_OK && fi.fname[0] != '\0') {
    if (fi.fattrib & AM_DIR) continue;
    const size_t len = strlen(fi.fname);
    if (len < 5 || strcmp(fi.fname + len - 4, ".csv") != 0) continue;
    if (len >= 11 && strcmp(fi.fname + len - 11, ".events.csv") == 0) continue;
    if (len - 4 >= sizeof(out[n].run_id)) continue;
    memcpy(out[n].run_id, fi.fname, len - 4);
    out[n].run_id[len - 4] = '\0';
    if (!daq::isValidRunId(out[n].run_id)) continue;
    out[n].csv_bytes = static_cast<uint32_t>(fi.fsize);
    ++n;
  }
  f_closedir(&d);
  return n;
}

}  // namespace sfiles
