// Host unit tests for lib/daq_core. Run: pio test -e native
#include <unity.h>

#include <cmath>
#include <cstring>
#include <string>

#include "csv_format.h"
#include "daq_types.h"
#include "derived.h"
#include "pulse_math.h"
#include "validation.h"

using namespace daq;

void setUp() {}
void tearDown() {}

static Record okRecord(float ft1, float fs1, float ft2, float fs2) {
  Record r;
  r.seq = 7;
  r.monotonic_us = 12345678;
  r.window_us = 1000000;
  const float f[kPulseChannels] = {ft1, fs1, ft2, fs2};
  for (int i = 0; i < kPulseChannels; ++i) {
    r.freq_hz[i] = f[i];
    r.counts[i] = static_cast<uint32_t>(f[i]);
    r.pulse_status[i] = PulseStatus::kOk;
  }
  return r;
}

static SensorCal cal(double k, double f0) {
  SensorCal c;
  c.torque_valid = true;
  c.k_nm_per_hz = k;
  c.f0_hz = f0;
  c.version = 3;
  return c;
}

// ---- pulse math ----

static void test_pcnt_delta_no_wrap() { TEST_ASSERT_EQUAL_UINT32(200, pcntDelta(100, 300, 32767)); }

static void test_pcnt_delta_wrap() {
  // 32700 -> wraps at 32767 -> 100: 67 + 100 = 167 pulses
  TEST_ASSERT_EQUAL_UINT32(167, pcntDelta(32700, 100, 32767));
}

static void test_pcnt_delta_zero() { TEST_ASSERT_EQUAL_UINT32(0, pcntDelta(5, 5, 32767)); }

static void test_frequency() {
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 20260.0f, frequencyHz(20260, 1000000));
  TEST_ASSERT_FLOAT_WITHIN(1e-2f, 20000.0f, frequencyHz(20010, 1000500));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, frequencyHz(100, 0));
}

// ZJ-2000AF bands: torque 2.5..17.5 kHz, speed up to 4.5 kHz (150 % of the scale).
static const PulseBand kTq = {2500.0f, 17500.0f};
static const PulseBand kSp = {0.0f, 4500.0f};

static void test_classify_pulse() {
  TEST_ASSERT_EQUAL(PulseStatus::kOk, classifyPulse(true, 10032, 10032.0f, kTq, 10000, 500000));
  TEST_ASSERT_EQUAL(PulseStatus::kNoSignal, classifyPulse(true, 0, 0.0f, kTq, 10000, 500000));
  TEST_ASSERT_EQUAL(PulseStatus::kNoPulses, classifyPulse(false, 0, 0.0f, kSp, 10000, 500000));
  TEST_ASSERT_EQUAL(PulseStatus::kOk, classifyPulse(false, 1500, 1500.0f, kSp, 10000, 500000));
  TEST_ASSERT_EQUAL(PulseStatus::kCounterGap,
                    classifyPulse(true, 10032, 10032.0f, kTq, 600000, 500000));
}

static void test_classify_out_of_band() {
  // Noise on an unconnected torque input (observed 9..374 Hz) is not a carrier.
  TEST_ASSERT_EQUAL(PulseStatus::kOutOfBand, classifyPulse(true, 92, 92.0f, kTq, 10000, 500000));
  TEST_ASSERT_EQUAL(PulseStatus::kOutOfBand,
                    classifyPulse(true, 18000, 18000.0f, kTq, 10000, 500000));
  // Torque carrier wired to a speed input (observed 10031 Hz) is not a speed.
  TEST_ASSERT_EQUAL(PulseStatus::kOutOfBand,
                    classifyPulse(false, 10031, 10031.0f, kSp, 10000, 500000));
  // Band edges are inclusive.
  TEST_ASSERT_EQUAL(PulseStatus::kOk, classifyPulse(true, 2500, 2500.0f, kTq, 10000, 500000));
  TEST_ASSERT_EQUAL(PulseStatus::kOk, classifyPulse(false, 4500, 4500.0f, kSp, 10000, 500000));
  // A poll gap wins: the counts themselves are unreliable.
  TEST_ASSERT_EQUAL(PulseStatus::kCounterGap,
                    classifyPulse(true, 92, 92.0f, kTq, 600000, 500000));
}

