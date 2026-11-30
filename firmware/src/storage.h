// Storage task: persists records of the active session to microSD as CSV,
// buffers in PSRAM while the card is unavailable and reports every loss.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstddef>
#include <cstdint>

namespace storage {

enum class EventKind : uint8_t {
  kSession,      // goes to <run>.events.csv (requires active session)
  kCalibration,  // goes to /calibration_log.csv
};

struct Status {
  bool sd_mounted = false;
  bool file_open = false;
  char open_run[48] = "";
  size_t pending = 0;          // records buffered, not yet on SD
  size_t backlog_capacity = 0;
  uint32_t rows_written = 0;   // since boot
  uint32_t lost_records = 0;   // dropped from a full backlog since boot
  uint32_t write_errors = 0;
  uint32_t events_pending = 0;
  char last_error[64] = "";
};

void begin();

QueueHandle_t recordQueue();

Status status();

// A new session may start only with a mounted card and nothing pending.
bool readyForNewSession(const char** reason);

// Non-blocking. type: short uppercase tag, text: single-line free text.
bool postEvent(EventKind kind, const char* type, const char* text);

}  // namespace storage
