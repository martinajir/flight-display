#include "fd_radar.h"

#include <cmath>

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
