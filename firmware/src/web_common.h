// Shared helpers for HTTP handlers.
#pragma once

#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>

namespace web {

// Sends {"ok":false,"error":code,"message":message}.
void sendError(AsyncWebServerRequest* req, int status, const char* code, const char* message);

// Sends {"ok":true} merged with the given document.
void sendJson(AsyncWebServerRequest* req, int status, JsonDocument& doc);

// HTTP Basic auth for control endpoints, with lockout after repeated failures.
// Sends the error response itself and returns false when not authorized.
// No WWW-Authenticate header is sent, so browsers do not pop up a dialog.
bool requireAuth(AsyncWebServerRequest* req);

// Registers POST control handlers and the session archive endpoints.
void registerControlRoutes(AsyncWebServer& server);

}  // namespace web
