#include "backlog.h"

#include <esp_heap_caps.h>

bool Backlog::allocate(size_t capacity) {
  buf_ = static_cast<daq::RecordEx*>(
      heap_caps_calloc(capacity, sizeof(daq::RecordEx), MALLOC_CAP_SPIRAM));
  cap_ = buf_ ? capacity : 0;
  head_ = 0;
  count_ = 0;
  return buf_ != nullptr;
}

bool Backlog::push(const daq::RecordEx& rx, uint32_t* dropped_seq) {
  if (cap_ == 0) {
    if (dropped_seq) *dropped_seq = rx.rec.seq;
    return true;
  }
  bool dropped = false;
  if (count_ == cap_) {
    if (dropped_seq) *dropped_seq = buf_[head_].rec.seq;
    head_ = (head_ + 1) % cap_;
    count_--;
    dropped = true;
  }
  buf_[(head_ + count_) % cap_] = rx;
  count_++;
  return dropped;
}

const daq::RecordEx& Backlog::at(size_t i) const { return buf_[(head_ + i) % cap_]; }

void Backlog::popFront(size_t n) {
  if (n > count_) n = count_;
  if (cap_ > 0) head_ = (head_ + n) % cap_;
  count_ -= n;
}

void Backlog::clear() {
  head_ = 0;
  count_ = 0;
}
