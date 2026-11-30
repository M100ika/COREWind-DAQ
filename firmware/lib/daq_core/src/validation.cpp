#include "validation.h"

#include <cstdio>
#include <cstring>

#include "csv_format.h"

namespace daq {

bool isValidGearbox(int g) { return g >= kGearboxMin && g <= kGearboxMax; }

bool isValidRegime(int r) { return r >= kRegimeMin && r <= kRegimeMax; }

bool isPlausibleWallMs(int64_t ms) { return ms >= kWallMsMin && ms < kWallMsMax; }

bool isValidFreeText(const char* s, size_t max_len) {
  if (s == nullptr) return false;
  const size_t n = strlen(s);
  if (n > max_len) return false;
  for (size_t i = 0; i < n; ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x20 || c == 0x7F) return false;
  }
  return true;
}

bool isValidRunId(const char* s) {
  if (s == nullptr) return false;
  const size_t n = strlen(s);
  if (n == 0 || n > kRunIdMaxLen) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = s[i];
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

bool isValidRomHex(const char* s) {
  if (s == nullptr || strlen(s) != 16) return false;
  for (int i = 0; i < 16; ++i) {
    const char c = s[i];
    const bool hex = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
    if (!hex) return false;
  }
  return true;
}

bool makeRunId(char* out, size_t size, int64_t wall_ms, uint32_t boot_count, int gearbox,
               int regime, uint32_t run_counter) {
  if (out == nullptr || size == 0) return false;
  int n = 0;
  if (wall_ms >= 0) {
    char iso[32];
    if (!formatIsoUtc(wall_ms, iso, sizeof(iso))) return false;
    // iso: YYYY-MM-DDTHH:MM:SS.mmmZ
    n = snprintf(out, size, "%.4s%.2s%.2s-%.2s%.2s%.2s_G%d_R%d_N%04lu", iso, iso + 5, iso + 8,
                 iso + 11, iso + 14, iso + 17, gearbox, regime,
                 static_cast<unsigned long>(run_counter % 10000UL));
  } else {
    n = snprintf(out, size, "B%lu_G%d_R%d_N%04lu", static_cast<unsigned long>(boot_count), gearbox,
                 regime, static_cast<unsigned long>(run_counter % 10000UL));
  }
  return n > 0 && static_cast<size_t>(n) < size && isValidRunId(out);
}

}  // namespace daq
