#include "net.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "config.h"
#include "fd_scheduler.h"

namespace net {

namespace {
constexpr char kUserAgent[] = "flight-display/" FIRMWARE_VERSION " (+https://github.com/martinajir/flight-display)";
// A failed association (status 4, WL_CONNECT_FAILED, sometimes seen on the first attempt after
// boot) is not retried by auto-reconnect, so retry soon, then back off to 5 min.
constexpr uint32_t kFirstRetryMs = 10000;
uint32_t lastBeginMs = 0;
uint32_t retryDelayMs = kFirstRetryMs;
bool wasConnected = false;
}  // namespace

void begin() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("flight-display");
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastBeginMs = millis();
  configTzTime(TZ_INFO, "pool.ntp.org", "time.google.com");
}

void maintain() {
  const uint32_t now = millis();
  if (WiFi.status() == WL_CONNECTED) {
    if (!wasConnected) {
      Serial.printf("[wifi] connected, IP %s, RSSI %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
      wasConnected = true;
    }
    retryDelayMs = kFirstRetryMs;
    return;
  }
  if (wasConnected) {
    Serial.println("[wifi] connection lost");
    wasConnected = false;
  }
  // Auto-reconnect usually recovers on its own; if not, restart the association with backoff.
  if (now - lastBeginMs >= retryDelayMs) {
    Serial.printf("[wifi] reconnecting (status %d)\n", static_cast<int>(WiFi.status()));
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    lastBeginMs = now;
    retryDelayMs = retryDelayMs >= 300000 ? 300000 : retryDelayMs * 2;
  }
}

bool wifiConnected() { return WiFi.status() == WL_CONNECTED; }

bool timeValid() { return time(nullptr) > 1700000000; }

int64_t epochNow() { return timeValid() ? static_cast<int64_t>(time(nullptr)) : 0; }

void localHHMM(char out[6]) {
  out[0] = '\0';
  if (!timeValid()) return;
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  strftime(out, 6, "%H:%M", &lt);
}

int localDate() {
  const time_t t = static_cast<time_t>(epochNow());
  struct tm lt;
  if (!t || !localtime_r(&t, &lt)) return 0;
  return (lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday;
}

HttpResult httpsGet(const char* url, const char* apiKey) {
  // Encrypted, but the server certificate is NOT verified (user's choice): anyone able to
  // intercept the connection could impersonate the API. See README "HTTPS".
  static WiFiClientSecure client;
  client.setInsecure();

  HttpResult res;
  HTTPClient http;
  http.setReuse(false);
  http.setConnectTimeout(10000);
  http.setTimeout(15000);
  http.setUserAgent(kUserAgent);
  if (!http.begin(client, url)) {
    strlcpy(res.error, "bad URL", sizeof(res.error));
    res.status = -1;
    return res;
  }
  http.addHeader("Accept", "application/json");
  if (apiKey && *apiKey) http.addHeader("x-api-key", apiKey);
  static const char* kHeaders[] = {"Retry-After"};
  http.collectHeaders(kHeaders, 1);

  res.status = http.GET();
  if (res.status <= 0) {
    // HTTPClient reports every DNS/TCP/TLS setup failure as "connection refused";
    // the TLS layer's error code distinguishes a handshake failure from a connect failure.
    char tlsMsg[8];
    const int tlsErr = client.lastError(tlsMsg, sizeof(tlsMsg));
    if (res.status == HTTPC_ERROR_CONNECTION_REFUSED && tlsErr < -1) {
      snprintf(res.error, sizeof(res.error), "TLS error -0x%04X", -tlsErr);
    } else if (res.status == HTTPC_ERROR_CONNECTION_REFUSED) {
      strlcpy(res.error, "connect failed", sizeof(res.error));  // DNS or TCP
    } else {
      strlcpy(res.error, HTTPClient::errorToString(res.status).c_str(), sizeof(res.error));
    }
    if (tlsErr) Serial.printf("[tls] %.*s: mbedtls error -0x%04X\n", static_cast<int>(strcspn(url, "?")), url,
                              -tlsErr);
    http.end();
    return res;
  }
  if (http.hasHeader("Retry-After")) {
    fd::parseRetryAfter(http.header("Retry-After").c_str(), epochNow(), res.retryAfterMs);
  }
  // HTTP/1.1 (adsb.lol rejects 1.0); getString() handles chunked bodies. Large
  // allocations land in PSRAM, and a truncated body simply fails to parse.
  res.body = http.getString();
  http.end();
  return res;
}

}  // namespace net
