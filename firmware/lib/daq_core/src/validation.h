// Input validation for API parameters and identifiers.
#pragma once

#include <cstddef>
#include <cstdint>

namespace daq {

constexpr int kGearboxMin = 1;
constexpr int kGearboxMax = 4;
constexpr int kRegimeMin = 1;
constexpr int kRegimeMax = 9;
constexpr size_t kOperatorMaxLen = 39;
constexpr size_t kNotesMaxLen = 199;
constexpr size_t kRunIdMaxLen = 47;

// 2024-01-01T00:00:00Z .. 2100-01-01T00:00:00Z
constexpr int64_t kWallMsMin = 1704067200000LL;
constexpr int64_t kWallMsMax = 4102444800000LL;

bool isValidGearbox(int g);
bool isValidRegime(int r);
bool isPlausibleWallMs(int64_t ms);

// Free text: length-limited, printable (UTF-8 allowed), no control characters.
bool isValidFreeText(const char* s, size_t max_len);

// Run id / file stem: 1..kRunIdMaxLen of [A-Za-z0-9_-]. Prevents path traversal.
bool isValidRunId(const char* s);

// 1-Wire ROM: exactly 16 hex digits.
bool isValidRomHex(const char* s);

// Builds "YYYYMMDD-HHMMSS_G<g>_R<r>_N<nnnn>" when wall_ms is known,
// otherwise "B<boot>_G<g>_R<r>_N<nnnn>". Returns false if out is too small.
bool makeRunId(char* out, size_t size, int64_t wall_ms, uint32_t boot_count, int gearbox,
               int regime, uint32_t run_counter);

}  // namespace daq
