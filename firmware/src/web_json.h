// JSON views for the HTTP API (schema documented in docs/protocol.md).
#pragma once

#include <ArduinoJson.h>

#include <cstddef>

#include "session.h"

namespace webjson {

// ArduinoJson 7.2 stores const char* / const char[N] values BY POINTER. Async
// responses are serialized after the handler returns, so every string that is
// not a literal or a permanent global must be copied into the document.
inline JsonString copied(const char* s) { return JsonString(s ? s : "", JsonString::Copied); }

void live(JsonObject root);
void history(JsonObject root, size_t n);
void status(JsonObject root);
void calibration(JsonObject root);
void temps(JsonObject root);
void sessionMeta(JsonObject obj, const session::Meta& m);
void health(JsonObject root);

}  // namespace webjson
