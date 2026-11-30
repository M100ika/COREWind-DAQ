#include "csv_format.h"

#include <cstdarg>
#include <cstdio>

namespace daq {

namespace {

// Bounded appender: once an append fails, the writer stays failed.
class Writer {
 public:
  Writer(char* buf, size_t size) : buf_(buf), size_(size) {
    if (size_ > 0) buf_[0] = '\0';
  }

  void add(const char* fmt, ...) {
    if (failed_) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf_ + len_, size_ - len_, fmt, ap);
    va_end(ap);
    if (n < 0 || static_cast<size_t>(n) >= size_ - len_) {
      failed_ = true;
      return;
    }
    len_ += static_cast<size_t>(n);
  }

  void value(const Value& v, const char* fmt) {
    if (v.ok()) {
      add(fmt, static_cast<double>(v.v));
    } else {
      add(",");
    }
  }

  size_t result() const { return failed_ ? 0 : len_; }

 private:
  char* buf_;
  size_t size_;
  size_t len_ = 0;
  bool failed_ = (size_ == 0);
};

// Civil-from-days (Howard Hinnant), valid for the proleptic Gregorian calendar.
void civilFromDays(int64_t z, int& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t yy = static_cast<int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int>(yy + (m <= 2 ? 1 : 0));
}

}  // namespace

const char* csvHeader() {
  return "run_id,device_id,boot_id,seq,monotonic_ms,wall_time_utc,window_ms,"
         "count_torque_1,count_speed_1,count_torque_2,count_speed_2,"
         "freq_torque_1_hz,freq_speed_1_hz,freq_torque_2_hz,freq_speed_2_hz,"
         "status_torque_1,status_speed_1,status_torque_2,status_speed_2,"
         "temp_1_c,temp_2_c,status_temp_1,status_temp_2,"
         "rpm_1,rpm_2,torque_1_nm,torque_2_nm,power_1_w,power_2_w,efficiency_pct,"
         "status_rpm_1,status_rpm_2,status_torque_1_nm,status_torque_2_nm,"
         "status_power_1,status_power_2,status_efficiency,"
         "cal_version_1,cal_version_2\n";
}

bool formatIsoUtc(int64_t wall_ms, char* buf, size_t size) {
  if (size == 0) return false;
  buf[0] = '\0';
  if (wall_ms < 0) return true;
  const int64_t secs = wall_ms / 1000;
  const int ms = static_cast<int>(wall_ms % 1000);
  const int64_t days = secs / 86400;
  const int64_t rem = secs % 86400;
  int y = 0;
  unsigned mo = 0;
  unsigned d = 0;
  civilFromDays(days, y, mo, d);
  const int n = snprintf(buf, size, "%04d-%02u-%02uT%02d:%02d:%02d.%03dZ", y, mo, d,
                         static_cast<int>(rem / 3600), static_cast<int>((rem % 3600) / 60),
                         static_cast<int>(rem % 60), ms);
  return n > 0 && static_cast<size_t>(n) < size;
}

size_t formatCsvRow(char* buf, size_t size, const RowContext& ctx, const RecordEx& rx) {
  const Record& r = rx.rec;
  const Derived& dv = rx.der;
  char iso[32];
  formatIsoUtc(r.wall_ms, iso, sizeof(iso));

  Writer w(buf, size);
  w.add("%s,%s,%s,%lu,%llu,%s,%.3f", ctx.run_id, ctx.device_id, ctx.boot_id,
        static_cast<unsigned long>(r.seq),
        static_cast<unsigned long long>(r.monotonic_us / 1000ULL), iso,
        static_cast<double>(r.window_us) / 1000.0);
  for (int i = 0; i < kPulseChannels; ++i) w.add(",%lu", static_cast<unsigned long>(r.counts[i]));
  for (int i = 0; i < kPulseChannels; ++i) w.add(",%.3f", static_cast<double>(r.freq_hz[i]));
  for (int i = 0; i < kPulseChannels; ++i) w.add(",%s", toString(r.pulse_status[i]));
  for (int i = 0; i < kTempChannels; ++i) {
    if (r.temp_status[i] == TempStatus::kOk) {
      w.add(",%.2f", static_cast<double>(r.temp_c[i]));
    } else {
      w.add(",");
    }
  }
  for (int i = 0; i < kTempChannels; ++i) w.add(",%s", toString(r.temp_status[i]));
  w.value(dv.rpm[0], ",%.2f");
  w.value(dv.rpm[1], ",%.2f");
  w.value(dv.torque_nm[0], ",%.4f");
  w.value(dv.torque_nm[1], ",%.4f");
  w.value(dv.power_w[0], ",%.2f");
  w.value(dv.power_w[1], ",%.2f");
  w.value(dv.efficiency_pct, ",%.3f");
  w.add(",%s,%s", toString(dv.rpm[0].st), toString(dv.rpm[1].st));
  w.add(",%s,%s", toString(dv.torque_nm[0].st), toString(dv.torque_nm[1].st));
  w.add(",%s,%s", toString(dv.power_w[0].st), toString(dv.power_w[1].st));
  w.add(",%s", toString(dv.efficiency_pct.st));
  w.add(",%lu,%lu\n", static_cast<unsigned long>(rx.cal_version[0]),
        static_cast<unsigned long>(rx.cal_version[1]));
  return w.result();
}

}  // namespace daq
