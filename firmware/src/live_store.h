// Latest record and a short history ring (PSRAM) for the live GUI.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

#include "daq_types.h"

namespace live {

void begin();

void push(const daq::RecordEx& rx);

// Copies the latest record. Returns false before the first record.
bool latest(daq::RecordEx& out);

// Milliseconds since the latest record was pushed (UINT32_MAX if none).
uint32_t latestAgeMs();

// Visits up to n most recent records, oldest first, while holding the lock.
// The visitor must not block.
size_t forEachRecent(size_t n, const std::function<void(const daq::RecordEx&)>& visit);

}  // namespace live
