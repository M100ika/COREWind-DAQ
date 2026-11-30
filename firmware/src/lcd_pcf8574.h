// Minimal HD44780 character LCD driver over a PCF8574 I2C backpack
// (common mapping: P0=RS, P1=RW, P2=E, P3=backlight, P4..P7=D4..D7).
#pragma once

#include <Wire.h>

#include <cstdint>

class LcdPcf8574 {
 public:
  LcdPcf8574(TwoWire& wire, uint8_t addr, uint8_t cols, uint8_t rows)
      : wire_(wire), addr_(addr), cols_(cols), rows_(rows) {}

  bool begin();
  void clear();
  // Writes text at row, padded/truncated to the display width.
  void printRow(uint8_t row, const char* text);

 private:
  void write4(uint8_t nibble, bool rs);
  void command(uint8_t cmd);
  void data(uint8_t value);
  bool expanderWrite(uint8_t v);

  TwoWire& wire_;
  uint8_t addr_;
  uint8_t cols_;
  uint8_t rows_;
  bool ok_ = true;
};
