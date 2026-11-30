// Experiment session state. Persisted in NVS so recording resumes after a
// power loss or reset (the resume is logged as an event).
#pragma once

#include <cstddef>
#include <cstdint>

namespace session {

struct Meta {
  bool active = false;
  char run_id[48] = "";
  int gearbox = 0;  // 1..4
  int regime = 0;   // 1..9
  char operator_name[40] = "";
  char notes[200] = "";
  int64_t start_wall_ms = -1;
  char start_boot_id[24] = "";
  uint32_t run_counter = 0;
  uint32_t gen = 0;        // runtime id of this session within the boot (tags records)
  bool finalized = true;   // false until storage wrote STOP + metadata to the card
};

void begin();

Meta get();

// True when the active session was restored from NVS at boot.
bool resumedAfterBoot();

// Starts a session. Parameters must be validated by the caller.
// Returns false if a session is already active.
bool start(int gearbox, int regime, const char* operator_name, const char* notes, Meta* out);

bool stop();

// Session generation tag for records: the active session's gen, or 0.
uint32_t activeGen();

// Called by storage after STOP and metadata are on the card. Persists the flag
// so an interrupted save is detected and completed after a reboot.
void markFinalized(const char* run_id);

}  // namespace session
