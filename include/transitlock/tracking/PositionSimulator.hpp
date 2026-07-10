#pragma once
#include "transitlock/routing/RouteFinder.hpp"
#include "transitlock/tracking/TrackingService.hpp"

namespace transitlock::tracking {

// Drives a bus along its trip's computed route, writing interpolated GPS
// positions to PostgreSQL at a fixed cadence — a stand-in for a real vehicle's
// telematics feed. Reuses the routing module to decide the path the bus takes.
class PositionSimulator {
public:
    struct Options {
        int stepsPerSegment = 4;    // interpolation points between two stops
        int intervalMs      = 150;  // wall-clock delay between position writes
    };

    explicit PositionSimulator(TrackingService& tracking) : tracking_(tracking) {}

    // Looks up the trip's origin/destination stops, computes the route with
    // `finder`, then streams positions along it. Returns number of updates.
    int runTrip(Id trip_id, const routing::RouteFinder& finder, Options opt);
    int runTrip(Id trip_id, const routing::RouteFinder& finder) {
        return runTrip(trip_id, finder, Options{});
    }

private:
    TrackingService& tracking_;
};

}  // namespace transitlock::tracking
