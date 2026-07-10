#pragma once
#include <pqxx/pqxx>

#include "transitlock/booking/BookingTypes.hpp"

namespace transitlock::booking {

// Makes retried booking requests safe: a request carrying an idempotency key
// is executed at most once. The claim happens *inside* the booking transaction
// so the key reservation and the seat reservation commit or roll back together.
class IdempotencyManager {
public:
    enum class State {
        Fresh,     // key is ours now; proceed with the booking
        Replay,    // key already completed; use the stored result, do NOT re-book
        InFlight,  // a concurrent duplicate holds the key; caller should retry
    };

    struct Claim {
        State        state;
        BookingResult replay;  // valid only when state == Replay
    };

    // Try to claim `key` within transaction `tx`.
    static Claim claim(pqxx::work& tx, const std::string& key, Id user_id);

    // Record the final result against the key (call before committing).
    static void complete(pqxx::work& tx, const std::string& key, const BookingResult& r);

private:
    static constexpr const char* kPending = "PENDING";
};

}  // namespace transitlock::booking