static void test_derived_out_of_band() {
  Record r = okRecord(10032, 10031, 10000, 300);
  r.pulse_status[kSpeed1] = PulseStatus::kOutOfBand;
  r.pulse_status[kTorque2] = PulseStatus::kOutOfBand;
  SensorCal c = cal(0.4, 10000);
  TEST_ASSERT_EQUAL(ValueStatus::kImplausible, computeRpm(r, 0, c).st);
  TEST_ASSERT_EQUAL(ValueStatus::kImplausible, computeTorque(r, 1, c).st);
  TEST_ASSERT_TRUE(computeTorque(r, 0, c).ok());
}

// ---- derived values ----

static void test_rpm_60ppr_equals_hz() {
  SensorCal c;  // default ppr 60, torque uncalibrated
  Record r = okRecord(20000, 1500, 20000, 300);
  Value rpm = computeRpm(r, 0, c);
  TEST_ASSERT_TRUE(rpm.ok());
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 1500.0f, rpm.v);
}

static void test_rpm_no_pulses_is_not_valid() {
  SensorCal c;
  Record r = okRecord(20000, 0, 20000, 0);
  r.pulse_status[kSpeed1] = PulseStatus::kNoPulses;
  TEST_ASSERT_EQUAL(ValueStatus::kNoSignal, computeRpm(r, 0, c).st);
}

static void test_torque_uncalibrated_by_default() {
  SensorCal c;
  Record r = okRecord(20260, 1500, 20250, 300);
  Value m = computeTorque(r, 0, c);
  TEST_ASSERT_EQUAL(ValueStatus::kUncalibrated, m.st);
}

static void test_torque_linear() {
  Record r = okRecord(21260, 1500, 20250, 300);
  Value m = computeTorque(r, 0, cal(0.01, 20260));
  TEST_ASSERT_TRUE(m.ok());
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 10.0f, m.v);
}

static void test_torque_out_of_range() {
  Record r = okRecord(26000, 1500, 20250, 300);
  SensorCal c = cal(0.01, 20260);
  c.min_hz = 15000;
  c.max_hz = 25000;
  TEST_ASSERT_EQUAL(ValueStatus::kOutOfRange, computeTorque(r, 0, c).st);
}

static void test_torque_no_carrier() {
  Record r = okRecord(0, 1500, 20250, 300);
  r.pulse_status[kTorque1] = PulseStatus::kNoSignal;
  TEST_ASSERT_EQUAL(ValueStatus::kNoSignal, computeTorque(r, 0, cal(0.01, 20260)).st);
}

static void test_power_and_efficiency() {
  // ZJ1: 1500 rpm, 10 N*m -> P = 2*pi*25*10 = 1570.796 W
  // ZJ2: 300 rpm, 45 N*m -> P = 2*pi*5*45 = 1413.717 W -> eta = 90 %
  Record r = okRecord(21260, 1500, 24760, 300);
  SensorCal c[kSensors] = {cal(0.01, 20260), cal(0.01, 20260)};
  DerivedConfig cfg;
  Derived d = computeDerived(r, c, cfg);
  TEST_ASSERT_TRUE(d.power_w[0].ok());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1570.796f, d.power_w[0].v);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1413.717f, d.power_w[1].v);
  TEST_ASSERT_TRUE(d.efficiency_pct.ok());
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 90.0f, d.efficiency_pct.v);
}

static void test_efficiency_below_min_power() {
  Value pin{5.0f, ValueStatus::kOk};
  Value pout{4.0f, ValueStatus::kOk};
  DerivedConfig cfg;
  TEST_ASSERT_EQUAL(ValueStatus::kBelowMinPower, computeEfficiency(pin, pout, cfg).st);
}

