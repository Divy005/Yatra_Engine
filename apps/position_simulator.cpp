// ============================================================================
// position_simulator — streams simulated live GPS for a trip into PostgreSQL.
// The bus follows the A*-computed route for its trip; clients can poll
// bus_positions (or TrackingService::latestPosition) to see it move.
//
// Usage: position_simulator [trip_id] [interval_ms]
// ============================================================================
#include <iostream>

#include "transitlock/db/ConnectionPool.hpp"
#include "transitlock/routing/RouteFinder.hpp"
#include "transitlock/tracking/PositionSimulator.hpp"
#include "transitlock/tracking/TrackingService.hpp"
#include "transitlock/util/EventLogger.hpp"

using namespace transitlock;

int main(int argc, char** argv) {
    domain::Id trip = argc > 1 ? std::stoll(argv[1]) : 1;
    int interval = argc > 2 ? std::stoi(argv[2]) : 120;

    db::ConnectionPool::instance().configure(db::DbConfig::fromEnv(), 4);

    // Buses follow the shortest-distance route computed by the routing module.
    auto g = routing::Graph::loadFromDb(routing::Graph::Weight::Distance);
    routing::RouteFinder finder(std::move(g), routing::makePathStrategy("astar"));

    tracking::TrackingService svc;
    svc.subscribe(std::make_shared<util::EventLogger>(true));

    tracking::PositionSimulator sim(svc);
    tracking::PositionSimulator::Options opt;
    opt.intervalMs = interval;
    opt.stepsPerSegment = 4;

    std::cout << "Simulating live positions for trip " << trip << " ...\n";
    int updates = sim.runTrip(trip, finder, opt);

    auto last = svc.latestPosition(trip);
    std::cout << "\nWrote " << updates << " position updates.\n";
    if (last) {
        std::cout << "Final position: (" << last->lat << ", " << last->lng
                  << ") at " << last->updated_at << "\n";
    }
    return 0;
}
