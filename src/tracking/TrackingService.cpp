#include "transitlock/tracking/TrackingService.hpp"

#include <iomanip>
#include <sstream>

#include "transitlock/db/ConnectionPool.hpp"

namespace transitlock::tracking {

using util::EventType;

void TrackingService::updatePosition(Id trip_id, double lat, double lng,
                                     double speed_kmph) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    tx.exec_params(
        "INSERT INTO bus_positions(trip_id, lat, lng, speed_kmph) "
        "VALUES ($1, $2, $3, $4)",
        trip_id, lat, lng, speed_kmph);
    tx.commit();

    std::ostringstream oss;
    oss << "trip " << trip_id << " @ (" << std::fixed << std::setprecision(4)
        << lat << ", " << lng << ") " << std::setprecision(1) << speed_kmph << " km/h";
    notify(EventType::PositionUpdated, oss.str());
}

std::optional<BusPosition> TrackingService::latestPosition(Id trip_id) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    auto rows = tx.exec_params(
        "SELECT trip_id, lat, lng, speed_kmph, updated_at::text "
        "FROM bus_positions WHERE trip_id = $1 "
        "ORDER BY updated_at DESC, id DESC LIMIT 1",
        trip_id);
    if (rows.empty()) return std::nullopt;
    const auto& r = rows[0];
    return BusPosition{r["trip_id"].as<Id>(), r["lat"].as<double>(),
                       r["lng"].as<double>(), r["speed_kmph"].as<double>(),
                       r["updated_at"].as<std::string>()};
}

std::vector<BusPosition> TrackingService::latestPositions() {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    // DISTINCT ON picks the newest row per trip in one query.
    auto rows = tx.exec(
        "SELECT DISTINCT ON (trip_id) trip_id, lat, lng, speed_kmph, updated_at::text "
        "FROM bus_positions ORDER BY trip_id, updated_at DESC, id DESC");
    std::vector<BusPosition> out;
    for (const auto& r : rows) {
        out.push_back(BusPosition{r["trip_id"].as<Id>(), r["lat"].as<double>(),
                                  r["lng"].as<double>(), r["speed_kmph"].as<double>(),
                                  r["updated_at"].as<std::string>()});
    }
    return out;
}

}  // namespace transitlock::tracking