static void test_efficiency_implausible() {
  Value pin{100.0f, ValueStatus::kOk};
  Value pout{150.0f, ValueStatus::kOk};
  DerivedConfig cfg;
  TEST_ASSERT_EQUAL(ValueStatus::kImplausible, computeEfficiency(pin, pout, cfg).st);
  Value neg{-50.0f, ValueStatus::kOk};
  TEST_ASSERT_EQUAL(ValueStatus::kImplausible, computeEfficiency(pin, neg, cfg).st);
}

static void test_efficiency_propagates_uncalibrated() {
  Record r = okRecord(21260, 1500, 24760, 300);
  SensorCal c[kSensors] = {SensorCal(), SensorCal()};
  Derived d = computeDerived(r, c, DerivedConfig());
  TEST_ASSERT_EQUAL(ValueStatus::kUncalibrated, d.torque_nm[0].st);
  TEST_ASSERT_EQUAL(ValueStatus::kUncalibrated, d.power_w[0].st);
  TEST_ASSERT_EQUAL(ValueStatus::kUncalibrated, d.efficiency_pct.st);
}

static void test_load_arm() {
  TEST_ASSERT_FLOAT_WITHIN(1e-6, 4.903325, loadArmTorqueNm(1.0, 0.5));
}

// ---- CSV ----

static int countChar(const std::string& s, char c) {
  int n = 0;
  for (char x : s) n += (x == c) ? 1 : 0;
  return n;
}

static void test_csv_header_and_row_column_count_match() {
  RecordEx rx;
  rx.rec = okRecord(20260, 1500, 20250, 300);
  rx.rec.temp_status[0] = TempStatus::kOk;
  rx.rec.temp_c[0] = 42.5f;
  char buf[1024];
  RowContext ctx{"RUN1", "dev", "b1-abc"};
  const size_t n = formatCsvRow(buf, sizeof(buf), ctx, rx);
  TEST_ASSERT_GREATER_THAN(0, n);
  TEST_ASSERT_EQUAL('\n', buf[n - 1]);
  TEST_ASSERT_EQUAL(countChar(csvHeader(), ','), countChar(buf, ','));
}

