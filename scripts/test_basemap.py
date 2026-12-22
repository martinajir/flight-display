"""Tests for the basemap generator: python -m unittest discover -s scripts"""

import math
import os
import tempfile
import unittest

import basemap


class BasemapTest(unittest.TestCase):
    def test_projection_matches_aircraft_radar(self):
        # A point about 12.7 km east of home on a 15 km radar of radius 130 px.
        x, y = basemap.project(51.5074, -0.1278, 51.5053, 0.0553, 15)
        self.assertAlmostEqual(x, 110, delta=0.5)
        self.assertAlmostEqual(y, 2, delta=0.5)

    def test_clip_cuts_at_the_map_edge_and_skips_misses(self):
        pieces = basemap.clip_polyline([(-400, 30), (400, 30), (400, 200), (0, 200)])
        self.assertEqual(len(pieces), 1)
        (ax, ay), (bx, by) = pieces[0]
        self.assertAlmostEqual(ax, -basemap.HALF_W)
        self.assertAlmostEqual(bx, basemap.HALF_W)
        self.assertEqual(basemap.clip_polyline([(-300, 0), (-260, 0)]), [])
        # Leaving and re-entering the map area gives two pieces.
        self.assertEqual(len(basemap.clip_polyline([(0, -10), (0, -200), (10, -200), (10, -10)])), 2)

    def test_simplify_keeps_only_visible_bends(self):
        line = [(i * 0.5, 0.1 * math.sin(i)) for i in range(40)] + [(20, 10)]
        self.assertEqual(basemap.simplify(line, 0.7), [line[0], line[-2], line[-1]])

    def test_second_carriageway_is_dropped(self):
        node = lambda x, y: {"lat": 51.5 - y / 1000, "lon": x / 1000}
        way = lambda dy: {"type": "way", "tags": {"highway": "motorway"},
                          "geometry": [node(-30, dy), node(30, dy)]}
        lines, _ = basemap.build_map([way(0), way(0.03)], 51.5, 0, 15)
        self.assertEqual(len(lines), 1)

    def test_fetch_retries_only_while_overpass_is_busy(self):
        import io
        import urllib.error
        from unittest import mock

        def busy():
            return urllib.error.HTTPError(basemap.OVERPASS_URL, 502, "busy", {}, io.BytesIO())

        ok = mock.MagicMock()
        ok.__enter__.return_value.read.return_value = b'{"elements": []}'
        waits = []
        with mock.patch("urllib.request.urlopen", side_effect=[busy(), busy(), ok]):
            self.assertEqual(basemap.fetch("q", waits=(1, 2, 4), sleep=waits.append), b'{"elements": []}')
        self.assertEqual(waits, [1, 2])
        with mock.patch("urllib.request.urlopen", side_effect=[busy(), busy()]):
            with self.assertRaises(urllib.error.HTTPError):
                basemap.fetch("q", waits=(1,), sleep=lambda s: None)
        with mock.patch("urllib.request.urlopen", side_effect=urllib.error.URLError("offline")) as urlopen:
            with self.assertRaises(urllib.error.URLError):
                basemap.fetch("q", waits=(1, 2), sleep=lambda s: None)
        self.assertEqual(urlopen.call_count, 1)

    def test_overpass_is_contacted_only_on_a_cache_miss(self):
        from unittest import mock

        raw = b'{"elements": [{"type": "node", "lat": 51.51, "lon": -0.1, "tags": {"aeroway": "aerodrome", "iata": "XYZ"}}]}'
        with tempfile.TemporaryDirectory() as root:
            os.mkdir(os.path.join(root, "include"))
            secrets = os.path.join(root, "include", "secrets.h")
            def write(lat):
                with open(secrets, "w") as f:
                    f.write("#define HOME_LAT %s\n#define HOME_LON -0.1278\n#define RADIUS_KM 30\n" % lat)
            cache = os.path.join(root, "cache")
            write("51.5")
            with mock.patch.object(basemap, "fetch", side_effect=RuntimeError("HTTP 502")) as fetch:
                self.assertIn("#warning", basemap.generate(root, cache, offline=True))
                self.assertEqual(fetch.call_count, 0)
                self.assertIn("#warning", basemap.generate(root, cache))
                self.assertIn("#warning", basemap.generate(root, cache))  # cooling down
                self.assertEqual(fetch.call_count, 1)
            with mock.patch.object(basemap, "fetch", return_value=raw) as fetch:
                self.assertIn('"XYZ"', basemap.generate(root, cache, refresh=True))
                write("51.50001")  # same download, header for the exact new location
                header = basemap.generate(root, cache, offline=True)
                self.assertIn("kHomeLat = 51.50001", header)
                self.assertIn('"XYZ"', header)
                self.assertIn('"XYZ"', basemap.generate(root, cache))
                self.assertEqual(fetch.call_count, 1)

    def test_reads_location_with_config_radius_fallback(self):
        with tempfile.TemporaryDirectory() as root:
            os.mkdir(os.path.join(root, "include"))
            with open(os.path.join(root, "include", "secrets.h"), "w") as f:
                f.write("#define HOME_LAT 51.5  // home\n#define HOME_LON -0.12\n// #define RADIUS_KM 99\n")
            with open(os.path.join(root, "include", "config.h"), "w") as f:
                f.write("#ifndef RADIUS_KM\n#define RADIUS_KM 15.0  // km\n#endif\n")
            self.assertEqual(basemap.read_location(root), (51.5, -0.12, 15.0))


if __name__ == "__main__":
    unittest.main()
