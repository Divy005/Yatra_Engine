#pragma once
#include <memory>
#include <string>

#include <pqxx/pqxx>

#include "transitlock/booking/BookingTypes.hpp"

namespace transitlock::booking {

// ---------------------------------------------------------------------------
// Strategy pattern: the concurrency-control discipline used to reserve a seat
// is swappable. PessimisticLock and OptimisticLock differ *only* in how they
// acquire the seat row; everything around it (idempotency, advisory locking,
// the booking INSERT, retry/backoff, deadlock handling) is shared here in the
// base class via a Template Method (book -> acquireSeat).
// ---------------------------------------------------------------------------
class LockStrategy {
public:
    struct Options {
        int  maxRetries      = 8;      // retries for optimistic conflicts / deadlocks
        bool useAdvisoryLock = false;  // pg_advisory_xact_lock(trip) to serialise hot trips across nodes
    };

    virtual ~LockStrategy() = default;
    virtual std::string name() const = 0;

    // Book a seat for `req` on a borrowed connection. Handles the full
    // transaction lifecycle including retries.
    BookingResult book(pqxx::connection& conn, const BookingRequest& req, Options opt);
    BookingResult book(pqxx::connection& conn, const BookingRequest& req) {
        return book(conn, req, Options{});
    }

protected:
    // Result of the strategy-specific seat acquisition step.
    struct SeatAcquire {
        enum class Status { Acquired, Taken, NotFound, TripFull, Conflict } status;
        Id          seat_id = -1;
        std::string seat_no;
    };

    // Acquire (and mark 'booked') a seat inside the caller's transaction.
    // `req.seat_no` empty means "any available seat".
    virtual SeatAcquire acquireSeat(pqxx::work& tx, const BookingRequest& req) = 0;
};

// SELECT ... FOR UPDATE: take a row-level write lock, blocking other writers
// until this transaction commits. Simple and contention-serialising.
class PessimisticLock : public LockStrategy {
public:
    std::string name() const override { return "pessimistic"; }

protected:
    SeatAcquire acquireSeat(pqxx::work& tx, const BookingRequest& req) override;
};

// Version-column CAS: read without locking, then UPDATE ... WHERE version = $v.
// Zero rows affected means someone else moved first -> Conflict -> retry.
class OptimisticLock : public LockStrategy {
public:
    std::string name() const override { return "optimistic"; }

protected:
    SeatAcquire acquireSeat(pqxx::work& tx, const BookingRequest& req) override;
};

std::unique_ptr<LockStrategy> makeLockStrategy(const std::string& kind);

}  // namespace transitlock::booking
