"""Build-time radar basemap from OpenStreetMap (PlatformIO pre-script).

Reads HOME_LAT/HOME_LON/RADIUS_KM from include/secrets.h (radius falls back to
include/config.h), fetches coastline, major rivers, large water areas, motorways and
airports for the map area around home from the Overpass API, and writes basemap_data.h
with polylines already projected to radar pixels and clipped to the map area (a rectangle
wider than the radar circle).

Overpass is a busy shared service, so it is contacted only when the per-user cache
(~/.cache/flight-display/basemap, or BASEMAP_CACHE_DIR) has no download for this location
and radius; every clone and worktree shares it, and downloads never expire. With
BASEMAP_OFFLINE=1 Overpass is never contacted. After a failed fetch the build uses an empty
map, warns, and waits an hour before trying again. IDE metadata and clean runs never fetch.
To download again, set BASEMAP_REFRESH=1 or delete the cache folder.

Map data (c) OpenStreetMap contributors, ODbL 1.0.
"""

import hashlib
import json
import math
import os
import re
import time
import urllib.error
import urllib.parse
import urllib.request

GENERATOR_VERSION = 3  # bump when the header changes; regenerates from cached downloads
EARTH_RADIUS_KM = 6371.0088  # fd_geo.h
RADIUS_PX = 130  # kRadarR in src/display.cpp
HALF_W, HALF_H = 250, 136  # map area around home: kRadarCx, kRadarCy in src/display.cpp
SUBPIXELS = 8
BBOX_MARGIN = 1.05  # fetch a little beyond the map area so clipped lines reach its edge
TOLERANCE_PX = 0.7
MAX_POINTS = 6000
MIN_WATER_SPAN_PX = 4
OVERPASS_URL = "https://overpass-api.de/api/interpreter"
RETRY_WAITS_S = (20, 60)  # backoff while Overpass is busy, as its status page asks
BUSY_STATUSES = (429, 502, 503, 504)
FAILURE_COOLDOWN_S = 3600
USER_AGENT = "flight-display-basemap/1 (+https://github.com/martinajir/flight-display)"
HEADER_NAME = "basemap_data.h"

WATER, MOTORWAY = 0, 1


def log(message):
    print("basemap: " + message)


def read_defines(path):
    defines = {}
    if not os.path.exists(path):
        return defines
    with open(path, encoding="utf-8") as f:
        for line in f:
            m = re.match(r"\s*#define\s+(\w+)\s+([^/]+?)\s*(?://.*)?$", line)
            if m:
                defines.setdefault(m.group(1), m.group(2))
    return defines


def number(value):
    return float(value.strip("() ").rstrip("fF"))


def read_location(project_dir):
    """(lat, lon, radius_km) from the project's headers, or None if the map is disabled."""
    secrets = read_defines(os.path.join(project_dir, "include", "secrets.h"))
    config = read_defines(os.path.join(project_dir, "include", "config.h"))
    if number(secrets.get("SHOW_BASEMAP", config.get("SHOW_BASEMAP", "1"))) == 0:
        return None
    if "HOME_LAT" not in secrets or "HOME_LON" not in secrets:
        raise ValueError("include/secrets.h does not define HOME_LAT and HOME_LON")
    return (number(secrets["HOME_LAT"]), number(secrets["HOME_LON"]),
            number(secrets.get("RADIUS_KM", config.get("RADIUS_KM", "15"))))


def overpass_query(lat, lon, radius_km):
    km_per_deg = EARTH_RADIUS_KM * math.pi / 180
    d_lat = HALF_H / RADIUS_PX * radius_km * BBOX_MARGIN / km_per_deg
    d_lon = HALF_W / RADIUS_PX * radius_km * BBOX_MARGIN / (km_per_deg * math.cos(math.radians(lat)))
    return "\n".join([
        "[out:json][timeout:180][bbox:%.5f,%.5f,%.5f,%.5f];" % (lat - d_lat, lon - d_lon, lat + d_lat, lon + d_lon),
        "(",
        '  way["natural"="coastline"];',
        '  way["waterway"="river"];',
        '  way["natural"="water"];',
        '  relation["natural"="water"];',
        '  way["highway"="motorway"];',
        ");",
        "out geom qt;",
        "(",
        '  nwr["aeroway"="aerodrome"]["iata"];',
        '  nwr["aeroway"="aerodrome"]["icao"];',
        ");",
        "out center qt;",
    ])


