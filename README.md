# flight-display

Shows aircraft flying near you on an **Elecrow CrowPanel ESP32-S3 5.79" e-paper display**
(792×272, black/white). For the highlighted aircraft, the detail panel shows the callsign,
airline and route if known, type, registration, altitude, speed, distance and direction.
A small plane icon points along its track. The list beside the panel shows up to six
aircraft, nearest first, with their routes when known.

Turn the knob to move through the list, and click it to switch between the list and the
radar map. Press **EXIT** to cycle through the overview, radar map and daily stats. The
top **MENU** button selects the nearest aircraft without changing screens.

![Flight list screen photo](photos/flight-list-crop.jpg)
![Flight map screen photo](photos/flight-map-crop.jpg)
![Daily stats screen photo](photos/daily-stat-crop.jpg)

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
| [adsb.fi](https://adsb.fi) open data (`/api/v3/lat/{lat}/lon/{lon}/dist/{nm}`) | Primary aircraft positions | Public limit 1 req/s; we poll every 30 s. On 4xx/429, the firmware backs off and obeys `Retry-After`. Personal, non-commercial use only; adsb.fi must be credited. |
| [adsb.lol](https://adsb.lol) (`/v2/point/{lat}/{lon}/{nm}`) | Fallback only while adsb.fi is failing | Keyless quota is 500 requests/day/IP. The firmware spaces fallback calls by at least 86400 s ÷ `ADSBLOL_DAILY_BUDGET` (default 400 → one call every 216 s or more). Data is ODbL. |
| [adsbdb.com](https://www.adsbdb.com) (`/v0/callsign/{callsign}`) | Route and airline for the overhead card, overview list and daily stats (alert first, then highlight) | At most one new lookup after each poll, so a full list fills in over a few polls. Hits are cached for 12 h and "unknown callsign" misses for 6 h (misses are not retried). Failures back off from 2 min (or `Retry-After`). Route data is crowd-sourced and may be wrong. |
| [AirLabs](https://airlabs.co/docs/flight) (`/api/v9/flight?flight_iata=...`) | Optional departure and arrival times for a plane you select with the knob or MENU | Personal use, API key required. At most 30 requests per UTC day per device and at least 2 minutes between requests. |

The screen footer always credits the source of the data currently shown
(`Data: adsb.fi` or `Data: adsb.lol (ODbL)`, plus `Routes: adsbdb.com` when a route is shown).

The APIs take a whole number of nautical miles, so the firmware queries
`ceil(15 km / 1.852)` = 9 NM and then applies the exact 15 km radius on the device.

## What it does

- Polls every 30 s. Keeps airborne aircraft within the exact radius that report a valid
  position no more than 60 s old, and sorts them by great-circle distance.
- Redraws when the content changes and at least every 5 minutes. Uses GxEPD2 partial
  refresh, with a full refresh on the first draw and every 20 updates to clear ghosting.
- A valid response with no aircraft shows **Clear skies**. If no fresh data arrives for
  2 minutes, the last good snapshot stays on screen. A black **STALE** banner shows when
  it was fetched and why it's stale (for example `adsb.fi: HTTP 503` or `Wi-Fi down`).
- Wi-Fi reconnects automatically, with backoff. The first retry after a failed connect
  comes after 10 s. The clock syncs over NTP for the `Updated HH:MM` footer, the STALE
  banner, daily stats rollover and the optional AirLabs request budget.
- The board encrypts HTTPS traffic but, for simplicity, **doesn't verify server certificates**
  (`WiFiClientSecure::setInsecure()`). Someone who intercepts the board's traffic, such as
  through a hostile network or router, could impersonate an API and show fake flights.
  If you configure `ADSBLOL_API_KEY` for adsb.lol or `AIRLABS_API_KEY` for AirLabs, someone
  who impersonates the server could capture the key too.

### Optional departure and arrival times

Set `#define AIRLABS_API_KEY "your-key"` ([free key](https://airlabs.co/account)) in the
gitignored `include/secrets.h` and reflash. Leave it unset to disable the lookup.
After you pick a plane with the knob or MENU, the firmware looks it up by the IATA flight
number (`flight_iata`) from its adsbdb route, such as `BA905` for `BAW905U`. The hero
panels then show its scheduled `Dep`/`Arr` times in each airport's local time. Until
adsbdb knows the route and its IATA flight number, the firmware skips the lookup without
spending a call. The default nearest highlight and the overhead card never trigger a
lookup or show times. A selection lasts until that plane leaves.

The firmware caches results and misses for 6 h, waits at least 2 minutes between lookups,
and backs off on errors or rate limits (1 h on 429). `AIRLABS_DAILY_BUDGET` defaults to
30 requests per UTC day, which is also the maximum. That's at most 930 in a month, below
the free limit of 1,000. The firmware tracks usage in flash so restarts can't reset the
budget. Unused calls don't carry over. Serial `[times]` lines show each result and the
day's count.

### Overview list

Each row shows the route as IATA codes with a small arrow (`<origin> → <destination>`),
then the type, altitude and distance. The row shows the callsign until the firmware
finds a route, or if adsbdb can't match the callsign. Without a callsign, it shows the
registration or ICAO hex.
The highlighted row is inverted.

### Radar map

Turn the knob up or down (GPIO6 / GPIO4) in the overview or radar to move the highlight. The overview
inverts the selected row and scrolls the six visible rows as needed. Selection wraps at the
ends of the list and follows the aircraft by its ICAO hex across polls. If it disappears,
the nearest aircraft takes its place.

Clicking the knob (GPIO5) only switches between the overview and the radar; it never opens
daily stats, and a click there goes back to the overview. Press **EXIT** (the bottom
button, GPIO1) to cycle overview → radar → daily stats → overview. Both controls keep the
highlight. **MENU** (the top
button, GPIO2) selects the nearest aircraft without changing screens. On daily stats,
turning the knob does nothing and **MENU** resets the selection for the next aircraft view. The display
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
  ending in an arrowhead and the airport code. The radar marks an airport inside the
  radius at its position, or a farther one where the line meets the outer ring. The
  airport's position comes from the same adsbdb lookup; no extra requests.
- Its flight path is drawn under the planes as dots joined by a dotted line: one dot per
  poll in which it moved, up to the last 12 (about 6 minutes at 30 s polls). The path is
  built on the board from each successful poll, so it starts empty after a reset and only
  covers the time the aircraft has been within the radius. Paths of aircraft not seen for
  5 minutes are dropped.
- The STALE banner and footer span only the panel, leaving the radar the full height.
- The radar redraws whenever an aircraft moves by about a pixel, roughly once per poll
  (30 s) when there's traffic. The overview also redraws when the highlighted row
  or selected plane's heading changes, independently of radar positions.
- The basemap sits behind the radar, centred on it at the same scale. The map is 500 px
  wide, so it shows land east and west of the outer ring. The board still fetches aircraft
  only within the radius. Solid lines mark coastline, major rivers and large water areas
  (wide river banks, lakes, reservoirs). Dotted lines mark motorways. Airports appear as
  small diamonds, with IATA codes where the labels fit inside the map. ICAO-only airfields
  appear only when no IATA airport is in range. Major rivers are named rivers at least one
  radar radius long within the map area. Trunk roads are left out because they cluttered
  the radar at 30 km.
- The build generates the basemap for your `HOME_LAT`, `HOME_LON` and `RADIUS_KM`
  (see "Build-time basemap"). The board makes no map requests. Set `SHOW_BASEMAP` to `0`
  in `include/secrets.h` to hide the map and skip the fetch.
- Basemap data &copy; [OpenStreetMap contributors](https://www.openstreetmap.org/copyright),
  available under the [ODbL](https://opendatacommons.org/licenses/odbl/1-0/), fetched via
  the [Overpass API](https://wiki.openstreetmap.org/wiki/Overpass_API). The bottom-left
  corner of the map shows "© OpenStreetMap contributors" when the map is drawn.

### Daily stats

The header shows the number of unique airborne aircraft seen within the configured radius,
by hex ID. The screen ranks the top five airlines, ICAO aircraft types, origin airports
and destination airports by unique aircraft. The board counts airlines by callsign prefix
and shows the adsbdb name (e.g. `British Airways`) once it knows a route, or the prefix
until then. Origins and destinations are IATA codes (ICAO if there is none) from adsbdb
routes, so the screen counts only aircraft whose route was looked up for the list,
highlight or overhead card.

The board collects stats from the same ADS-B polls and cached adsbdb routes on all
screens, with no extra requests. Counting starts once the clock is set and resets at local
midnight using `TZ_INFO`, or on reboot. The tables live in PSRAM and are capped at 2,048
distinct hex IDs, 64 airlines, 128 types, 128 origins and 128 destinations. If a table
fills and an entry cannot be counted, a `*` after the unique count (e.g.
`412* unique aircraft`) marks the rankings as incomplete. If the hex table itself is full,
the count shows `2048+*`.

### Overhead alert

The nearest airborne aircraft within **2 km** of home and reporting an altitude
**below 3,000 ft** opens a full-screen **OVERHEAD** card from either view. It shows
the callsign, airline, route with cities where known, type, registration, altitude,
speed, distance and bearing. The alert gets priority for the existing route lookup
slot; if no route is known, the card still shows the aircraft details.

The card follows that aircraft until a poll no longer confirms it is nearby (or the
last qualifying data goes stale), and stays up for at least 10 seconds unless dismissed.
Press MENU, EXIT or the knob, or turn the knob, to dismiss it without changing views.
Manual dismissal highlights the alert aircraft if still listed, unless you had selected a
plane with the knob or MENU; automatic dismissal keeps the previous selection. That ICAO hex cannot trigger again for 10 minutes after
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

Every clone and worktree shares a per-user download cache at
`%USERPROFILE%\.cache\flight-display\basemap` (`~/.cache/flight-display/basemap` elsewhere;
set `BASEMAP_CACHE_DIR` to move it). Downloads never expire. Unless you request a refresh,
the script downloads again only for a new location or radius. The map data stays out of
Git because it reveals your location.

| Environment variable | Effect |
|---|---|
| `BASEMAP_OFFLINE=1` | Never contact Overpass: use the cached map, or build without one. Use this for builds that only check the code compiles. |
| `BASEMAP_REFRESH=1` | Download this location again, for example after OpenStreetMap or the query changed. Deleting the cache folder does the same for every location. |
| `BASEMAP_CACHE_DIR` | Where downloads are cached. |

For example, a verification build that never calls the API:

```powershell
$env:BASEMAP_OFFLINE = "1"; pio run -e crowpanel
```

If Overpass is busy (HTTP 429/502/503/504), the script retries twice, after 20 s and 60 s.
If the fetch still fails, the build succeeds without a map and prints a boxed
`basemap: WARNING` plus a compiler `#warning`. Builds in the next hour do not try again
unless `BASEMAP_REFRESH=1` is set. Check the server load at <https://overpass-api.de/api/status>.

If the upload can't connect, hold **BOOT**, tap **RESET**, release **BOOT**, then upload
again. Press **RESET** after flashing.

## What you should see

1. Serial log: `[boot] flight-display 0.1.0, PSRAM 8388608 bytes` (a PSRAM size around 8 MB
   confirms the OPI PSRAM setting), then
   `[boot] radius 15.0 km (query 9 NM), poll 30 s, adsb.lol fallback every >= 216 s`.
2. The panel does a full refresh and shows **Connecting to Wi-Fi**, then
   **Looking for aircraft**.
3. `[wifi] connected, IP ...`, then every 30 s a line like
   `[fetch] adsb.fi: 23 raw, 4 in 15.0 km (ground 2, no-pos 1, stale 0, outside 16)`
   followed by the nearest aircraft, and `[route] <callsign>: <airline> <origin> -> <destination>`
   (or `unknown`).
4. The panel shows the highlighted aircraft on the left and the list on the right. Over
   the next few polls, the rows switch from callsigns to routes, one per poll, each with a
   `[route] ...` log line. The footer shows `Data: adsb.fi | Routes: adsbdb.com` and
   `Updated HH:MM`. With nothing nearby it shows **Clear skies**.
5. Turn the knob to select a different row (`[ui] knob down -> highlight ...` or
   `[ui] knob up -> highlight ...`). Click to see `[ui] knob click -> map view (highlight: ...)`
   and confirm that the same aircraft is circled. After a few polls a dotted path trails
   behind it. Press **EXIT** for `[ui] exit -> stats view (highlight: ...)`, then click the knob
   for `[ui] knob click -> overview view (highlight: ...)`, with the same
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

### Troubleshooting

- If the image is upside down, set `#define DISPLAY_ROTATION 2` in `include/secrets.h`.
- If the panel stays blank while the serial log runs, the display isn't responding.
  Check the board revision against `include/pins.h` (GPIO7 must power the panel).
- If every poll logs `[fetch] adsb.fi failed (adsb.fi: connect failed)`, check internet
  access. The board can't resolve the server's name or reach it over TCP.
- `... TLS error -0x....` (the log also shows `[tls] ... mbedtls error -0x....`): The TLS
  handshake failed. This is often a captive portal or a network that blocks the site.
- Pressing MENU or EXIT does nothing: Look for `[ui] menu ...` or `[ui] exit ...` in the
  log. Each press should log exactly one line. If one press switches twice or the board
  misses quick presses, adjust `kDebounceMs` (40 ms) in `src/main.cpp`.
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

## License

The code is released under the [MIT License](LICENSE). The data sources keep their own
terms, described in [Data sources and credits](#data-sources-and-credits) and the radar map
section: adsb.fi, adsb.lol (ODbL), adsbdb, AirLabs and OpenStreetMap (ODbL).
