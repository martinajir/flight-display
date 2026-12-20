#pragma once

namespace fd {

constexpr double kEarthRadiusKm = 6371.0088;
constexpr double kKmPerNm = 1.852;

bool isValidLatLon(double lat, double lon);

// Great-circle distance in kilometres (haversine).
double distanceKm(double lat1, double lon1, double lat2, double lon2);

// Initial bearing from point 1 to point 2, degrees clockwise from true north, [0, 360).
double bearingDeg(double lat1, double lon1, double lat2, double lon2);

// 16-point compass label for a bearing ("N", "NNE", ... "NNW").
const char* compassPoint(double bearingDeg);

// Smallest whole number of nautical miles that covers radiusKm (APIs take integer NM).
int queryRadiusNm(double radiusKm);

}  // namespace fd