def fetch(query, waits=RETRY_WAITS_S, sleep=time.sleep):
    """Raw Overpass JSON. Retries with backoff only while the server reports it is busy."""
    data = urllib.parse.urlencode({"data": query}).encode()
    for attempt in range(len(waits) + 1):
        request = urllib.request.Request(OVERPASS_URL, data=data, headers={"User-Agent": USER_AGENT})
        try:
            with urllib.request.urlopen(request, timeout=240) as response:
                raw = response.read()
        except urllib.error.HTTPError as e:
            if e.code not in BUSY_STATUSES or attempt == len(waits):
                raise
            log("Overpass is busy (HTTP %d); retrying in %d s..." % (e.code, waits[attempt]))
            sleep(waits[attempt])
            continue
        try:
            parsed = json.loads(raw)
        except ValueError:
            raise RuntimeError("Overpass returned an error page instead of JSON")
        if "elements" not in parsed or "error" in parsed.get("remark", ""):
            raise RuntimeError(parsed.get("remark", "unexpected Overpass response"))
        return raw


def project(home_lat, home_lon, lat, lon, radius_km):
    """Radar pixels east/south of home; the same azimuthal projection as aircraft."""
    p1, p2 = math.radians(home_lat), math.radians(lat)
    d_lat, d_lon = p2 - p1, math.radians(lon - home_lon)
    a = math.sin(d_lat / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(d_lon / 2) ** 2
    r = EARTH_RADIUS_KM * 2 * math.atan2(math.sqrt(a), math.sqrt(1 - a)) / radius_km * RADIUS_PX
    bearing = math.atan2(math.sin(d_lon) * math.cos(p2),
                         math.cos(p1) * math.sin(p2) - math.sin(p1) * math.cos(p2) * math.cos(d_lon))
    return (r * math.sin(bearing), -r * math.cos(bearing))


def in_map(x, y):
    return abs(x) <= HALF_W and abs(y) <= HALF_H


def clip_polyline(points):
    """Pieces of a polyline inside the map area, cut exactly at its edge (Liang-Barsky)."""
    pieces, piece = [], []
    for a, b in zip(points, points[1:]):
        dx, dy = b[0] - a[0], b[1] - a[1]
        t0, t1 = 0.0, 1.0
        for p, q in ((-dx, a[0] + HALF_W), (dx, HALF_W - a[0]), (-dy, a[1] + HALF_H), (dy, HALF_H - a[1])):
            if p == 0:
                if q < 0:
                    t0, t1 = 1.0, 0.0
            elif p < 0:
                t0 = max(t0, q / p)
            else:
                t1 = min(t1, q / p)
        if t0 > t1 or (dx == 0 and dy == 0):
            if len(piece) > 1:
                pieces.append(piece)
            piece = []
            continue
        if t0 > 0 or not piece:
            if len(piece) > 1:
                pieces.append(piece)
            piece = [(a[0] + t0 * dx, a[1] + t0 * dy)]
        piece.append((a[0] + t1 * dx, a[1] + t1 * dy))
        if t1 < 1:
            pieces.append(piece)
            piece = []
    if len(piece) > 1:
        pieces.append(piece)
    return pieces


def simplify(points, tolerance):
    """Douglas-Peucker."""
    if len(points) < 3:
        return list(points)
    keep = [False] * len(points)
    keep[0] = keep[-1] = True
    stack = [(0, len(points) - 1)]
    while stack:
        i, j = stack.pop()
        (ax, ay), (bx, by) = points[i], points[j]
        dx, dy = bx - ax, by - ay
        length = math.hypot(dx, dy)
        best, index = 0.0, None
        for k in range(i + 1, j):
            px, py = points[k]
            d = abs(dy * (px - ax) - dx * (py - ay)) / length if length else math.hypot(px - ax, py - ay)
            if d > best:
                best, index = d, k
        if index is not None and best > tolerance:
            keep[index] = True
            stack += [(i, index), (index, j)]
    return [p for p, k in zip(points, keep) if k]


def densify(points, step=0.5):
    out = [points[0]]
    for a, b in zip(points, points[1:]):
        n = max(1, int(math.hypot(b[0] - a[0], b[1] - a[1]) / step))
        out += [(a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n) for i in range(1, n + 1)]
    return out


def fill_mask(rings):
    """Pixels inside water areas, even-odd over all ring segments."""
    crossings = {}
    for ring in rings:
        for (ax, ay), (bx, by) in zip(ring, ring[1:]):
            lo, hi = sorted((ay, by))
            for row in range(max(math.ceil(lo - 0.5), -HALF_H - 2), min(math.ceil(hi - 0.5), HALF_H + 2)):
                y = row + 0.5
                crossings.setdefault(row, []).append(ax + (bx - ax) * (y - ay) / (by - ay))
    mask = set()
    for row, xs in crossings.items():
        xs.sort()
        for left, right in zip(xs[::2], xs[1::2]):
            first, last = max(math.ceil(left - 0.5), -HALF_W - 2), min(math.ceil(right - 0.5), HALF_W + 2)
            mask.update((col, row) for col in range(first, last))
    return mask


def uncovered_runs(points, *occupied):
    """Split a dense polyline where it repeats a line already drawn (dual carriageways, banks)."""
    def covered(p):
        x, y = round(p[0]), round(p[1])
        return any((x + dx, y + dy) in s for s in occupied for dx in (-1, 0, 1) for dy in (-1, 0, 1))

    runs, start = [], None
    for i, flag in enumerate([covered(p) for p in points] + [True]):
        if not flag and start is None:
            start = i
        elif flag and start is not None:
            runs.append(points[max(0, start - 1):i + 1])
            start = None
    return [r for r in runs if len(r) > 1]


def element_lines(element):
    if "geometry" in element:
        return [element["geometry"]]
    return [m["geometry"] for m in element.get("members", []) if m.get("geometry")]


def build_map(elements, home_lat, home_lon, radius_km, tolerance=TOLERANCE_PX):
    """(lines, airports): lines are (kind, [(x, y)]) in radar pixels, airports (x, y, code)."""
    def proj(line):
        return [project(home_lat, home_lon, p["lat"], p["lon"], radius_km) for p in line if p]

    coast, areas, rivers, motorways = [], [], {}, []
    airports = {}
    for e in elements:
        tags = e.get("tags", {})
        if tags.get("aeroway") == "aerodrome":
            where = e.get("center", e)
            if "lat" in where:
                x, y = project(home_lat, home_lon, where["lat"], where["lon"], radius_km)
                code = (tags.get("iata") or tags.get("icao") or "").strip().upper()[:4]
                if code and in_map(x, y):
                    airports.setdefault(code, (x, y, code, "iata" in tags))
            continue
        lines = [proj(line) for line in element_lines(e)]
        if tags.get("natural") == "coastline":
            coast += lines
        elif tags.get("waterway") == "river" and tags.get("name"):
            rivers.setdefault(tags["name"], []).extend(lines)
        elif tags.get("natural") == "water":
            xs = [p[0] for line in lines for p in line]
            ys = [p[1] for line in lines for p in line]
            if xs and max(max(xs) - min(xs), max(ys) - min(ys)) >= MIN_WATER_SPAN_PX:
                areas += lines
        elif tags.get("highway") == "motorway":
            motorways += lines

    # Major rivers: named ones at least one radar radius long within the map area.
    def drawn_length(line):
        return sum(math.dist(a, b) for p in clip_polyline(line) for a, b in zip(p, p[1:]))
    rivers = [line for lines in rivers.values() if sum(map(drawn_length, lines)) >= RADIUS_PX
              for line in lines]
    # Small airfields only have ICAO codes; label them only where there is no IATA airport.
    has_iata = any(a[3] for a in airports.values())
    airports = [a[:3] for a in airports.values() if a[3] or not has_iata]

    # Rivers are drawn by their banks where OSM has water areas, else by their centre line.
    water_mask = fill_mask(areas)
    no_mask = set()
    water_seen = set()
    ordered = [(WATER, coast, water_seen, no_mask), (WATER, areas, water_seen, no_mask),
               (WATER, rivers, water_seen, water_mask), (MOTORWAY, motorways, set(), no_mask)]
    result = []
    for kind, lines, seen, mask in ordered:
        pieces = [densify(p) for line in lines for p in clip_polyline(line)]
        pieces.sort(key=len, reverse=True)
        for piece in pieces:
            for run in uncovered_runs(piece, seen, mask):
                seen.update((round(x), round(y)) for x, y in run)
                result.append((kind, simplify(run, tolerance)))
    return result, sorted(airports, key=lambda a: a[2])


def quantize(lines):
    out = []
    for kind, points in lines:
        q = []
        for x, y in points:
            p = (round(x * SUBPIXELS), round(y * SUBPIXELS))
            if not q or q[-1] != p:
                q.append(p)
        if len(q) > 1:
            out.append((kind, q))
    return out


def render_header(lines, airports, location, note, warning=None):
    lat, lon, radius_km = location if location else (0.0, 0.0, 0.0)
    points = [p for _, line in lines for p in line]
    out = [
        "// Generated by scripts/basemap.py; do not edit. %s" % note,
        "// Map data (c) OpenStreetMap contributors, ODbL 1.0.",
        "#pragma once",
    ]
    if warning:  # repeated by the compiler, so it is not lost in the pre-script output
        out.append('#warning "basemap: %s"' % warning.replace('"', "'"))
    out += [
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        "namespace basemap {",
        "",
        "constexpr double kHomeLat = %r, kHomeLon = %r, kRadiusKm = %r;" % (lat, lon, radius_km),
        "constexpr int kRadiusPx = %d, kHalfWidthPx = %d, kHalfHeightPx = %d;" % (RADIUS_PX, HALF_W, HALF_H),
        "constexpr int kSubpixels = %d;  // coordinates are in 1/kSubpixels radar pixels" % SUBPIXELS,
        "enum Kind : uint8_t { kWater, kMotorway };",
        "struct Point { int16_t x, y; };  // east and south of home",
        "struct Line { Kind kind; uint16_t start, count; };",
        "struct Airport { Point at; char code[5]; };",
        "",
        "constexpr size_t kPointCount = %d, kLineCount = %d, kAirportCount = %d;"
        % (len(points), len(lines), len(airports)),
        "inline constexpr Point kPoints[] = {",
    ]
    for i in range(0, max(len(points), 1), 8):
        out.append("    " + " ".join("{%d, %d}," % p for p in (points[i:i + 8] or [(0, 0)])))
    out.append("};")
    out.append("inline constexpr Line kLines[] = {")
    start = 0
    for kind, line in lines:
        out.append("    {%s, %d, %d}," % (("kWater", "kMotorway")[kind], start, len(line)))
        start += len(line)
    if not lines:
        out.append("    {kWater, 0, 0},")
    out.append("};")
    out.append("inline constexpr Airport kAirports[] = {")
    for x, y, code in airports:
        out.append('    {{%d, %d}, "%s"},' % (round(x * SUBPIXELS), round(y * SUBPIXELS), code))
    if not airports:
        out.append('    {{0, 0}, ""},')
    out += ["};", "", "}  // namespace basemap", ""]
    return "\n".join(out)


def warn(message):
    bar = "*" * 78
    print("\n".join(["", bar, "basemap: WARNING: " + message, bar, ""]))


def build_header(raw_path, location):
    with open(raw_path, encoding="utf-8") as f:
        elements = json.load(f)["elements"]
    tolerance = TOLERANCE_PX
    while True:
        lines, airports = build_map(elements, *location, tolerance=tolerance)
        lines = quantize(lines)
        count = sum(len(line) for _, line in lines)
        if count <= MAX_POINTS:
            break
        tolerance *= 1.5
    log("generated %d lines, %d points, %d airports (tolerance %.2f px)"
        % (len(lines), count, len(airports), tolerance))
    return render_header(lines, airports, location, "%d lines, %d points, %d airports."
                         % (len(lines), count, len(airports)))


def no_map(location, why):
    warn(why + " Building WITHOUT a map.")
    return render_header([], [], location, "Empty.", warning="this firmware has no map; see the build log")


def generate(project_dir, cache_dir, offline=False, refresh=False):
    """Header text for the configured location. Contacts Overpass only if nothing is cached."""
    try:
        location = read_location(project_dir)
    except (ValueError, OSError) as e:
        return no_map(None, "%s." % e)
    if location is None:
        return render_header([], [], None, "Empty: SHOW_BASEMAP is 0.")

    # Downloads are keyed on the rounded location so small edits and query changes reuse
    # them; headers on the exact values the firmware compares against.
    key = hashlib.sha256(("%.4f %.4f %.1f" % location).encode()).hexdigest()[:16]
    header_key = hashlib.sha256(repr(location).encode()).hexdigest()[:16]
    raw_path = os.path.join(cache_dir, key + ".json")
    header_path = os.path.join(cache_dir, "%s-v%d.h" % (header_key, GENERATOR_VERSION))
    failed_path = os.path.join(cache_dir, key + ".failed")
    if refresh and not offline:
        for path in (raw_path, header_path, failed_path):
            if os.path.exists(path):
                os.remove(path)
    if os.path.exists(header_path):
        log("using the cached map for this location")
        with open(header_path, encoding="utf-8") as f:
            return f.read()

    if not os.path.exists(raw_path):
        if offline:
            return no_map(location, "BASEMAP_OFFLINE is set and there is no cached map for "
                                    "this location and radius.")
        if os.path.exists(failed_path) and time.time() - os.path.getmtime(failed_path) < FAILURE_COOLDOWN_S:
            return no_map(location, "the last Overpass fetch failed less than an hour ago, so it is "
                                    "not retried yet. Set BASEMAP_REFRESH=1 to retry now.")
        os.makedirs(cache_dir, exist_ok=True)
        log("fetching OpenStreetMap data within %g km from Overpass (can take a few minutes)..."
            % location[2])
        started = time.time()
        try:
            raw = fetch(overpass_query(*location))
        except Exception as e:  # offline, still busy after retries, timed out...
            open(failed_path, "w").close()
            return no_map(location, "Overpass fetch failed (%s); the next build retries after an "
                                    "hour. Server load: https://overpass-api.de/api/status." % e)
        with open(raw_path, "wb") as f:
            f.write(raw)
        if os.path.exists(failed_path):
            os.remove(failed_path)
        log("fetched %d KB in %.1f s" % (len(raw) // 1024, time.time() - started))

    header = build_header(raw_path, location)
    with open(header_path, "w", encoding="utf-8") as f:
        f.write(header)
    return header


def write_if_changed(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            if f.read() == text:
                return
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def pio_main(env):
    include_dir = os.path.join(env.subst("$PROJECT_WORKSPACE_DIR"), "basemap", "include")
    env.Append(CPPPATH=[include_dir])
    header_path = os.path.join(include_dir, HEADER_NAME)
    if env.IsIntegrationDump() or env.IsCleanTarget():  # IDE metadata or clean: no fetch
        if not os.path.exists(header_path):
            write_if_changed(header_path, render_header([], [], None, "Empty: not built yet."))
        return
    cache_dir = os.environ.get("BASEMAP_CACHE_DIR") or os.path.join(
        os.path.expanduser("~"), ".cache", "flight-display", "basemap")
    try:
        header = generate(env.subst("$PROJECT_DIR"), cache_dir,
                          offline=os.environ.get("BASEMAP_OFFLINE") == "1",
                          refresh=os.environ.get("BASEMAP_REFRESH") == "1")
    except Exception as e:
        header = no_map(None, "map generation failed (%s)." % e)
    write_if_changed(header_path, header)


if "Import" in globals():  # run by PlatformIO; plain imports (tests) skip this
    Import("env")  # noqa: F821
    pio_main(env)  # noqa: F821
