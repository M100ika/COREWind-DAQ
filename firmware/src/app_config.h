// Board pin map and timing constants (see docs/hardware.md).
// microSD on GPIO39-42, display I2C on GPIO21/47.
#pragma once

#include <cstdint>

namespace cfg {

// Pulse inputs (via LM393 conditioning, 0/3.3 V). Order matches daq::PulseIdx.
#ifdef CW_SELFTEST_SIGNALS
// SELF-TEST BUILD ONLY: the board generates its own square waves on GPIO11..14
// (must be unconnected) and counts them. Never use with sensors attached.
constexpr int kPinPulse[4] = {11, 12, 13, 14};
constexpr uint32_t kSelftestHz[4] = {20260, 1500, 20250, 300};
#else
constexpr int kPinPulse[4] = {4, 5, 6, 7};  // ZJ1 torque, ZJ1 speed, ZJ2 torque, ZJ2 speed
#endif
constexpr int kPinSpare1 = 8;               // reserved inductive speed sensor (not counted)
constexpr int kPinSpare2 = 9;
constexpr int kPinOneWire = 10;             // both DS18B20

// microSD (SPI, FSPI host)
constexpr int kPinSdCs = 42;
constexpr int kPinSdSck = 41;
constexpr int kPinSdMosi = 40;
constexpr int kPinSdMiso = 39;
constexpr uint32_t kSdSpiHz = 10000000;

// Display (I2C)
constexpr int kPinI2cSda = 21;
constexpr int kPinI2cScl = 47;
constexpr uint32_t kI2cHz = 400000;

constexpr int kPinButton = 17;  // optional, not used yet
constexpr int kPinLed = 18;     // optional status LED (active high)

// Acquisition
constexpr uint32_t kPollPeriodMs = 10;          // PCNT poll; must stay << 32767 / f_max
constexpr uint32_t kPollsPerRecord = 100;       // 100 * 10 ms = nominal 1 s window
constexpr uint32_t kPollGapLimitUs = 500000;    // longer gap -> COUNTER_GAP status
constexpr int16_t kPcntHighLimit = 32767;
constexpr uint16_t kPcntFilterApbCycles = 100;  // 1.25 us glitch filter at 80 MHz APB

// Temperature
constexpr uint32_t kTempPeriodMs = 1000;
constexpr uint32_t kTempConversionMs = 800;     // 12-bit conversion <= 750 ms
constexpr uint32_t kTempStaleMs = 5000;
constexpr uint32_t kTempRescanMs = 30000;

// Storage
constexpr size_t kBacklogCapacity = 7200;       // records buffered in PSRAM (~2 h)
constexpr size_t kHistoryCapacity = 600;        // live history for charts (~10 min)
constexpr uint32_t kSdRetryMs = 5000;
constexpr uint32_t kSdProbeMs = 10000;
constexpr int kSdWriteBatch = 32;

// Derived values
constexpr int kEfficiencyInputSensor = 0;       // ZJ1 = gearbox input (ASSUMPTION)
constexpr double kMinInputPowerW = 10.0;
constexpr double kMaxEfficiencyPct = 105.0;

// Network
constexpr uint8_t kApChannel = 6;
constexpr uint8_t kApMaxClients = 4;
constexpr const char* kHostname = "corewind";

// Security
constexpr const char* kAdminUser = "admin";
constexpr int kAuthMaxFailures = 5;
constexpr uint32_t kAuthLockoutMs = 30000;

// Watchdog
constexpr uint32_t kTaskWdtSeconds = 10;

}  // namespace cfg
