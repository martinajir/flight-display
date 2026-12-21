#pragma once
// Build-time configuration. Private values (Wi-Fi, location, API key) live in
// include/secrets.h (gitignored); copy include/secrets.example.h to create it.
// Any setting below can be overridden by defining it in secrets.h.

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Missing include/secrets.h - copy include/secrets.example.h to include/secrets.h and edit it."
#endif

#if !defined(WIFI_SSID) || !defined(WIFI_PASSWORD) || !defined(HOME_LAT) || !defined(HOME_LON)
#error "include/secrets.h must define WIFI_SSID, WIFI_PASSWORD, HOME_LAT and HOME_LON."
#endif

#ifndef RADIUS_KM
#define RADIUS_KM 15.0  // exact radius enforced locally (API query rounds up to whole NM)
#endif

#ifndef SHOW_BASEMAP
#define SHOW_BASEMAP 1  // OpenStreetMap basemap generated at build time (scripts/basemap.py)
#endif

#ifndef POLL_INTERVAL_S
#define POLL_INTERVAL_S 30  // adsb.fi allows 1 req/s; minimum enforced is 5 s
#endif

#ifndef OVERHEAD_DISTANCE_KM
#define OVERHEAD_DISTANCE_KM 2.0
#endif
#ifndef OVERHEAD_ALTITUDE_FT
#define OVERHEAD_ALTITUDE_FT 3000
#endif
#ifndef OVERHEAD_MIN_DISPLAY_S
#define OVERHEAD_MIN_DISPLAY_S 10
#endif
#ifndef OVERHEAD_COOLDOWN_S
#define OVERHEAD_COOLDOWN_S 600
#endif

#ifndef TZ_INFO
#define TZ_INFO "UTC0"  // POSIX TZ string, e.g. "GMT0BST,M3.5.0/1,M10.5.0" or "CET-1CEST,M3.5.0,M10.5.0/3"
#endif

#ifndef DISPLAY_ROTATION
#define DISPLAY_ROTATION 0  // 0 = landscape; use 2 if the image is upside down
#endif

#ifndef ADSBLOL_API_KEY
#define ADSBLOL_API_KEY ""
#endif
#ifndef ADSBLOL_DAILY_BUDGET
// adsb.lol keyless quota is 500/day/IP; keep a margin. 0 disables the fallback.
#define ADSBLOL_DAILY_BUDGET 400
#endif

#ifndef AIRLABS_API_KEY
#define AIRLABS_API_KEY ""
#endif
#ifndef AIRLABS_DAILY_BUDGET
#define AIRLABS_DAILY_BUDGET 30  // UTC day; 0 disables times, never raised above 30
#endif

#define FIRMWARE_VERSION "0.1.0"