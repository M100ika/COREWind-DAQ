// Wi-Fi: the ESP32 runs its own access point (standalone mode until the
// Raspberry Pi is installed). Optionally also joins an existing network.
#pragma once

#include <cstdint>

namespace net {

struct Info {
  bool ap_up = false;
  char ap_ssid[33] = "";
  char ap_ip[16] = "";
  int ap_clients = 0;
  bool sta_enabled = false;
  bool sta_connected = false;
  char sta_ssid[33] = "";
  char sta_ip[16] = "";
  int rssi = 0;
  uint32_t sta_reconnects = 0;
};

void begin();
void loop();  // STA reconnect with capped exponential backoff
Info info();

}  // namespace net
