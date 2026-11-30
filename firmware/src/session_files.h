// File layout on the microSD card:
//   /sessions/<run_id>.csv         one row per record (daq::csvHeader schema)
//   /sessions/<run_id>.json        session metadata and calibration snapshot
//   /sessions/<run_id>.events.csv  START/STOP/RESUME/RECOVER/NOTE/LOST_RECORDS/... events
//   /calibration_log.csv           every calibration change
// All writes go through POSIX stdio so fwrite/fflush/fsync results are checked.
// Callers must hold the sdcard lock.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "session.h"

namespace sfiles {

constexpr const char* kSessionsDir = "/sessions";
constexpr const char* kCalibrationLog = "/calibration_log.csv";
constexpr const char* kEventsHeader = "wall_time_utc,monotonic_ms,boot_id,seq,event,text\n";

enum class Kind { kCsv, kMeta, kEvents };

// Card-relative path ("/sessions/<run>.csv"). False for an invalid run id
// (this is the path-traversal guard).
bool path(const char* run_id, Kind kind, char* out, size_t size);

struct StopInfo {
  int64_t wall_ms = -1;
  char boot_id[24] = "";
  uint32_t last_seq = 0;
  bool recovered = false;  // completed after a reboot
};

// Writes the start metadata (with the calibration valid now). Atomic.
bool writeStartMeta(const session::Meta& m);

// Adds stop fields to the existing metadata (start calibration preserved). Atomic.
bool finalizeMeta(const session::Meta& m, const StopInfo& stop);

bool appendEvent(const char* rel_path, int64_t wall_ms, uint64_t mono_ms, const char* boot_id,
                 uint32_t seq, const char* type, const char* text);

// Opens a CSV for appending: header for a new file, newline repair for a
// truncated last line. nullptr on failure.
FILE* openCsvForAppend(const char* rel_path, const char* header);

// fwrite + fflush + fsync; true only if all succeeded.
bool writeDurable(FILE* f, const char* data, size_t len);

// "boot_id=... seq=... wall_time_utc=..." of the last complete data row.
bool lastRowSummary(const char* rel_csv, char* out, size_t size);

struct ListEntry {
  char run_id[48];
  uint32_t csv_bytes;
};

// One pass over /sessions with FatFs (sizes included, no per-file opens).
// Returns the number of entries or -1.
int listSessions(int fat_drive, ListEntry* out, int max);

}  // namespace sfiles
