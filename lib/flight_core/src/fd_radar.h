#pragma once

namespace fd {

// Screen-space offset in pixels from the radar centre (x right, y down).
struct Offset {
  int dx = 0;
  int dy = 0;
};

// Places an aircraft on a north-up radar of radiusPx pixels covering radiusKm.
// Positions beyond the radius are clamped onto the outer ring.
Offset radarOffset(double distanceKm, double bearingDeg, double radiusKm, int radiusPx);

struct MapPoint {
  double x, y;
};

// Same north-up scale as aircraft, but retain subpixels and positions outside the ring.
MapPoint projectMapPoint(double homeLat, double homeLon, double lat, double lon,
                         double radiusKm, int radiusPx);

// Trim a segment to the radar disk, including crossings with both endpoints outside.
// Returns false for a segment that misses the disk.
bool clipMapSegment(MapPoint& a, MapPoint& b, double radiusPx);

// Where to draw a destination seen from the aircraft at `from` (an offset inside the radar):
// at the destination itself if it lies within the radar, else where the line from the
// aircraft along bearingDeg leaves the outer ring.
Offset destinationMarker(Offset from, double bearingDeg, double distanceKm, double radiusKm, int radiusPx);

// Rotates a point (x right, y down) clockwise by deg, as a compass heading would.
Offset rotateClockwise(float x, float y, float deg);

struct Triangle {
  Offset a, b, c;
};

// A simple plane silhouette (nose, wings, tail) of roughly `size` pixels radius,
// rotated to trackDeg (0 = nose up/north). Returns the number of triangles written.
constexpr int kPlaneTriangles = 4;
int planeIcon(float trackDeg, float size, Triangle out[kPlaneTriangles]);

}  // namespace fd
