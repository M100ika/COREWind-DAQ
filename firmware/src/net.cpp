#include "net.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>

#include <cstring>

#include "app_config.h"
#include "secrets_loader.h"
#include "sys_state.h"

namespace net {

namespace {

const IPAddress kApIp(192, 168, 4, 1);
const IPAddress kApMask(255, 255, 255, 0);

bool g_ap_up = false;
bool g_sta_enabled = false;
uint32_t g_next_attempt_ms = 0;
uint32_t g_backoff_ms = 1000;
constexpr uint32_t kBackoffMaxMs = 60000;

void startSta() {
  WiFi.begin(CW_STA_SSID, CW_STA_PASSWORD);
  log_i("STA: connecting to %s", CW_STA_SSID);
}

}  // namespace

void begin() {
  g_sta_enabled = strlen(CW_STA_SSID) > 0;
  WiFi.persistent(false);
  WiFi.mode(g_sta_enabled ? WIFI_AP_STA : WIFI_AP);
  WiFi.setSleep(false);
  WiFi.softAPConfig(kApIp, kApIp, kApMask);
  if (strlen(CW_AP_PASSWORD) < 8) {
    log_e("AP password shorter than 8 characters; AP not started");
  } else {
    g_ap_up = WiFi.softAP(CW_AP_SSID, CW_AP_PASSWORD, cfg::kApChannel, 0, cfg::kApMaxClients);
  }
  log_i("AP %s: %s at %s", g_ap_up ? "up" : "FAILED", CW_AP_SSID,
        WiFi.softAPIP().toString().c_str());
  if (g_sta_enabled) {
    WiFi.setAutoReconnect(false);  // reconnects are paced by loop()
    startSta();
    g_next_attempt_ms = millis() + 15000;
  }
  if (MDNS.begin(cfg::kHostname)) MDNS.addService("http", "tcp", 80);
}

void loop() {
  if (!g_sta_enabled) return;
  if (WiFi.status() == WL_CONNECTED) {
    g_backoff_ms = 1000;
    return;
  }
  const uint32_t now = millis();
  if (static_cast<int32_t>(now - g_next_attempt_ms) < 0) return;
  sys::diag().sta_reconnects++;
  WiFi.disconnect(false, false);
  startSta();
  g_next_attempt_ms = now + 10000 + g_backoff_ms;  // allow time to associate
  g_backoff_ms = g_backoff_ms * 2 > kBackoffMaxMs ? kBackoffMaxMs : g_backoff_ms * 2;
}

Info info() {
  Info i;
  i.ap_up = g_ap_up;
  strncpy(i.ap_ssid, CW_AP_SSID, sizeof(i.ap_ssid) - 1);
  strncpy(i.ap_ip, WiFi.softAPIP().toString().c_str(), sizeof(i.ap_ip) - 1);
  i.ap_clients = WiFi.softAPgetStationNum();
  i.sta_enabled = g_sta_enabled;
  if (g_sta_enabled) {
    strncpy(i.sta_ssid, CW_STA_SSID, sizeof(i.sta_ssid) - 1);
    i.sta_connected = WiFi.status() == WL_CONNECTED;
    if (i.sta_connected) {
      strncpy(i.sta_ip, WiFi.localIP().toString().c_str(), sizeof(i.sta_ip) - 1);
      i.rssi = WiFi.RSSI();
    }
  }
  i.sta_reconnects = sys::diag().sta_reconnects.load();
  return i;
}

}  // namespace net
