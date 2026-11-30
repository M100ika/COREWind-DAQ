// Device identity, boot identity, wall clock and diagnostic counters.
#pragma once

#include <atomic>
#include <cstdint>

namespace sys {

struct Diag {
  std::atomic<uint32_t> records_produced{0};
  std::atomic<uint32_t> queue_drops{0};         // acquisition -> storage queue full
  std::atomic<uint32_t> max_poll_gap_us{0};     // lifetime maximum
  std::atomic<uint32_t> window_min_us{UINT32_MAX};
  std::atomic<uint32_t> window_max_us{0};
  std::atomic<uint32_t> counter_gap_windows{0};
  std::atomic<uint32_t> temp_read_errors{0};
  std::atomic<uint32_t> sd_mounts{0};
  std::atomic<uint32_t> sd_write_errors{0};
  std::atomic<uint32_t> lost_records{0};        // dropped from full backlog (reported)
  std::atomic<uint32_t> sta_reconnects{0};
  std::atomic<uint32_t> auth_failures{0};
};

void begin();

const char* deviceId();  // "esp32-s3-XXXXXX" (MAC based)
const char* bootId();    // "b<count>-<random hex>" unique per boot
uint32_t bootCount();
const char* resetReason();
uint64_t uptimeUs();

// Wall clock comes from the operator's browser (no RTC, no Internet).
bool clockSynced();
int64_t wallMs();  // Unix ms or -1 when not synced
// Applies client time if the clock is unsynced or drifts more than 2 s.
// Returns false for implausible values.
bool syncClock(int64_t client_ms);
int64_t lastClockSyncMs();

uint32_t nextRunCounter();  // persistent, increments per started session

Diag& diag();

void updateMinMax(std::atomic<uint32_t>& min, std::atomic<uint32_t>& max, uint32_t v);

}  // namespace sys
