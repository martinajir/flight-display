# flight-display

Shows the aircraft flying near you on an **Elecrow CrowPanel ESP32-S3 5.79" e-paper**
(792×272, black/white). The highlighted aircraft gets a detailed panel (callsign, airline and
route if known, type/registration, altitude, speed, distance and direction), with a small
plane icon pointing along its track. Up to six aircraft are listed beside it, nearest
first, each showing its route (e.g. `LHR → NCE`) once known. Turn the knob to move through
the list, and click it to show the selected aircraft and its recent flight path on the
**radar map**. The top **MENU** button jumps back to the nearest aircraft in either view,
and the bottom **EXIT** button switches between the list and the radar.

## Hardware

| | |
|---|---|
| Board | Elecrow CrowPanel ESP32 5.79" E-paper HMI (DIS08792E), ESP32-S3-WROOM-1-N8R8 |
| Memory | 8 MB flash, 8 MB octal (OPI) PSRAM |
| Panel | 792×272 B/W, two cascaded SSD1683 controllers, driven by GxEPD2 `GxEPD2_579_GDEY0579T93` |
| USB | USB-C → **CH340** USB-UART bridge → UART0 (not native USB CDC) |

Pins (from Elecrow schematics V1.0–V1.3 and vendor examples; see `include/pins.h`):
EPD power enable GPIO7 (driven HIGH at boot), CS 45, DC 46, RST 47, BUSY 48, SCK 12, MOSI 11.

## Data sources and credits

