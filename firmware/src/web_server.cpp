#include "web_server.h"

#include <Arduino.h>
#include <base64.h>

#include "app_config.h"
#include "secrets_loader.h"
#include "sys_state.h"
#include "web_common.h"
#include "web_json.h"

// GUI files embedded at build time (board_build.embed_txtfiles, NUL-terminated).
extern const uint8_t kIndexHtmlStart[] asm("_binary_web_index_html_start");
extern const uint8_t kIndexHtmlEnd[] asm("_binary_web_index_html_end");
extern const uint8_t kAppJsStart[] asm("_binary_web_app_js_start");
extern const uint8_t kAppJsEnd[] asm("_binary_web_app_js_end");
extern const uint8_t kStyleCssStart[] asm("_binary_web_style_css_start");
extern const uint8_t kStyleCssEnd[] asm("_binary_web_style_css_end");

namespace web {

namespace {

AsyncWebServer g_server(80);
portMUX_TYPE g_auth_mux = portMUX_INITIALIZER_UNLOCKED;

void serveEmbedded(AsyncWebServerRequest* req, const char* type, const uint8_t* start,
                   const uint8_t* end) {
  const size_t len = static_cast<size_t>(end - start) - 1;  // drop NUL terminator
  AsyncWebServerResponse* res = req->beginResponse(200, type, start, len);
  res->addHeader("Cache-Control", "no-cache");
  res->addHeader("X-Content-Type-Options", "nosniff");
  req->send(res);
}

// Serializes once, inside the handler, while every source string is alive.
// (AsyncJsonResponse would re-serialize per TCP chunk, after the handler
// returned.) Large bodies land in PSRAM via malloc.
template <typename Fn>
void sendView(AsyncWebServerRequest* req, Fn fill) {
  JsonDocument doc;
  fill(doc.to<JsonObject>());
  String body;
  body.reserve(measureJson(doc) + 1);
  serializeJson(doc, body);
  AsyncWebServerResponse* res = req->beginResponse(200, "application/json", body);
  res->addHeader("Cache-Control", "no-store");
  req->send(res);
}

}  // namespace

void sendError(AsyncWebServerRequest* req, int status, const char* code, const char* message) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = code;
  doc["message"] = message;
  String body;
  serializeJson(doc, body);
  req->send(status, "application/json", body);
}

void sendJson(AsyncWebServerRequest* req, int status, JsonDocument& doc) {
  if (doc["ok"].isNull()) doc["ok"] = true;
  String body;
  serializeJson(doc, body);
  req->send(status, "application/json", body);
}

namespace {

// Per-client lockout so one bad client cannot lock the operator out of Stop.
struct AuthSlot {
  uint32_t ip = 0;
  uint8_t failures = 0;
  uint32_t lock_until_ms = 0;
  uint32_t last_ms = 0;
};
constexpr int kAuthSlots = 8;
AuthSlot g_slots[kAuthSlots];
String g_expected_auth;  // "Basic " + base64("admin:<password>")

AuthSlot& slotFor(uint32_t ip) {
  AuthSlot* oldest = &g_slots[0];
  for (AuthSlot& s : g_slots) {
    if (s.ip == ip) return s;
    if (s.last_ms < oldest->last_ms) oldest = &s;
  }
  *oldest = AuthSlot();
  oldest->ip = ip;
  return *oldest;
}

// Exact, constant-time comparison (the library compares case-insensitively).
bool authHeaderMatches(AsyncWebServerRequest* req) {
  if (!req->hasHeader("Authorization")) return false;
  const String& got = req->header("Authorization");
  const String& want = g_expected_auth;
  uint8_t diff = got.length() == want.length() ? 0 : 1;
  const size_t n = want.length();
  for (size_t i = 0; i < n; ++i) {
    const char g = i < got.length() ? got[i] : 0;
    diff |= static_cast<uint8_t>(g ^ want[i]);
  }
  return diff == 0;
}

}  // namespace

