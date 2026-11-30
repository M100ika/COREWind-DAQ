// Copy to include/secrets.h and set real values. secrets.h is git-ignored.
// If secrets.h is missing the build uses these placeholders and the device
// reports "INSECURE_DEFAULT_SECRETS" in /api/status.
#pragma once

// Wi-Fi access point served by the ESP32 (standalone mode, no Raspberry Pi).
#define CW_AP_SSID "COREWind-DAQ"
#define CW_AP_PASSWORD "change-me-ap"  // WPA2, 8..63 characters

// Optional: also join an existing network (leave empty to disable).
#define CW_STA_SSID ""
#define CW_STA_PASSWORD ""

// Password for control endpoints (start/stop session, calibration, settings).
// HTTP Basic auth, user "admin".
#define CW_ADMIN_PASSWORD "change-me-admin"
