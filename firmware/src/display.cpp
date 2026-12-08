#include "display.h"

// Lines are deliberately truncated to the display width.
#pragma GCC diagnostic ignored "-Wformat-truncation"

#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>

#include <cstring>

#include "app_config.h"
#include "lcd_pcf8574.h"
#include "live_store.h"
#include "net.h"
#include "session.h"
#include "storage.h"
#include "sys_state.h"

namespace display {

namespace {

constexpr int kLines = 6;
constexpr int kCols = 22;  // 21 chars + NUL (128 px / 6 px font)
constexpr uint32_t kRescanMs = 10000;
constexpr uint32_t kLcdPageMs = 3000;

#ifdef CW_LCD_20X4
constexpr uint8_t kLcdCols = 20;
constexpr uint8_t kLcdRows = 4;
#else
constexpr uint8_t kLcdCols = 16;
constexpr uint8_t kLcdRows = 2;
#endif

enum class Kind { kNone, kOled, kLcd };

Kind g_kind = Kind::kNone;
uint8_t g_addr = 0;
U8G2* g_oled = nullptr;
LcdPcf8574* g_lcd = nullptr;
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;

using Lines = char[kLines][kCols];

bool ack(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

void setKind(Kind k, uint8_t addr) {
  portENTER_CRITICAL(&g_mux);
  g_kind = k;
  g_addr = addr;
  portEXIT_CRITICAL(&g_mux);
}

void detect() {
  for (uint8_t a : {0x3C, 0x3D}) {
    if (!ack(a)) continue;
    if (g_oled == nullptr) {
#ifdef CW_OLED_SH1106
      g_oled = new U8G2_SH1106_128X64_NONAME_F_HW_I2C(U8G2_R0, U8X8_PIN_NONE, cfg::kPinI2cScl,
                                                       cfg::kPinI2cSda);
#else
      g_oled = new U8G2_SSD1306_128X64_NONAME_F_HW_I2C(U8G2_R0, U8X8_PIN_NONE, cfg::kPinI2cScl,
                                                        cfg::kPinI2cSda);
#endif
    }
    g_oled->setI2CAddress(a << 1);
    g_oled->setBusClock(cfg::kI2cHz);
    g_oled->begin();
    setKind(Kind::kOled, a);
    log_i("Display: OLED at 0x%02X", a);
    return;
  }
  for (uint8_t a : {0x27, 0x3F, 0x20, 0x38}) {
    if (!ack(a)) continue;
    delete g_lcd;
    g_lcd = new LcdPcf8574(Wire, a, kLcdCols, kLcdRows);
    if (g_lcd->begin()) {
      setKind(Kind::kLcd, a);
      log_i("Display: PCF8574 LCD %ux%u at 0x%02X", kLcdCols, kLcdRows, a);
      return;
    }
  }
}

void fmtElapsed(char* out, size_t n, int64_t start_ms) {
  const int64_t now = sys::wallMs();
  if (start_ms < 0 || now < start_ms) {
    out[0] = '\0';
    return;
  }
  const int64_t s = (now - start_ms) / 1000;
  snprintf(out, n, "%02d:%02d:%02d", static_cast<int>(s / 3600), static_cast<int>((s / 60) % 60),
           static_cast<int>(s % 60));
}

void fmtTemp(char* out, size_t n, const daq::Record& r, int i) {
  if (r.temp_status[i] == daq::TempStatus::kOk) {
    snprintf(out, n, "%.1f", static_cast<double>(r.temp_c[i]));
  } else {
    snprintf(out, n, "--.-");
  }
}

void sensorLine(char* out, size_t n, const daq::RecordEx& rx, int s) {
  const int ti = daq::torqueIdx(s);
  char f[12];
  char rpm[12];
  if (rx.rec.pulse_status[ti] == daq::PulseStatus::kOk) {
    snprintf(f, sizeof(f), "%5.0fHz", static_cast<double>(rx.rec.freq_hz[ti]));
  } else if (rx.rec.pulse_status[ti] == daq::PulseStatus::kOutOfBand) {
    snprintf(f, sizeof(f), " RANGE ");  // pulses, but not a plausible carrier
  } else {
    snprintf(f, sizeof(f), " NOSIG ");
  }
  if (rx.der.rpm[s].ok()) {
    snprintf(rpm, sizeof(rpm), "%5.0f", static_cast<double>(rx.der.rpm[s].v));
  } else {
    snprintf(rpm, sizeof(rpm), "   --");  // invalid, never shown as a zero
  }
  snprintf(out, n, "T%d%s n%s", s + 1, f, rpm);
}

void buildLines(Lines& l) {
  const session::Meta m = session::get();
  const storage::Status st = storage::status();
  const net::Info ni = net::info();
  char el[12];
  fmtElapsed(el, sizeof(el), m.start_wall_ms);
  const char* sd = st.sd_mounted ? "SD OK" : "NO SD";
  if (m.active) {
    snprintf(l[0], kCols, "REC G%dR%d %s", m.gearbox, m.regime, el);
  } else {
    snprintf(l[0], kCols, "IDLE  %s", sd);
  }
  daq::RecordEx rx;
  const bool have = live::latest(rx) && live::latestAgeMs() < 3000;
  if (have) {
    sensorLine(l[1], kCols, rx, 0);
    sensorLine(l[2], kCols, rx, 1);
    char t1[8];
    char t2[8];
    fmtTemp(t1, sizeof(t1), rx.rec, 0);
    fmtTemp(t2, sizeof(t2), rx.rec, 1);
    snprintf(l[3], kCols, "t1 %sC t2 %sC", t1, t2);
  } else {
    snprintf(l[1], kCols, "NO DATA");
    l[2][0] = '\0';
    l[3][0] = '\0';
  }
  snprintf(l[4], kCols, "%s c%d", ni.ap_ssid, ni.ap_clients);
  if (m.active) {
    snprintf(l[5], kCols, "%s %s p%u", ni.ap_ip, st.sd_mounted ? "SD" : "!SD",
             static_cast<unsigned>(st.pending));
  } else {
    snprintf(l[5], kCols, "%s", ni.ap_ip);
  }
}

void renderOled(const Lines& l) {
  g_oled->clearBuffer();
  g_oled->setFont(u8g2_font_6x10_tf);
  for (int i = 0; i < kLines; ++i) g_oled->drawStr(0, 10 + i * 10, l[i]);
  g_oled->sendBuffer();
}

void renderLcd(const Lines& l, uint32_t page) {
  const uint32_t pages = (kLines + kLcdRows - 1) / kLcdRows;
  const uint32_t p = page % pages;
  for (uint8_t r = 0; r < kLcdRows; ++r) {
    const uint32_t idx = p * kLcdRows + r;
    g_lcd->printRow(r, idx < static_cast<uint32_t>(kLines) ? l[idx] : "");
  }
}

void task(void*) {
  Wire.begin(cfg::kPinI2cSda, cfg::kPinI2cScl, cfg::kI2cHz);
  uint32_t last_scan = 0;
  uint32_t page = 0;
  uint32_t last_page_ms = 0;
  for (;;) {
    const uint32_t now = millis();
    if (now - last_scan >= kRescanMs || last_scan == 0) {
      last_scan = now;
      if (g_kind == Kind::kNone) {
        detect();
      } else if (!ack(g_addr)) {
        log_w("Display at 0x%02X disappeared", g_addr);
        setKind(Kind::kNone, 0);
      }
    }
    if (g_kind != Kind::kNone) {
      Lines l = {};
      buildLines(l);
      if (g_kind == Kind::kOled) {
        renderOled(l);
      } else {
        if (now - last_page_ms >= kLcdPageMs) {
          page++;
          last_page_ms = now;
        }
        renderLcd(l, page);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

}  // namespace

void begin() { xTaskCreatePinnedToCore(task, "display", 4096, nullptr, 1, nullptr, 0); }

Info info() {
  portENTER_CRITICAL(&g_mux);
  const Kind k = g_kind;
  const uint8_t a = g_addr;
  portEXIT_CRITICAL(&g_mux);
  Info i;
  i.address = a;
#ifdef CW_OLED_SH1106
  const char* oled = "OLED SH1106 128x64";
#else
  const char* oled = "OLED SSD1306 128x64";
#endif
  i.type = k == Kind::kOled ? oled : (k == Kind::kLcd ? "LCD HD44780/PCF8574" : "none");
  return i;
}

}  // namespace display
