#include "lcd_pcf8574.h"

#include <Arduino.h>

namespace {
constexpr uint8_t kRs = 0x01;
constexpr uint8_t kEn = 0x04;
constexpr uint8_t kBacklight = 0x08;
constexpr uint8_t kRowOffsets[4] = {0x00, 0x40, 0x14, 0x54};
}  // namespace

bool LcdPcf8574::expanderWrite(uint8_t v) {
  wire_.beginTransmission(addr_);
  wire_.write(v | kBacklight);
  const bool ok = wire_.endTransmission() == 0;
  ok_ = ok_ && ok;
  return ok;
}

void LcdPcf8574::write4(uint8_t nibble, bool rs) {
  const uint8_t v = static_cast<uint8_t>((nibble << 4) | (rs ? kRs : 0));
  expanderWrite(v | kEn);
  delayMicroseconds(1);
  expanderWrite(v);
  delayMicroseconds(50);
}

void LcdPcf8574::command(uint8_t cmd) {
  write4(cmd >> 4, false);
  write4(cmd & 0x0F, false);
}

void LcdPcf8574::data(uint8_t value) {
  write4(value >> 4, true);
  write4(value & 0x0F, true);
}

bool LcdPcf8574::begin() {
  ok_ = true;
  delay(50);
  expanderWrite(0);
  // HD44780 4-bit initialisation sequence (datasheet figure 24).
  write4(0x03, false);
  delay(5);
  write4(0x03, false);
  delay(5);
  write4(0x03, false);
  delayMicroseconds(150);
  write4(0x02, false);
  command(0x28);  // 4-bit, 2 lines, 5x8
  command(0x0C);  // display on, cursor off
  command(0x06);  // entry mode: increment
  clear();
  return ok_;
}

void LcdPcf8574::clear() {
  command(0x01);
  delay(2);
}

void LcdPcf8574::printRow(uint8_t row, const char* text) {
  if (row >= rows_) return;
  command(static_cast<uint8_t>(0x80 | kRowOffsets[row & 3]));
  bool ended = false;
  for (uint8_t i = 0; i < cols_; ++i) {
    if (!ended && text[i] == '\0') ended = true;
    data(ended ? ' ' : static_cast<uint8_t>(text[i]));
  }
}
