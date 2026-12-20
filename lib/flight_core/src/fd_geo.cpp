#include "fd_geo.h"

#include <cmath>

namespace fd {

namespace {
constexpr double kPi = 3.14159265358979323846;
inline double rad(double deg) { return deg * kPi / 180.0; }
inline double deg(double r) { return r * 180.0 / kPi; }
}  // namespace

bool isValidLatLon(double lat, double lon) {
  return std::isfinite(lat) && std::isfinite(lon) && lat >= -90.0 && lat <= 90.0 &&
         lon >= -180.0 && lon <= 180.0;
}

double distanceKm(double lat1, double lon1, double lat2, double lon2) {
  const double dLat = rad(lat2 - lat1);
  const double dLon = rad(lon2 - lon1);
  const double a = std::sin(dLat / 2) * std::sin(dLat / 2) +
                   std::cos(rad(lat1)) * std::cos(rad(lat2)) * std::sin(dLon / 2) * std::sin(dLon / 2);
  const double c = 2.0 * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
  return kEarthRadiusKm * c;
}

double bearingDeg(double lat1, double lon1, double lat2, double lon2) {
  const double p1 = rad(lat1), p2 = rad(lat2), dl = rad(lon2 - lon1);
  const double y = std::sin(dl) * std::cos(p2);
  const double x = std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(dl);
  double b = std::fmod(deg(std::atan2(y, x)) + 360.0, 360.0);
  if (b >= 360.0) b = 0.0;
  return b;
}

const char* compassPoint(double bearing) {
  static const char* const kPoints[16] = {"N",  "NNE", "NE", "ENE", "E",  "ESE", "SE", "SSE",
                                          "S",  "SSW", "SW", "WSW", "W",  "WNW", "NW", "NNW"};
  if (!std::isfinite(bearing)) return "?";
  double b = std::fmod(bearing, 360.0);
  if (b < 0) b += 360.0;
  const int idx = static_cast<int>(std::floor(b / 22.5 + 0.5)) % 16;
  return kPoints[idx];
}

int queryRadiusNm(double radiusKm) {
  if (!(radiusKm > 0)) return 1;
  int nm = static_cast<int>(std::ceil(radiusKm / kKmPerNm - 1e-9));
  if (nm < 1) nm = 1;
  if (nm > 250) nm = 250;
  return nm;
}

}  // namespace fd
