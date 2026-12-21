#pragma once
// Private local settings. Copy this file to include/secrets.h (which is gitignored)
// and fill in your values:
//
//   copy include\secrets.example.h include\secrets.h
//
// Never commit include/secrets.h.

// ---- Wi-Fi (2.4 GHz only; the ESP32-S3 has no 5 GHz radio) ----
#define WIFI_SSID "your-wifi-name"
#define WIFI_PASSWORD "your-wifi-password"

// ---- Location to watch (decimal degrees, WGS84) ----
// Example values are central London; replace with your own.
#define HOME_LAT 51.5074
#define HOME_LON -0.1278

// ---- Optional overrides of include/config.h defaults ----
// #define RADIUS_KM 15.0
// #define SHOW_BASEMAP 0                          // no OpenStreetMap basemap (skips the build-time fetch)
// #define POLL_INTERVAL_S 30
// #define TZ_INFO "GMT0BST,M3.5.0/1,M10.5.0"   // POSIX TZ string for your time zone
// #define DISPLAY_ROTATION 0                     // 0 or 2 (180 degrees) for landscape

// ---- Optional adsb.lol API key (fallback source) ----
// Keyless use is limited to 500 requests/day per IP. With a free key, raise the
// fallback budget accordingly (stay below the quota of your key tier).
// #define ADSBLOL_API_KEY "your-key"
// #define ADSBLOL_DAILY_BUDGET 900

// ---- Optional AirLabs flight times (personal use) ----
// #define AIRLABS_API_KEY "your-airlabs-key"
// #define AIRLABS_DAILY_BUDGET 30
