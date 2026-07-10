#include "transitlock/tracking/PositionSimulator.hpp"

#include <chrono>
#include <stdexcept>
#include <thread>

#include "transitlock/db/ConnectionPool.hpp"
#include "transitlock/util/Geo.hpp"

namespace transitlock::tracking {

namespace {
struct Endpoints { Id origin; Id dest; };

Endpoints tripEndpoints(Id trip_id) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    auto rows = tx.exec_params(
        "SELECT r.origin_stop, r.dest_stop "
        "FROM trips t JOIN routes r ON r.id = t.route_id WHERE t.id = $1",
        trip_id);
    tx.commit();
    if (rows.empty()) throw std::runtime_error("PositionSimulator: unknown trip " +
                                               std::to_string(trip_id));
    return {rows[0][0].as<Id>(), rows[0][1].as<Id>()};
}

// Real-world minutes to drive an edge, from the schedule data. Falls back to a
// nominal city speed if the exact edge is missing.
double edgeMinutes(Id from, Id to, double fallbackKm) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    auto rows = tx.exec_params(
        "SELECT avg_time_min * traffic_factor AS m FROM edges "
        "WHERE from_stop = $1 AND to_stop = $2",
        from, to);
    tx.commit();
    if (!rows.empty()) return rows[0][0].as<double>();
    return fallbackKm / 25.0 * 60.0;  // assume ~25 km/h
}
}  // namespace

int PositionSimulator::runTrip(Id trip_id, const routing::RouteFinder& finder,
                               Options opt) {
    Endpoints ep = tripEndpoints(trip_id);
    routing::Path path = finder.find(ep.origin, ep.dest);
    if (!path.found || path.stops.size() < 2) return 0;

    const routing::Graph& g = finder.graph();
    int updates = 0;

    for (std::size_t i = 0; i + 1 < path.stops.size(); ++i) {
        const routing::Node& a = g.node(path.stops[i]);
        const routing::Node& b = g.node(path.stops[i + 1]);

        double segKm = util::haversineKm(a.lat, a.lng, b.lat, b.lng);
        // Report a realistic speed derived from the road's scheduled travel
        // time (independent of how fast the simulation itself is stepping).
        double minutes = edgeMinutes(path.stops[i], path.stops[i + 1], segKm);
        double speed = minutes > 0 ? segKm / (minutes / 60.0) : 0.0;

        for (int s = 0; s < opt.stepsPerSegment; ++s) {
            double frac = static_cast<double>(s) / opt.stepsPerSegment;
            double lat = a.lat + (b.lat - a.lat) * frac;
            double lng = a.lng + (b.lng - a.lng) * frac;
            tracking_.updatePosition(trip_id, lat, lng, speed);
            ++updates;
            if (opt.intervalMs > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(opt.intervalMs));
        }
    }

    // Final position: exactly at the destination, stopped.
    const routing::Node& dest = g.node(path.stops.back());
    tracking_.updatePosition(trip_id, dest.lat, dest.lng, 0.0);
    return updates + 1;
}

}  // namespace transitlock::tracking