| Source | Used for | Limits respected by the firmware |
|---|---|---|
| [adsb.fi](https://adsb.fi) open data (`/api/v3/lat/{lat}/lon/{lon}/dist/{nm}`) | Primary aircraft positions | Public limit 1 req/s; we poll every 30 s. 4xx/429 responses back off and obey `Retry-After`. Personal, non-commercial use only; adsb.fi must be credited. |
| [adsb.lol](https://adsb.lol) (`/v2/point/{lat}/{lon}/{nm}`) | Fallback only while adsb.fi is failing | Keyless quota is 500 requests/day/IP. The firmware spaces fallback calls by at least 86400 s ÷ `ADSBLOL_DAILY_BUDGET` (default 400 → one call every 216 s or more). Data is ODbL. |
| [adsbdb.com](https://www.adsbdb.com) (`/v0/callsign/{callsign}`) | Route and airline for the overhead card and overview list (alert first, then highlight) | At most one new lookup after each poll, so a full list fills in over a few polls. Hits are cached for 12 h and "unknown callsign" misses for 6 h (misses are not retried). Failures back off from 2 min (or `Retry-After`). Route data is crowd-sourced and may be wrong. |
| [AirLabs](https://airlabs.co/docs/flight) (`/api/v9/flight?flight_icao=...`) | Optional departure and arrival times for the aircraft shown in detail | Personal use, API key required. At most 30 requests per UTC day per device and at least 2 minutes between requests. |

The screen footer always credits the source of the data currently shown
(`Data: adsb.fi` or `Data: adsb.lol (ODbL)`, plus `Routes: adsbdb.com` when a route is shown).

The APIs take a whole number of nautical miles, so the firmware queries
`ceil(15 km / 1.852)` = 9 NM and then applies the exact 15 km radius on the device.

## What it does

- Polls every 30 s. Drops aircraft that are on the ground, have no or an invalid position,
  or whose position is more than 60 s old. Keeps the ones within the exact radius and sorts
  them by great-circle distance.
- Redraws only when the content changes, plus at least every 5 minutes. Uses GxEPD2 partial
  refresh, with a full refresh on the first draw and every 20 updates to clear ghosting.
- **Clear skies** (a valid response with no aircraft) is shown differently from a failure.
  If no fresh data arrives for 2 minutes, the last good snapshot stays on screen with a
  black **STALE** banner showing when it was fetched and why it's stale (for example
  `adsb.fi: HTTP 503` or `Wi-Fi down`).
- Wi-Fi reconnects automatically, with backoff. The first retry after a failed connect
  comes after 10 s. The clock syncs over NTP for the `Updated HH:MM` footer, the STALE
  banner and the optional AirLabs request budget.
- HTTPS traffic is encrypted, but **server certificates are not verified**
  (`WiFiClientSecure::setInsecure()`). This is a deliberate trade-off for simplicity:
  anyone who can intercept the board's traffic, such as a hostile network or router,
  could impersonate the APIs and show fake flights. If you set `ADSBLOL_API_KEY`, the key
  is sent to adsb.lol without checking the server's identity, so it could be captured
  that way. The same applies to `AIRLABS_API_KEY` when contacting AirLabs.

### Optional departure and arrival times

Get an [AirLabs API key](https://airlabs.co/account) and set
`#define AIRLABS_API_KEY "your-key"` in the gitignored `include/secrets.h`, then rebuild
and flash. Leave the key empty or unset to make no requests and show no times.

The overview and radar hero panels and the overhead card show `Dep` and `Arr` in the
display's local time zone (`TZ_INFO`), converted from AirLabs' UTC timestamps
(`*_ts`, else `*_utc`). AirLabs' airport-local strings (`dep_time`, `arr_time`) carry no
offset, so they are never shown; a response with no UTC-based times counts as a miss.
If AirLabs returns estimated (`e`) or actual (`a`) times or a delay (`+15m`), the panel
shows those too. The footer credits AirLabs when times are shown.

Only the on-screen hero is queried, by its ADS-B callsign (`flight_icao`); list rows never
trigger a lookup. AirLabs returns its closest match by flight number, so coverage and match
accuracy can vary. Results and misses are cached in memory for six hours (hits last until
the reported arrival, bounded to 30 minutes–12 hours). Missing times
do not trigger retries within that window. Requests back off on errors and rate limits,
and serial `[times]` lines show results and the day's usage, never the key.

The daily counter is committed to flash before each attempt, so restarts and failures
cannot bypass it. It resets at UTC midnight without carrying unused calls forward.
The cap of 30/day uses at most 930 requests in a 31-day calendar month; set
`AIRLABS_DAILY_BUDGET` from 0 to 30 to reduce or disable it. Use a dedicated key for
one display, or divide the budget across all devices and other uses of the same key.

### Overview list

Each row shows the route as IATA codes with a small arrow (`LHR → NCE`), then the type,
altitude and distance. Until a route is known, or if adsbdb doesn't know the callsign, the
row shows the callsign instead (or the registration or ICAO hex if there is no callsign).
The highlighted row is inverted.

### Radar map

Turn the knob up or down (GPIO6 / GPIO4) in either view to move the highlight. The overview
inverts the selected row and scrolls the six visible rows as needed. Selection wraps at the
ends of the list and follows the aircraft by its ICAO hex across polls. If it disappears,
the nearest aircraft takes its place.

Click the knob (GPIO5) to open the radar with the current highlight, or click it again to
return to the overview. **EXIT** (the bottom button, GPIO1) also switches between the two views
in either direction, keeping the highlight. **MENU** (the top button, GPIO2)
highlights the nearest aircraft and stays in the current view (list or radar). The display
starts on the overview after a reset. Input caught during a fetch is applied before the next
redraw. Refreshes are partial except for the periodic full refresh and overhead card transitions.

- North is up. Your location is the cross in the centre. The rings mark half the radius
  and the full radius, and each is labelled (e.g. `7.5 km` and `15 km`).
- Every aircraft within the radius (up to 40) is drawn as a small plane rotated to its
  track, placed by its bearing and distance from you. An aircraft with no track reported
  is a small ringed dot.
- The highlighted aircraft is larger and circled. Its callsign, route, type, altitude, speed,
  distance and direction are in a compact panel on the right, with the four values in a
  2x2 grid.
- When its route is known, a dashed line runs from it towards its destination airport,
  ending in an arrowhead and the airport code (e.g. `NCE`). An airport within the radius
  is marked at its position; a farther one where that line meets the outer ring. The
  airport's position comes from the same adsbdb lookup; no extra requests.
- Its flight path is drawn under the planes as dots joined by a dotted line: one dot per
  poll in which it moved, up to the last 12 (about 6 minutes at 30 s polls). The path is
  built on the board from each successful poll, so it starts empty after a reset and only
  covers the time the aircraft has been within the radius. Paths of aircraft not seen for
  5 minutes are dropped.
- The STALE banner and footer span only the panel, leaving the radar the full height.
- While the map is showing it redraws whenever an aircraft moves by about a pixel, so with
  traffic about once per poll (30 s). The overview also redraws when the highlighted row
  or selected plane's heading changes, independently of radar positions.
- Beneath the radar is a basemap of your area. It fills a 500 px wide area with the radar
  centred in it, at the radar's scale, so it also shows the land east and west of the outer
  ring (aircraft are still only fetched within the radius). It shows coastline, major rivers and large water
  areas (wide river banks, lakes, reservoirs) as solid lines, motorways dotted, and airports as small
  diamonds with their IATA code. Airfields with only an ICAO code are shown only where there
  is no IATA airport in range. Major rivers are named rivers at least one radar radius long
  within the map area. Trunk roads are left out because they cluttered the radar at 30 km.
  Airport labels are omitted if they would not fit inside the map area.
- The basemap is generated at build time for your `HOME_LAT`, `HOME_LON` and `RADIUS_KM`
  (see "Build-time basemap"); the board makes no map requests. Set `SHOW_BASEMAP` to `0`
  in `include/secrets.h` to hide it and skip the fetch.
- Basemap data &copy; [OpenStreetMap contributors](https://www.openstreetmap.org/copyright),
  available under the [ODbL](https://opendatacommons.org/licenses/odbl/1-0/), fetched via
  the [Overpass API](https://wiki.openstreetmap.org/wiki/Overpass_API). The radar footer
  shows "© OpenStreetMap contributors" when the map is drawn.

### Overhead alert

The nearest airborne aircraft within **2 km** of home and reporting an altitude
**below 3,000 ft** opens a full-screen **OVERHEAD** card from either view. It shows
the callsign, airline, route with cities where known, type, registration, altitude,
speed, distance and bearing. The alert gets priority for the existing route lookup
slot; if no route is known, the card still shows the aircraft details.

The card follows that aircraft until a poll no longer confirms it is nearby (or the
last qualifying data goes stale), and stays up for at least 10 seconds unless dismissed.
Press MENU, EXIT or the knob, or turn the knob, to dismiss it without changing views.
Manual dismissal highlights the alert aircraft if still listed; automatic dismissal
keeps the previous selection. That ICAO hex cannot trigger again for 10 minutes after
dismissal. Entering and leaving the card use full refreshes. Polling still runs every
30 seconds, so fast passes between polls may not be seen.

Override `OVERHEAD_DISTANCE_KM`, `OVERHEAD_ALTITUDE_FT`, `OVERHEAD_MIN_DISPLAY_S` and
`OVERHEAD_COOLDOWN_S` in `include/secrets.h` as needed.

Out of scope: battery/deep sleep, aircraft silhouettes, OTA.

## Setup (Windows)

1. Install [VS Code](https://code.visualstudio.com/) with the **PlatformIO IDE** extension,
   or PlatformIO Core (`pip install platformio`). The commands below assume `pio` is on PATH.
   If you only have the VS Code extension, run them from a **PlatformIO Core CLI** terminal,
   or use `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`.
2. Install the **CH340 driver** if the board does not appear as a COM port
   (Windows 10/11 usually installs it automatically).
3. Create your private settings file (gitignored) and edit it:

   ```powershell
   copy include\secrets.example.h include\secrets.h
   notepad include\secrets.h
   ```

   Set `WIFI_SSID`, `WIFI_PASSWORD` (2.4 GHz network), `HOME_LAT`, `HOME_LON`.
   Optional overrides: `TZ_INFO` (POSIX time zone, e.g. `"GMT0BST,M3.5.0/1,M10.5.0"`),
   `RADIUS_KM`, `POLL_INTERVAL_S`, `DISPLAY_ROTATION`, `ADSBLOL_API_KEY` +
   `ADSBLOL_DAILY_BUDGET`. Defaults are in `include/config.h`. The adsb.lol key is sent
   without server identity verification; see "What it does".

## Build, flash, monitor

```powershell
pio run -e crowpanel                          # build
pio device list                               # find the board's COM port (e.g. COM5, "USB-SERIAL CH340")
pio run -e crowpanel -t upload --upload-port COM5
pio device monitor -e crowpanel --port COM5   # 115200 baud; Ctrl+C to exit
```

### Build-time basemap

`scripts/basemap.py` runs before each `crowpanel` build (never for `pio test -e native`, IDE
IntelliSense updates or `-t clean`). It reads `HOME_LAT`, `HOME_LON` and `RADIUS_KM` from
`include/secrets.h` (the radius falls back to `include/config.h`). The public Overpass API is
a busy shared service, so the script contacts it only when it has no download for your
location and radius. That first download is one query, typically 40 MB and over a minute for
a 30 km radius over a large city. The script then clips the data to the map area, merges dual
carriageways and river banks, simplifies the lines to under a pixel, and writes the result to
`.pio/basemap/include/basemap_data.h` (about 15 KB of flash for a large city at 30 km).

Downloads are kept in one per-user folder, `%USERPROFILE%\.cache\flight-display\basemap`
(`~/.cache/flight-display/basemap` elsewhere; set `BASEMAP_CACHE_DIR` to move it), shared by
every clone and worktree. They never expire, and only a new location or radius downloads
again. Nothing is committed, since it reveals your location.

| Environment variable | Effect |
|---|---|
| `BASEMAP_OFFLINE=1` | Never contact Overpass: use the cached map, or build without one. Use this for builds that only check the code compiles. |
| `BASEMAP_REFRESH=1` | Download this location again, for example after OpenStreetMap or the query changed. Deleting the cache folder does the same for every location. |
| `BASEMAP_CACHE_DIR` | Where downloads are cached. |

For example, a verification build that never calls the API:

```powershell
$env:BASEMAP_OFFLINE = "1"; pio run -e crowpanel
```

While Overpass is busy (HTTP 429/502/503/504) the script retries twice, after 20 s and 60 s.
If the fetch still fails, the build succeeds anyway with no map, and shows a boxed
`basemap: WARNING` plus a compiler `#warning`. Builds in the next hour do not try again
unless `BASEMAP_REFRESH=1` is set. Server load is shown at <https://overpass-api.de/api/status>.

If the upload can't connect: hold **BOOT**, tap **RESET**, release **BOOT**, then upload
again. Press **RESET** after flashing.

## What you should see

1. Serial log: `[boot] flight-display 0.1.0, PSRAM 8388608 bytes` (a PSRAM size around 8 MB
   confirms the OPI PSRAM setting), then
   `[boot] radius 15.0 km (query 9 NM), poll 30 s, adsb.lol fallback every >= 216 s`.
2. The panel does a full refresh and shows **Connecting to Wi-Fi**, then
   **Looking for aircraft**.
3. `[wifi] connected, IP ...`, then every 30 s a line like
   `[fetch] adsb.fi: 23 raw, 4 in 15.0 km (ground 2, no-pos 1, stale 0, outside 16)`
   followed by the nearest aircraft, and `[route] BAW123: British Airways LHR -> NCE`
   (or `unknown`).
4. The panel shows the highlighted aircraft on the left and the list on the right. Over
   the next few polls the rows switch from callsigns to routes such as `LHR → NCE`, one per
   poll (each with a `[route] ...` log line). The
   footer shows `Data: adsb.fi | Routes: adsbdb.com` and `Updated HH:MM`. With nothing
   nearby it shows **Clear skies**.
5. Turn the knob to select a different row (`[ui] knob down -> highlight ...` or
   `[ui] knob up -> highlight ...`). Click to see `[ui] knob click -> map view (highlight: ...)`
   and confirm that the same aircraft is circled. After a few polls a dotted path trails
   behind it. Press **EXIT** for `[ui] exit -> overview view (highlight: ...)`, with the same
   row still inverted. Press **MENU**: the log shows `[ui] menu -> nearest: ... (overview view)`
   and the first row is inverted. Click the knob for the radar, turn to another plane, then
   press **MENU** again for `[ui] menu -> nearest: ... (map view)` with the nearest plane
   circled. Click the knob again for `[ui] knob click -> overview view (highlight: ...)`.
6. Unplug the router or block the APIs: after about 2 minutes a black **STALE** banner
   appears over the last data. If adsb.fi fails while the network is up, the log shows
   `adsb.lol` fetches, at most once per 216 s by default.
7. When a low aircraft passes nearby, look for `[alert] overhead <ident> (<hex>): <distance> km, <altitude> ft`
   and `[epd] full refresh`. Check the card details and press a control to see
   `[ui] overhead dismissed -> <map|overview> view (highlight: <ident>)`. For a later pass,
   let it clear on its own: `[alert] overhead cleared -> <map|overview> view (no longer confirmed)`.
   Both dismissals should do a full refresh, and the same hex should not re-alert within 10 minutes.

**Troubleshooting**
- If the image is upside down, set `#define DISPLAY_ROTATION 2` in `include/secrets.h`.
- Panel stays blank but the serial log runs: the display isn't responding. Check the board revision against `include/pins.h` (GPIO7 must power the panel).
- `[fetch] adsb.fi failed (adsb.fi: connect failed)` on every poll: DNS or TCP can't
  reach the server, so check internet access.
- `... TLS error -0x....` (the log also shows `[tls] ... mbedtls error -0x....`): the TLS
  handshake failed. This is often a captive portal or a network that blocks the site.
- Pressing MENU or EXIT does nothing: check whether the log shows `[ui] menu ...` or
  `[ui] exit ...`. Each press
  should log exactly one line. If one press switches twice, or quick presses are missed,
  adjust `kDebounceMs` (40 ms) in `src/main.cpp`.
- The flight path only grows while the circled aircraft keeps reporting new positions;
  a hovering or slow aircraft may show just a dot or two.
- Some ghosting of the previous view after switching is normal with partial refresh; the
  periodic full refresh clears it.
- `[E][WiFiClient.cpp:...] setSocketOption(): fail on 0, errno: 9` is a harmless log line
  from the ESP32 Arduino core's HTTPS client. Requests still work.

## Tests

Hardware-independent logic (parsing, geography, filtering, route cache, rate limiting,
screen model, radar projection, plane icon rotation and flight-path trails) lives in `lib/flight_core` and has host unit tests:

```powershell
pio test -e native
```

This needs a host C++17 compiler (`gcc`/`g++` on PATH, e.g. from MSYS2 or WinLibs).

The basemap generator's projection, clipping and simplification have Python tests:

```powershell
%USERPROFILE%\.platformio\penv\Scripts\python.exe -m unittest discover -s scripts
```

## Layout

```
platformio.ini             crowpanel (ESP32-S3) + native test environments
include/config.h           defaults; include/secrets.h (gitignored) overrides
include/pins.h             CrowPanel pin map
src/main.cpp               setup/loop: polling, fallback, route lookup, redraw decisions
src/net.*                  Wi-Fi, NTP, HTTPS GET (encrypted, certificates not verified)
src/display.*              GxEPD2 + U8g2 rendering
scripts/basemap.py         build-time OpenStreetMap basemap generator (+ test_basemap.py)
lib/flight_core/           portable logic (unit tested)
test/test_core/            native unit tests
```
