#include "web_json.h"

#include <Arduino.h>

#include "app_config.h"
#include "calibration_store.h"
#include "csv_format.h"
#include "display.h"
#include "live_store.h"
#include "net.h"
#include "pulse_counter.h"
#include "sd_card.h"
#include "secrets_loader.h"
#include "storage.h"
#include "sys_state.h"
#include "temperature.h"

namespace webjson {

namespace {

void putIso(JsonObject o, const char* key, int64_t wall_ms) {
  if (wall_ms < 0) {
    o[key] = nullptr;
    return;
  }
  char iso[32];
  daq::formatIsoUtc(wall_ms, iso, sizeof(iso));
  o[key] = copied(iso);
}

void putValue(JsonObject o, const daq::Value& v) {
  if (v.ok()) {
    o["v"] = v.v;
  } else {
    o["v"] = nullptr;
  }
  o["st"] = daq::toString(v.st);
}

void putValuePair(JsonObject parent, const char* key, const daq::Value v[daq::kSensors]) {
  JsonArray a = parent[key].to<JsonArray>();
  for (int s = 0; s < daq::kSensors; ++s) putValue(a.add<JsonObject>(), v[s]);
}

void putNullableFloat(JsonArray a, bool ok, float v) {
  if (ok) {
    a.add(v);
  } else {
    a.add(nullptr);
  }
}

void putRecord(JsonObject r, const daq::RecordEx& rx) {
  const daq::Record& rec = rx.rec;
  r["seq"] = rec.seq;
  r["monotonic_ms"] = rec.monotonic_us / 1000ULL;
  r["window_ms"] = rec.window_us / 1000.0;
  putIso(r, "wall_time_utc", rec.wall_ms);
  r["max_poll_gap_ms"] = rec.max_poll_gap_us / 1000.0;
  JsonObject counts = r["counts"].to<JsonObject>();
  JsonObject freq = r["frequency_hz"].to<JsonObject>();
  JsonObject st = r["status"].to<JsonObject>();
  for (int i = 0; i < daq::kPulseChannels; ++i) {
    counts[daq::pulseChannelName(i)] = rec.counts[i];
    freq[daq::pulseChannelName(i)] = rec.freq_hz[i];
    st[daq::pulseChannelName(i)] = daq::toString(rec.pulse_status[i]);
  }
  JsonObject temp = r["temperature_c"].to<JsonObject>();
  static const char* const kTempNames[daq::kTempChannels] = {"temp_1", "temp_2"};
  for (int i = 0; i < daq::kTempChannels; ++i) {
    if (rec.temp_status[i] == daq::TempStatus::kOk) {
      temp[kTempNames[i]] = rec.temp_c[i];
    } else {
      temp[kTempNames[i]] = nullptr;
    }
    st[kTempNames[i]] = daq::toString(rec.temp_status[i]);
  }
  JsonObject d = r["derived"].to<JsonObject>();
  putValuePair(d, "rpm", rx.der.rpm);
  putValuePair(d, "torque_nm", rx.der.torque_nm);
  putValuePair(d, "power_w", rx.der.power_w);
  putValue(d["efficiency_pct"].to<JsonObject>(), rx.der.efficiency_pct);
  JsonArray cv = r["cal_version"].to<JsonArray>();
  for (int s = 0; s < daq::kSensors; ++s) cv.add(rx.cal_version[s]);
}

void putStorage(JsonObject o) {
  const storage::Status s = storage::status();
  o["sd_mounted"] = s.sd_mounted;
  o["file_open"] = s.file_open;
  o["open_run"] = copied(s.open_run);
  o["pending"] = s.pending;
  o["backlog_capacity"] = s.backlog_capacity;
  o["rows_written"] = s.rows_written;
  o["lost_records"] = s.lost_records;
  o["write_errors"] = s.write_errors;
  o["events_pending"] = s.events_pending;
  o["last_error"] = copied(s.last_error);
}

}  // namespace

void sessionMeta(JsonObject o, const session::Meta& m) {
  o["active"] = m.active;
  o["run_id"] = copied(m.run_id);
  o["gearbox"] = m.gearbox;
  o["regime"] = m.regime;
  o["operator"] = copied(m.operator_name);
  o["notes"] = copied(m.notes);
  putIso(o, "start_wall_utc", m.start_wall_ms);
  o["start_boot_id"] = copied(m.start_boot_id);
  o["resumed_after_reboot"] = m.active && session::resumedAfterBoot();
}

namespace {
#ifdef CW_SELFTEST_SIGNALS
constexpr bool kSelftest = true;
#else
constexpr bool kSelftest = false;
#endif
}  // namespace

void live(JsonObject root) {
  root["schema_version"] = 1;
  root["selftest_signals"] = kSelftest;
  root["device_id"] = sys::deviceId();
  root["boot_id"] = sys::bootId();
  root["uptime_ms"] = sys::uptimeUs() / 1000ULL;
  root["clock_synced"] = sys::clockSynced();
  putIso(root, "server_wall_utc", sys::wallMs());
  daq::RecordEx rx;
  if (live::latest(rx)) {
    JsonObject r = root["record"].to<JsonObject>();
    putRecord(r, rx);
    r["age_ms"] = live::latestAgeMs();
  } else {
    root["record"] = nullptr;
  }
  sessionMeta(root["session"].to<JsonObject>(), session::get());
  putStorage(root["storage"].to<JsonObject>());
  const net::Info n = net::info();
  JsonObject no = root["network"].to<JsonObject>();
  no["ap_clients"] = n.ap_clients;
  no["sta_connected"] = n.sta_connected;
}

void history(JsonObject root, size_t n) {
  JsonArray seq = root["seq"].to<JsonArray>();
  JsonArray t = root["t_ms"].to<JsonArray>();
  JsonArray f[daq::kPulseChannels];
  for (int i = 0; i < daq::kPulseChannels; ++i) {
    f[i] = root["freq_hz"][daq::pulseChannelName(i)].to<JsonArray>();
  }
  JsonArray rpm1 = root["rpm_1"].to<JsonArray>();
  JsonArray rpm2 = root["rpm_2"].to<JsonArray>();
  JsonArray tq1 = root["torque_1_nm"].to<JsonArray>();
  JsonArray tq2 = root["torque_2_nm"].to<JsonArray>();
  JsonArray t1 = root["temp_1_c"].to<JsonArray>();
  JsonArray t2 = root["temp_2_c"].to<JsonArray>();
  JsonArray eff = root["efficiency_pct"].to<JsonArray>();
  const size_t k = live::forEachRecent(n, [&](const daq::RecordEx& rx) {
    const daq::Record& r = rx.rec;
    seq.add(r.seq);
    t.add(r.monotonic_us / 1000ULL);
    for (int i = 0; i < daq::kPulseChannels; ++i) {
      putNullableFloat(f[i], r.pulse_status[i] == daq::PulseStatus::kOk, r.freq_hz[i]);
    }
    putNullableFloat(rpm1, rx.der.rpm[0].ok(), rx.der.rpm[0].v);
    putNullableFloat(rpm2, rx.der.rpm[1].ok(), rx.der.rpm[1].v);
    putNullableFloat(tq1, rx.der.torque_nm[0].ok(), rx.der.torque_nm[0].v);
    putNullableFloat(tq2, rx.der.torque_nm[1].ok(), rx.der.torque_nm[1].v);
    putNullableFloat(t1, r.temp_status[0] == daq::TempStatus::kOk, r.temp_c[0]);
    putNullableFloat(t2, r.temp_status[1] == daq::TempStatus::kOk, r.temp_c[1]);
    putNullableFloat(eff, rx.der.efficiency_pct.ok(), rx.der.efficiency_pct.v);
  });
  root["n"] = k;
  root["boot_id"] = sys::bootId();
}

void calibration(JsonObject root) {
  daq::SensorCal cal[daq::kSensors];
  calib::getAll(cal);
  JsonArray a = root["sensors"].to<JsonArray>();
  for (int s = 0; s < daq::kSensors; ++s) {
    JsonObject c = a.add<JsonObject>();
    c["sensor"] = s + 1;
    c["torque_valid"] = cal[s].torque_valid;
    c["k_nm_per_hz"] = cal[s].k_nm_per_hz;
    c["f0_hz"] = cal[s].f0_hz;
    c["min_hz"] = cal[s].min_hz;
    c["max_hz"] = cal[s].max_hz;
    c["ppr"] = cal[s].ppr;
    c["version"] = cal[s].version;
    c["date"] = copied(cal[s].date);
    c["note"] = copied(cal[s].note);
  }
  const daq::DerivedConfig d = calib::derivedConfig();
  root["efficiency_input_sensor"] = d.input_sensor + 1;
  root["min_input_power_w"] = d.min_input_power_w;
  root["max_efficiency_pct"] = d.max_efficiency_pct;
}

void temps(JsonObject root) {
  const temps::BusInfo b = temps::busInfo();
  JsonArray roms = root["found"].to<JsonArray>();
  for (int i = 0; i < b.found; ++i) roms.add(copied(b.roms[i]));
  JsonArray ch = root["channels"].to<JsonArray>();
  for (int i = 0; i < daq::kTempChannels; ++i) {
    JsonObject c = ch.add<JsonObject>();
    c["channel"] = i + 1;
    c["rom"] = copied(b.mapped[i]);
    c["status"] = daq::toString(b.status[i]);
    if (b.status[i] == daq::TempStatus::kOk) {
      c["temp_c"] = b.last_c[i];
    } else {
      c["temp_c"] = nullptr;
    }
  }
  root["auto_mapped"] = b.auto_mapped;
  root["scans"] = b.scans;
  root["read_errors"] = sys::diag().temp_read_errors.load();
}

void health(JsonObject root) {
  const uint32_t age = live::latestAgeMs();
  const bool acq_ok = age < 3000;
  root["ok"] = acq_ok;
  root["device_id"] = sys::deviceId();
  root["boot_id"] = sys::bootId();
  root["firmware"] = CW_FW_VERSION;
  root["uptime_s"] = sys::uptimeUs() / 1000000ULL;
  root["acquisition_age_ms"] = age == UINT32_MAX ? -1 : static_cast<int32_t>(age);
  root["sd_mounted"] = sdcard::mounted();
  root["session_active"] = session::get().active;
}

void status(JsonObject root) {
  JsonObject dev = root["device"].to<JsonObject>();
  dev["device_id"] = sys::deviceId();
  dev["boot_id"] = sys::bootId();
  dev["boot_count"] = sys::bootCount();
  dev["firmware"] = CW_FW_VERSION;
  dev["reset_reason"] = sys::resetReason();
  dev["uptime_s"] = sys::uptimeUs() / 1000000ULL;
  dev["insecure_default_secrets"] = CW_SECRETS_ARE_DEFAULT == 1;
  dev["selftest_signals"] = kSelftest;

  JsonObject mem = root["memory"].to<JsonObject>();
  mem["heap_free"] = ESP.getFreeHeap();
  mem["heap_min_free"] = ESP.getMinFreeHeap();
  mem["psram_size"] = ESP.getPsramSize();
  mem["psram_free"] = ESP.getFreePsram();

  sys::Diag& d = sys::diag();
  JsonObject acq = root["acquisition"].to<JsonObject>();
  acq["records"] = d.records_produced.load();
  acq["queue_drops"] = d.queue_drops.load();
  const uint32_t wmin = d.window_min_us.load();
  acq["window_min_ms"] = wmin == UINT32_MAX ? 0.0 : wmin / 1000.0;
  acq["window_max_ms"] = d.window_max_us.load() / 1000.0;
  acq["max_poll_gap_ms"] = d.max_poll_gap_us.load() / 1000.0;
  acq["counter_gap_windows"] = d.counter_gap_windows.load();
  const uint32_t age = live::latestAgeMs();
  acq["last_record_age_ms"] = age == UINT32_MAX ? -1 : static_cast<int32_t>(age);
  acq["poll_period_ms"] = cfg::kPollPeriodMs;
  acq["nominal_window_ms"] = cfg::kPollPeriodMs * cfg::kPollsPerRecord;
  JsonObject pins = acq["pins"].to<JsonObject>();
  for (int i = 0; i < daq::kPulseChannels; ++i) pins[daq::pulseChannelName(i)] = cfg::kPinPulse[i];
  uint8_t lvl[daq::kPulseChannels];
  pulse::levels(lvl);
  JsonObject lv = acq["pin_level"].to<JsonObject>();
  for (int i = 0; i < daq::kPulseChannels; ++i) lv[daq::pulseChannelName(i)] = lvl[i];
  JsonObject bands = acq["bands_hz"].to<JsonObject>();
  JsonArray tb = bands["torque"].to<JsonArray>();
  tb.add(cfg::kTorqueBand.min_hz);
  tb.add(cfg::kTorqueBand.max_hz);
  JsonArray sb = bands["speed"].to<JsonArray>();
  sb.add(cfg::kSpeedBand.min_hz);
  sb.add(cfg::kSpeedBand.max_hz);
  daq::RecordEx rx;
  if (live::latest(rx)) putRecord(acq["latest"].to<JsonObject>(), rx);

  temps(root["temperature"].to<JsonObject>());

  JsonObject st = root["storage"].to<JsonObject>();
  putStorage(st);
  const sdcard::Info si = sdcard::info();
  st["card_type"] = sdcard::cardTypeName(si.card_type);
  st["card_mb"] = static_cast<uint32_t>(si.card_bytes >> 20);
  st["fs_total_mb"] = static_cast<uint32_t>(si.total_bytes >> 20);
  st["fs_used_mb"] = static_cast<uint32_t>(si.used_bytes >> 20);
  st["sd_mounts"] = d.sd_mounts.load();

  const net::Info n = net::info();
  JsonObject no = root["network"].to<JsonObject>();
  no["ap_up"] = n.ap_up;
  no["ap_ssid"] = copied(n.ap_ssid);
  no["ap_ip"] = copied(n.ap_ip);
  no["ap_clients"] = n.ap_clients;
  no["sta_enabled"] = n.sta_enabled;
  no["sta_ssid"] = copied(n.sta_ssid);
  no["sta_connected"] = n.sta_connected;
  no["sta_ip"] = copied(n.sta_ip);
  no["rssi_dbm"] = n.rssi;
  no["sta_reconnects"] = n.sta_reconnects;

  const display::Info di = display::info();
  JsonObject dp = root["display"].to<JsonObject>();
  dp["type"] = di.type;
  dp["i2c_address"] = di.address;

  JsonObject clk = root["clock"].to<JsonObject>();
  clk["synced"] = sys::clockSynced();
  putIso(clk, "now_utc", sys::wallMs());
  putIso(clk, "last_sync_client_utc", sys::lastClockSyncMs());

  sessionMeta(root["session"].to<JsonObject>(), session::get());
  root["auth_failures"] = d.auth_failures.load();
}

}  // namespace webjson
