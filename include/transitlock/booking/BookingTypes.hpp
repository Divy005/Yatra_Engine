#pragma once
#include <string>

#include "transitlock/domain/Entities.hpp"

namespace transitlock::booking {

using domain::Id;

// A request to reserve a seat on a trip.
struct BookingRequest {
    Id          user_id{};
    Id          trip_id{};
    std::string seat_no;          // specific seat, or empty = "any available seat"
    std::string idempotency_key;  // optional; retries with the same key are deduped
};

enum class BookingOutcome {
    Confirmed,          // seat reserved by this call
    IdempotentReplay,   // duplicate request; original result returned, no re-booking
    SeatTaken,          // named seat exists but is not available
    SeatNotFound,       // named seat does not exist on this trip
    TripFull,           // "any seat" requested but none available
    Conflict,           // optimistic version clash after exhausting retries
};

struct BookingResult {
    BookingOutcome outcome{BookingOutcome::Conflict};
    Id             booking_id{-1};
    Id             seat_id{-1};
    std::string    seat_no;
    int            attempts{1};   // how many tries the strategy needed
    std::string    detail;

    bool ok() const {
        return outcome == BookingOutcome::Confirmed ||
               outcome == BookingOutcome::IdempotentReplay;
    }
    const char* outcomeName() const;

    // Compact string persisted in idempotency_keys.response and replayed.
    std::string serialize() const;
    static BookingResult deserialize(const std::string& s);
};

}  // namespace transitlock::booking
