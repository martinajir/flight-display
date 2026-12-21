#include "fd_radar.h"

#include <algorithm>
#include <cmath>

#include "fd_geo.h"

namespace fd {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

Offset radarOffset(double distanceKm, double bearingDeg, double radiusKm, int radiusPx) {
  double r = radiusKm > 0 ? distanceKm / radiusKm : 0;
  if (!(r > 0)) r = 0;
  if (r > 1) r = 1;
  const double rad = bearingDeg * kPi / 180.0;
  Offset o;
  o.dx = static_cast<int>(std::lround(r * radiusPx * std::sin(rad)));
  o.dy = static_cast<int>(std::lround(-r * radiusPx * std::cos(rad)));
  return o;
}

MapPoint projectMapPoint(double homeLat, double homeLon, double lat, double lon,
                         double radiusKm, int radiusPx) {
  const double r = distanceKm(homeLat, homeLon, lat, lon) / radiusKm * radiusPx;
  const double rad = bearingDeg(homeLat, homeLon, lat, lon) * kPi / 180.0;
  return {r * std::sin(rad), -r * std::cos(rad)};
}

bool clipMapSegment(MapPoint& a, MapPoint& b, double radiusPx) {
  const double dx = b.x - a.x, dy = b.y - a.y;
  const double lengthSq = dx * dx + dy * dy;
  const double c = a.x * a.x + a.y * a.y - radiusPx * radiusPx;
  if (lengthSq == 0) return c <= 0;
  if (c <= 0 && b.x * b.x + b.y * b.y <= radiusPx * radiusPx) return true;

  // Solve |a + t*(b - a)|^2 <= radiusPx^2 for t in [0, 1].
  const double dot = a.x * dx + a.y * dy;
  const double discriminant = dot * dot - lengthSq * c;
  if (discriminant < 0) return false;
  const double root = std::sqrt(discriminant);
  const double start = std::max(0.0, (-dot - root) / lengthSq);
  const double end = std::min(1.0, (-dot + root) / lengthSq);
  if (start > end) return false;
  b = {a.x + end * dx, a.y + end * dy};
  a = {a.x + start * dx, a.y + start * dy};
  return true;
}

Offset destinationMarker(Offset from, double bearingDeg, double distanceKm, double radiusKm, int radiusPx) {
  const double rad = bearingDeg * kPi / 180.0;
  const double ux = std::sin(rad), uy = -std::cos(rad);
  const double px = from.dx, py = from.dy, r = radiusPx;
  double t = radiusKm > 0 ? distanceKm / radiusKm * r : 0;
  // Distance along the line to the ring: solve |p + t*u| = r for t >= 0.
  const double b = px * ux + py * uy;
  const double toRing = -b + std::sqrt(std::max(0.0, b * b - (px * px + py * py - r * r)));
  if (!(t <= toRing)) t = toRing;
  return {static_cast<int>(std::lround(px + t * ux)), static_cast<int>(std::lround(py + t * uy))};
}

Offset rotateClockwise(float x, float y, float deg) {
  const double rad = deg * kPi / 180.0;
  const double c = std::cos(rad), s = std::sin(rad);
  Offset o;
  o.dx = static_cast<int>(std::lround(x * c - y * s));
  o.dy = static_cast<int>(std::lround(x * s + y * c));
  return o;
}

int planeIcon(float trackDeg, float size, Triangle out[kPlaneTriangles]) {
  // Nose-up outline in units of `size`: fuselage (two triangles), wings, tail.
  static const float kShape[kPlaneTriangles][6] = {
      {0.0f, -1.0f, -0.12f, 0.8f, 0.12f, 0.8f},     // fuselage, nose half
      {-0.12f, 0.8f, 0.12f, 0.8f, 0.0f, 0.95f},     // fuselage, tail end
      {-1.0f, 0.15f, 1.0f, 0.15f, 0.0f, -0.35f},    // wings
      {-0.42f, 0.95f, 0.42f, 0.95f, 0.0f, 0.55f},   // tailplane
  };
  for (int i = 0; i < kPlaneTriangles; ++i) {
    const float* p = kShape[i];
    out[i].a = rotateClockwise(p[0] * size, p[1] * size, trackDeg);
    out[i].b = rotateClockwise(p[2] * size, p[3] * size, trackDeg);
    out[i].c = rotateClockwise(p[4] * size, p[5] * size, trackDeg);
  }
  return kPlaneTriangles;
}

}  // namespace fd
