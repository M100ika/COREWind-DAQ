// Fixed-capacity FIFO of records awaiting SD write. Lives in PSRAM.
// Single-owner (storage task); not thread-safe by design.
#pragma once

#include <cstddef>
#include <cstdint>

#include "daq_types.h"

class Backlog {
 public:
  bool allocate(size_t capacity);

  // Appends a record. When full, the oldest record is dropped and its seq is
  // returned through dropped_seq (function returns true in that case).
  bool push(const daq::RecordEx& rx, uint32_t* dropped_seq);

  const daq::RecordEx& at(size_t i) const;  // 0 = oldest
  void popFront(size_t n);
  void clear();

  size_t size() const { return count_; }
  size_t capacity() const { return cap_; }
  bool empty() const { return count_ == 0; }

 private:
  daq::RecordEx* buf_ = nullptr;
  size_t cap_ = 0;
  size_t head_ = 0;  // index of oldest
  size_t count_ = 0;
};
