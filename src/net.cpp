#include "net.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "config.h"
#include "fd_scheduler.h"

// Root CA bundle embedded by board_build.embed_files (see tools/gen_crt_bundle.py).
extern const uint8_t rootca_crt_bundle_start[] asm("_binary_data_cert_x509_crt_bundle_bin_start");

namespace net {

namespace {
constexpr char kUserAgent[] = "flight-display/" FIRMWARE_VERSION " (+https://github.com/martinajir/flight-display)";
uint32_t lastConnectedMs = 0;
uint32_t lastBeginMs = 0;
uint32_t retryDelayMs = 30000;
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
    lastConnectedMs = now;
    retryDelayMs = 30000;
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

HttpResult httpsGet(const char* url, const char* apiKey) {
  static WiFiClientSecure client;
  static bool bundleSet = false;
  if (!bundleSet) {
    client.setCACertBundle(rootca_crt_bundle_start);
    bundleSet = true;
  }
  client.setTimeout(15);  // seconds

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
    strlcpy(res.error, HTTPClient::errorToString(res.status).c_str(), sizeof(res.error));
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
