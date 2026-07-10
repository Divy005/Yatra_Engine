#pragma once
#include <cmath>

namespace transitlock::util {

// Great-circle distance in kilometres between two lat/lng points.
// Used as the A* heuristic base: straight-line distance can never exceed the
// real road distance, which keeps the heuristic admissible.
inline double haversineKm(double lat1, double lng1, double lat2, double lng2) {
    constexpr double kEarthRadiusKm = 6371.0088;
    constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;
    double dLat = (lat2 - lat1) * kDeg2Rad;
    double dLng = (lng2 - lng1) * kDeg2Rad;
    double a = std::sin(dLat / 2) * std::sin(dLat / 2) +
               std::cos(lat1 * kDeg2Rad) * std::cos(lat2 * kDeg2Rad) *
                   std::sin(dLng / 2) * std::sin(dLng / 2);
    return 2 * kEarthRadiusKm * std::asin(std::min(1.0, std::sqrt(a)));
}

}  // namespace transitlock::util
