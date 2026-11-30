// Local status display on I2C (SDA=GPIO21, SCL=GPIO47). The controller type is
// auto-detected by address: 0x3C/0x3D -> 128x64 OLED (SSD1306 by default,
// SH1106 with -DCW_OLED_SH1106), 0x27/0x3F -> HD44780 LCD via PCF8574
// (16x2 by default, 20x4 with -DCW_LCD_20X4). Rescans every 10 s if absent.
#pragma once

namespace display {

struct Info {
  const char* type = "none";
  int address = 0;
};

void begin();
Info info();

}  // namespace display
