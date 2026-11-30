// DS18B20 probes on one 1-Wire bus, read asynchronously in their own task.
#pragma once

#include <cstdint>

#include "daq_types.h"

namespace temps {

constexpr int kMaxProbes = 8;

struct BusInfo {
  int found = 0;
  char roms[kMaxProbes][17] = {};
  char mapped[daq::kTempChannels][17] = {};
  bool auto_mapped = false;  // true when no mapping was saved by an operator
  float last_c[daq::kTempChannels] = {};
  daq::TempStatus status[daq::kTempChannels] = {};
  uint32_t scans = 0;
};

void begin();

// Latest per-channel value and status (STALE if older than cfg::kTempStaleMs).
void latest(float out_c[daq::kTempChannels], daq::TempStatus out_st[daq::kTempChannels]);

BusInfo busInfo();

// Persists the ROM -> channel mapping. Empty string unmaps a channel.
// Returns false on invalid ROM strings or identical ROMs.
bool setMapping(const char* rom1, const char* rom2);

}  // namespace temps
