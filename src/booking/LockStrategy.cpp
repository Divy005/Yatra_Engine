#include "transitlock/booking/LockStrategy.hpp"

#include <chrono>
#include <random>
#include <thread>

#include "transitlock/booking/IdempotencyManager.hpp"

namespace transitlock::booking {

namespace {

// Randomised backoff so retrying threads spread out instead of colliding again.
void backoff(int attempt) {
    static thread_local std::mt19937 rng{std::random_device{}()};
    int base = 1 << std::min(attempt, 6);  // capped exponential (ms)
    std::uniform_int_distribution<int> jitter(0, base);
    std::this_thread::sleep_for(std::chrono::milliseconds(jitter(rng)));
}

BookingResult confirmed(Id booking_id, Id seat_id, std::string seat_no, int attempts) {
    BookingResult r;
    r.outcome    = BookingOutcome::Confirmed;
    r.booking_id = booking_id;
    r.seat_id    = seat_id;
    r.seat_no    = std::move(seat_no);
    r.attempts   = attempts;
    return r;
}

BookingResult terminal(BookingOutcome o, int attempts, std::string detail = "") {
    BookingResult r;
    r.outcome  = o;
    r.attempts = attempts;
    r.detail   = std::move(detail);
    return r;
}

}  // namespace

BookingResult LockStrategy::book(pqxx::connection& conn, const BookingRequest& req,
                                 Options opt) {
    int attempts = 0;
    while (true) {
        ++attempts;
        try {
            pqxx::work tx(conn);

            // Cross-node coordination: serialise writers on a hot trip. Held
            // until the transaction ends, so at most one booker per trip runs
            // the critical section at a time regardless of which server node
            // it lives on.
            if (opt.useAdvisoryLock) {
                tx.exec_params("SELECT pg_advisory_xact_lock($1)", req.trip_id);
            }

            // Idempotency: dedupe retried requests before touching seats.
            if (!req.idempotency_key.empty()) {
                auto claim = IdempotencyManager::claim(tx, req.idempotency_key, req.user_id);
                if (claim.state == IdempotencyManager::State::Replay) {
                    tx.commit();
                    BookingResult r = claim.replay;
                    r.outcome  = BookingOutcome::IdempotentReplay;
                    r.attempts = attempts;
                    return r;
                }
                if (claim.state == IdempotencyManager::State::InFlight) {
                    tx.abort();
                    if (attempts <= opt.maxRetries) { backoff(attempts); continue; }
                    return terminal(BookingOutcome::Conflict, attempts, "idempotency in-flight");
                }
                // Fresh: we own the key; fall through and book.
            }

            SeatAcquire acq = acquireSeat(tx, req);
            switch (acq.status) {
                case SeatAcquire::Status::Acquired: {
                    auto ins = tx.exec_params(
                        "INSERT INTO bookings(user_id, trip_id, seat_id, status) "
                        "VALUES ($1, $2, $3, 'confirmed') RETURNING id",
                        req.user_id, req.trip_id, acq.seat_id);
                    Id booking_id = ins[0][0].as<Id>();
                    BookingResult r = confirmed(booking_id, acq.seat_id, acq.seat_no, attempts);
                    if (!req.idempotency_key.empty()) {
                        IdempotencyManager::complete(tx, req.idempotency_key, r);
                    }
                    tx.commit();
                    return r;
                }
                case SeatAcquire::Status::Conflict:
                    tx.abort();
                    if (attempts <= opt.maxRetries) { backoff(attempts); continue; }
                    return terminal(BookingOutcome::Conflict, attempts);
                case SeatAcquire::Status::Taken:
                    tx.abort();
                    return terminal(BookingOutcome::SeatTaken, attempts);
                case SeatAcquire::Status::NotFound:
                    tx.abort();
                    return terminal(BookingOutcome::SeatNotFound, attempts);
                case SeatAcquire::Status::TripFull:
                    tx.abort();
                    return terminal(BookingOutcome::TripFull, attempts);
            }
        } catch (const pqxx::deadlock_detected&) {
            // PostgreSQL broke a deadlock by aborting us; retry the whole txn.
            if (attempts <= opt.maxRetries) { backoff(attempts); continue; }
            return terminal(BookingOutcome::Conflict, attempts, "deadlock");
        } catch (const pqxx::serialization_failure&) {
            if (attempts <= opt.maxRetries) { backoff(attempts); continue; }
            return terminal(BookingOutcome::Conflict, attempts, "serialization_failure");
        } catch (const pqxx::unique_violation&) {
            // The partial unique index (uniq_confirmed_seat) caught a
            // double-book race the application logic missed. Safe to retry:
            // the seat now reads as taken.
            if (attempts <= opt.maxRetries) { backoff(attempts); continue; }
            return terminal(BookingOutcome::SeatTaken, attempts, "unique_violation");
        }
    }
}

// --------------------------- Pessimistic -----------------------------------
LockStrategy::SeatAcquire
PessimisticLock::acquireSeat(pqxx::work& tx, const BookingRequest& req) {
    pqxx::result rows;
    if (req.seat_no.empty()) {
        // "Any seat": lock the first available row, skipping rows already
        // locked by concurrent bookers so they never queue on each other.
        rows = tx.exec_params(
            "SELECT id, seat_no FROM seats "
            "WHERE trip_id = $1 AND status = 'available' "
            "ORDER BY id LIMIT 1 FOR UPDATE SKIP LOCKED",
            req.trip_id);
        if (rows.empty()) return {SeatAcquire::Status::TripFull, -1, ""};
    } else {
        rows = tx.exec_params(
            "SELECT id, seat_no, status FROM seats "
            "WHERE trip_id = $1 AND seat_no = $2 FOR UPDATE",
            req.trip_id, req.seat_no);
        if (rows.empty()) return {SeatAcquire::Status::NotFound, -1, req.seat_no};
        if (rows[0]["status"].as<std::string>() != "available")
            return {SeatAcquire::Status::Taken, -1, req.seat_no};
    }

    Id seat_id = rows[0]["id"].as<Id>();
    std::string seat_no = rows[0]["seat_no"].as<std::string>();
    tx.exec_params(
        "UPDATE seats SET status = 'booked', version = version + 1 WHERE id = $1",
        seat_id);
    return {SeatAcquire::Status::Acquired, seat_id, seat_no};
}

// --------------------------- Optimistic ------------------------------------
LockStrategy::SeatAcquire
OptimisticLock::acquireSeat(pqxx::work& tx, const BookingRequest& req) {
    // Read the candidate seat and its version WITHOUT locking.
    pqxx::result rows;
    if (req.seat_no.empty()) {
        rows = tx.exec_params(
            "SELECT id, seat_no, version FROM seats "
            "WHERE trip_id = $1 AND status = 'available' ORDER BY id LIMIT 1",
            req.trip_id);
        if (rows.empty()) return {SeatAcquire::Status::TripFull, -1, ""};
    } else {
        rows = tx.exec_params(
            "SELECT id, seat_no, status, version FROM seats "
            "WHERE trip_id = $1 AND seat_no = $2",
            req.trip_id, req.seat_no);
        if (rows.empty()) return {SeatAcquire::Status::NotFound, -1, req.seat_no};
        if (rows[0]["status"].as<std::string>() != "available")
            return {SeatAcquire::Status::Taken, -1, req.seat_no};
    }

    Id seat_id         = rows[0]["id"].as<Id>();
    std::string seat_no = rows[0]["seat_no"].as<std::string>();
    std::int64_t version = rows[0]["version"].as<std::int64_t>();

    // Compare-and-swap: only succeeds if nobody changed the row since we read
    // it. Zero rows affected == lost the race == Conflict (retry).
    auto upd = tx.exec_params(
        "UPDATE seats SET status = 'booked', version = version + 1 "
        "WHERE id = $1 AND version = $2 AND status = 'available'",
        seat_id, version);
    if (upd.affected_rows() == 0)
        return {SeatAcquire::Status::Conflict, seat_id, seat_no};

    return {SeatAcquire::Status::Acquired, seat_id, seat_no};
}

std::unique_ptr<LockStrategy> makeLockStrategy(const std::string& kind) {
    if (kind == "optimistic") return std::make_unique<OptimisticLock>();
    return std::make_unique<PessimisticLock>();
}

}  // namespace transitlock::booking
