#pragma once
#include <optional>
#include <vector>

#include "transitlock/domain/Entities.hpp"
#include "transitlock/util/EventLogger.hpp"

namespace transitlock::tracking {

using domain::BusPosition;
using domain::Id;

// Write path for live positions and read path for clients polling "where is my
// bus". Each update is an append (history retained); latestPosition reads the
// most recent row. Publishes PositionUpdated events (Observer).
class TrackingService : public util::Observable {
public:
    void updatePosition(Id trip_id, double lat, double lng, double speed_kmph);

    std::optional<BusPosition> latestPosition(Id trip_id);
    std::vector<BusPosition> latestPositions();  // one per active trip
};

}  // namespace transitlock::tracking
