#pragma once
#include <memory>
#include <optional>

#include "transitlock/booking/BookingTypes.hpp"
#include "transitlock/booking/LockStrategy.hpp"
#include "transitlock/util/EventLogger.hpp"

namespace transitlock::booking {

// Orchestrates seat booking: borrows a pooled connection, delegates the
// concurrency-control discipline to a LockStrategy, and publishes domain
// events to observers (Observer pattern via util::Observable).
class BookingService : public util::Observable {
public:
    explicit BookingService(std::shared_ptr<LockStrategy> strategy,
                            LockStrategy::Options options = {})
        : strategy_(std::move(strategy)), options_(options) {}

    void setStrategy(std::shared_ptr<LockStrategy> s) { strategy_ = std::move(s); }
    void setOptions(LockStrategy::Options o) { options_ = o; }
    const LockStrategy& strategy() const { return *strategy_; }

    BookingResult book(const BookingRequest& req);

    // --- Waitlist: FIFO queue drained with FOR UPDATE SKIP LOCKED so many
    // workers can pop distinct entries without blocking one another. ---
    void addToWaitlist(Id trip_id, Id user_id);
    std::optional<Id> popNextWaitlisted(Id trip_id);  // returns waitlist row id

    // --- Read helpers / admin (used by demos and tests) ---
    int availableSeats(Id trip_id);
    int confirmedBookings(Id trip_id);
    void resetTrip(Id trip_id);  // release all seats + delete bookings/idempotency

private:
    std::shared_ptr<LockStrategy> strategy_;
    LockStrategy::Options options_;
};

}  // namespace transitlock::booking