static void test_csv_invalid_values_are_empty_not_zero() {
  RecordEx rx;
  rx.rec = okRecord(20260, 1500, 20250, 300);
  const SensorCal uncal[kSensors] = {SensorCal(), SensorCal()};
  rx.der = computeDerived(rx.rec, uncal, DerivedConfig());
  char buf[1024];
  RowContext ctx{"RUN1", "dev", "b1"};
  formatCsvRow(buf, sizeof(buf), ctx, rx);
  const std::string row(buf);
  // temps unmapped -> empty; torque/power/efficiency uncalibrated -> empty
  TEST_ASSERT_NOT_EQUAL(std::string::npos, row.find(",,,UNMAPPED,UNMAPPED,1500.00,300.00,,,,,,"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, row.find("UNCALIBRATED"));
}

static void test_csv_buffer_too_small() {
  RecordEx rx;
  char buf[16];
  RowContext ctx{"RUN1", "dev", "b1"};
  TEST_ASSERT_EQUAL(0, formatCsvRow(buf, sizeof(buf), ctx, rx));
}

static void test_iso_utc() {
  char buf[32];
  TEST_ASSERT_TRUE(formatIsoUtc(1764494102123LL, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("2025-11-30T09:15:02.123Z", buf);
  TEST_ASSERT_TRUE(formatIsoUtc(-1, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("", buf);
  TEST_ASSERT_TRUE(formatIsoUtc(951782400000LL, buf, sizeof(buf)));  // leap day
  TEST_ASSERT_EQUAL_STRING("2000-02-29T00:00:00.000Z", buf);
}

// ---- validation ----

static void test_gearbox_regime_bounds() {
  TEST_ASSERT_FALSE(isValidGearbox(0));
  TEST_ASSERT_TRUE(isValidGearbox(1));
  TEST_ASSERT_TRUE(isValidGearbox(4));
  TEST_ASSERT_FALSE(isValidGearbox(5));
  TEST_ASSERT_FALSE(isValidRegime(0));
  TEST_ASSERT_TRUE(isValidRegime(9));
  TEST_ASSERT_FALSE(isValidRegime(10));
}

static void test_run_id_validation() {
  TEST_ASSERT_TRUE(isValidRunId("20261130-091502_G1_R3_N0007"));
  TEST_ASSERT_FALSE(isValidRunId(""));
  TEST_ASSERT_FALSE(isValidRunId("../etc"));
  TEST_ASSERT_FALSE(isValidRunId("a/b"));
  TEST_ASSERT_FALSE(isValidRunId("run.csv"));
  TEST_ASSERT_FALSE(isValidRunId(nullptr));
}

static void test_make_run_id() {
  char id[48];
  TEST_ASSERT_TRUE(makeRunId(id, sizeof(id), 1764494102123LL, 5, 2, 7, 12));
  TEST_ASSERT_EQUAL_STRING("20251130-091502_G2_R7_N0012", id);
  TEST_ASSERT_TRUE(makeRunId(id, sizeof(id), -1, 5, 2, 7, 12));
  TEST_ASSERT_EQUAL_STRING("B5_G2_R7_N0012", id);
  char small[8];
  TEST_ASSERT_FALSE(makeRunId(small, sizeof(small), -1, 5, 2, 7, 12));
}

static void test_free_text() {
  TEST_ASSERT_TRUE(isValidFreeText("Иванов И.И.", 39));
  TEST_ASSERT_TRUE(isValidFreeText("", 39));
  TEST_ASSERT_FALSE(isValidFreeText("line\nbreak", 39));
  TEST_ASSERT_FALSE(isValidFreeText("0123456789", 5));
  TEST_ASSERT_FALSE(isValidFreeText(nullptr, 5));
}

static void test_rom_hex() {
  TEST_ASSERT_TRUE(isValidRomHex("28FF641E0C1603A1"));
  TEST_ASSERT_FALSE(isValidRomHex("28FF641E0C1603A"));
  TEST_ASSERT_FALSE(isValidRomHex("28FF641E0C1603AZ"));
}

static void test_status_strings() {
  TEST_ASSERT_EQUAL_STRING("NO_SIGNAL", toString(PulseStatus::kNoSignal));
  TEST_ASSERT_EQUAL_STRING("OUT_OF_BAND", toString(PulseStatus::kOutOfBand));
  TEST_ASSERT_EQUAL_STRING("UNMAPPED", toString(TempStatus::kUnmapped));
  TEST_ASSERT_EQUAL_STRING("UNCALIBRATED", toString(ValueStatus::kUncalibrated));
  TEST_ASSERT_EQUAL_STRING("speed_2", pulseChannelName(kSpeed2));
  TEST_ASSERT_EQUAL_STRING("invalid", pulseChannelName(9));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_pcnt_delta_no_wrap);
  RUN_TEST(test_pcnt_delta_wrap);
  RUN_TEST(test_pcnt_delta_zero);
  RUN_TEST(test_frequency);
  RUN_TEST(test_classify_pulse);
  RUN_TEST(test_rpm_60ppr_equals_hz);
  RUN_TEST(test_rpm_no_pulses_is_not_valid);
  RUN_TEST(test_torque_uncalibrated_by_default);
  RUN_TEST(test_torque_linear);
  RUN_TEST(test_torque_out_of_range);
  RUN_TEST(test_torque_no_carrier);
  RUN_TEST(test_power_and_efficiency);
  RUN_TEST(test_efficiency_below_min_power);
  RUN_TEST(test_efficiency_implausible);
  RUN_TEST(test_efficiency_propagates_uncalibrated);
  RUN_TEST(test_load_arm);
  RUN_TEST(test_csv_header_and_row_column_count_match);
  RUN_TEST(test_csv_invalid_values_are_empty_not_zero);
  RUN_TEST(test_csv_buffer_too_small);
  RUN_TEST(test_iso_utc);
  RUN_TEST(test_gearbox_regime_bounds);
  RUN_TEST(test_run_id_validation);
  RUN_TEST(test_make_run_id);
  RUN_TEST(test_free_text);
  RUN_TEST(test_rom_hex);
  RUN_TEST(test_status_strings);
  RUN_TEST(test_classify_out_of_band);
  RUN_TEST(test_derived_out_of_band);
  return UNITY_END();
}
