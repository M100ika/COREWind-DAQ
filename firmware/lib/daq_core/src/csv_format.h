// Session CSV schema (version 1). Columns are stable; append only.
#pragma once

#include <cstddef>
#include <cstdint>

#include "daq_types.h"

namespace daq {

constexpr int kCsvSchemaVersion = 1;

struct RowContext {
  const char* run_id;
  const char* device_id;
  const char* boot_id;
};

// Header line including the trailing "\n".
const char* csvHeader();

// Formats one data row (with trailing "\n") into buf.
// Derived values that are not OK are written as empty cells, never as 0.
// Returns the number of characters written, or 0 if buf is too small.
size_t formatCsvRow(char* buf, size_t size, const RowContext& ctx, const RecordEx& rx);

// ISO-8601 UTC with milliseconds, e.g. "2026-11-30T09:15:02.123Z".
// Writes "" when wall_ms < 0. Returns false if buf is too small.
bool formatIsoUtc(int64_t wall_ms, char* buf, size_t size);

}  // namespace daq
