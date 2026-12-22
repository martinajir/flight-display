#pragma once

#include <Arduino.h>

namespace net {

// Starts Wi-Fi (station mode, auto-reconnect) and SNTP with the configured time zone.
void begin();
// Call every loop: re-issues WiFi.begin() with backoff if the link stays down.
void maintain();
bool wifiConnected();
// True once SNTP has set a plausible wall-clock time (used for the "Updated HH:MM" footer).
bool timeValid();
int64_t epochNow();  // Unix seconds, 0 if unknown
// Local "HH:MM", or "" if time is not valid yet.
void localHHMM(char out[6]);
int localDate();  // Local YYYYMMDD, 0 before the clock is set.

struct HttpResult {
  int status = 0;            // HTTP status, or <= 0 for a transport error
  uint32_t retryAfterMs = 0; // from Retry-After, 0 if absent/unparsable
  char error[32] = "";       // short description of a transport failure
  String body;
};

// HTTPS GET (HTTP/1.1). Encrypted, but the server certificate is not verified.
HttpResult httpsGet(const char* url, const char* apiKey);

}  // namespace net