bool requireAuth(AsyncWebServerRequest* req) {
  const uint32_t now = millis();
  const uint32_t ip = static_cast<uint32_t>(req->client()->remoteIP());
  portENTER_CRITICAL(&g_auth_mux);
  AuthSlot& slot = slotFor(ip);
  slot.last_ms = now;
  const bool locked = static_cast<int32_t>(slot.lock_until_ms - now) > 0;
  portEXIT_CRITICAL(&g_auth_mux);
  if (locked) {
    sendError(req, 429, "too_many_attempts", "Слишком много неверных попыток, подождите 30 с");
    return false;
  }
  const bool ok = authHeaderMatches(req);
  portENTER_CRITICAL(&g_auth_mux);
  AuthSlot& s = slotFor(ip);
  if (ok) {
    s.failures = 0;
  } else if (++s.failures >= cfg::kAuthMaxFailures) {
    s.failures = 0;
    s.lock_until_ms = now + cfg::kAuthLockoutMs;
  }
  portEXIT_CRITICAL(&g_auth_mux);
  if (ok) return true;
  sys::diag().auth_failures++;
  sendError(req, 401, "unauthorized", "Неверный пароль оператора");
  return false;
}

void begin() {
  g_expected_auth = String("Basic ") + base64::encode(String(cfg::kAdminUser) + ":" + CW_ADMIN_PASSWORD);
  g_server.on("/", HTTP_GET, [](AsyncWebServerRequest* r) {
    serveEmbedded(r, "text/html; charset=utf-8", kIndexHtmlStart, kIndexHtmlEnd);
  });
  g_server.on("/app.js", HTTP_GET, [](AsyncWebServerRequest* r) {
    serveEmbedded(r, "application/javascript; charset=utf-8", kAppJsStart, kAppJsEnd);
  });
  g_server.on("/style.css", HTTP_GET, [](AsyncWebServerRequest* r) {
    serveEmbedded(r, "text/css; charset=utf-8", kStyleCssStart, kStyleCssEnd);
  });

  g_server.on("/health", HTTP_GET,
              [](AsyncWebServerRequest* r) { sendView(r, webjson::health); });
  g_server.on("/api/live", HTTP_GET,
              [](AsyncWebServerRequest* r) { sendView(r, webjson::live); });
  g_server.on("/api/status", HTTP_GET,
              [](AsyncWebServerRequest* r) { sendView(r, webjson::status); });
  g_server.on("/api/calibration", HTTP_GET,
              [](AsyncWebServerRequest* r) { sendView(r, webjson::calibration); });
  g_server.on("/api/temps", HTTP_GET,
              [](AsyncWebServerRequest* r) { sendView(r, webjson::temps); });
  g_server.on("/api/session", HTTP_GET, [](AsyncWebServerRequest* r) {
    sendView(r, [](JsonObject root) { webjson::sessionMeta(root, session::get()); });
  });
  g_server.on("/api/history", HTTP_GET, [](AsyncWebServerRequest* r) {
    size_t n = 300;
    if (r->hasParam("n")) {
      const long v = r->getParam("n")->value().toInt();
      n = v < 1 ? 1 : (v > static_cast<long>(cfg::kHistoryCapacity) ? cfg::kHistoryCapacity : v);
    }
    sendView(r, [n](JsonObject root) { webjson::history(root, n); });
  });
  g_server.on("/api/auth", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!requireAuth(r)) return;
    JsonDocument doc;
    sendJson(r, 200, doc);
  });

  registerControlRoutes(g_server);

  g_server.onNotFound([](AsyncWebServerRequest* r) {
    if (r->url().startsWith("/api/")) {
      sendError(r, 404, "not_found", "Неизвестный адрес API");
    } else {
      r->redirect("/");
    }
  });
  g_server.begin();
  log_i("HTTP server started on port 80");
}

}  // namespace web
