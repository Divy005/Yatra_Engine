#include "transitlock/booking/BookingService.hpp"

#include "transitlock/db/ConnectionPool.hpp"

namespace transitlock::booking {

using util::EventType;

BookingResult BookingService::book(const BookingRequest& req) {
    auto lease = db::ConnectionPool::instance().acquire();
    BookingResult r = strategy_->book(lease.conn(), req, options_);

    if (r.attempts > 1 && r.outcome != BookingOutcome::IdempotentReplay) {
        notify(EventType::BookingRetried,
               "seat " + (req.seat_no.empty() ? std::string("<any>") : req.seat_no) +
                   " needed " + std::to_string(r.attempts) + " attempts");
    }

    switch (r.outcome) {
        case BookingOutcome::Confirmed:
            notify(EventType::BookingConfirmed,
                   "booking#" + std::to_string(r.booking_id) + " seat " + r.seat_no +
                       " (trip " + std::to_string(req.trip_id) + ")");
            break;
        case BookingOutcome::IdempotentReplay:
            notify(EventType::IdempotentHit,
                   "key '" + req.idempotency_key + "' replayed booking#" +
                       std::to_string(r.booking_id));
            break;
        case BookingOutcome::Conflict:
            notify(EventType::BookingConflict,
                   "gave up after " + std::to_string(r.attempts) + " attempts");
            break;
        case BookingOutcome::SeatTaken:
        case BookingOutcome::SeatNotFound:
        case BookingOutcome::TripFull:
            notify(EventType::BookingRejected,
                   std::string(r.outcomeName()) + " for trip " +
                       std::to_string(req.trip_id));
            break;
    }
    return r;
}

void BookingService::addToWaitlist(Id trip_id, Id user_id) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    tx.exec_params("INSERT INTO waitlist(trip_id, user_id) VALUES ($1, $2)",
                   trip_id, user_id);
    tx.commit();
    notify(EventType::WaitlistAdded,
           "user " + std::to_string(user_id) + " waitlisted for trip " +
               std::to_string(trip_id));
}

std::optional<Id> BookingService::popNextWaitlisted(Id trip_id) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    // SKIP LOCKED: concurrent drainers each grab a different unlocked head of
    // the queue instead of contending for the same row.
    auto rows = tx.exec_params(
        "SELECT id, user_id FROM waitlist "
        "WHERE trip_id = $1 AND NOT fulfilled "
        "ORDER BY created_at LIMIT 1 FOR UPDATE SKIP LOCKED",
        trip_id);
    if (rows.empty()) {
        tx.commit();
        return std::nullopt;
    }
    Id wid = rows[0]["id"].as<Id>();
    Id uid = rows[0]["user_id"].as<Id>();
    tx.exec_params("UPDATE waitlist SET fulfilled = TRUE WHERE id = $1", wid);
    tx.commit();
    notify(EventType::WaitlistFulfilled,
           "fulfilled waitlist#" + std::to_string(wid) + " (user " +
               std::to_string(uid) + ")");
    return wid;
}

int BookingService::availableSeats(Id trip_id) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    auto r = tx.exec_params(
        "SELECT count(*) FROM seats WHERE trip_id = $1 AND status = 'available'",
        trip_id);
    return r[0][0].as<int>();
}

int BookingService::confirmedBookings(Id trip_id) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    auto r = tx.exec_params(
        "SELECT count(*) FROM bookings WHERE trip_id = $1 AND status = 'confirmed'",
        trip_id);
    return r[0][0].as<int>();
}

void BookingService::resetTrip(Id trip_id) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    tx.exec_params("DELETE FROM bookings WHERE trip_id = $1", trip_id);
    tx.exec_params("DELETE FROM idempotency_keys WHERE key LIKE $1",
                   "trip" + std::to_string(trip_id) + "-%");
    tx.exec_params(
        "UPDATE seats SET status = 'available', version = version + 1 "
        "WHERE trip_id = $1",
        trip_id);
    tx.exec_params("DELETE FROM waitlist WHERE trip_id = $1", trip_id);
    tx.commit();
}

}  // namespace transitlock::booking
