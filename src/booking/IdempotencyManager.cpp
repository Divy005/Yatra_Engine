#include "transitlock/booking/IdempotencyManager.hpp"

namespace transitlock::booking {

IdempotencyManager::Claim
IdempotencyManager::claim(pqxx::work& tx, const std::string& key, Id user_id) {
    // Reserve the key. ON CONFLICT DO NOTHING makes this a race-safe test:
    // exactly one concurrent transaction inserts the row; the rest see 0 rows
    // affected and fall through to inspect the stored response.
    auto ins = tx.exec_params(
        "INSERT INTO idempotency_keys(key, user_id, response) "
        "VALUES ($1, $2, $3) ON CONFLICT (key) DO NOTHING",
        key, user_id, kPending);

    if (ins.affected_rows() == 1) {
        return {State::Fresh, {}};
    }

    // Key already exists: either the original request finished (Replay) or it
    // is still running in another transaction (InFlight).
    auto row = tx.exec_params(
        "SELECT response FROM idempotency_keys WHERE key = $1", key);
    const std::string response = row.empty() ? std::string(kPending)
                                             : row[0][0].as<std::string>();
    if (response == kPending) {
        return {State::InFlight, {}};
    }
    return {State::Replay, BookingResult::deserialize(response)};
}

void IdempotencyManager::complete(pqxx::work& tx, const std::string& key,
                                  const BookingResult& r) {
    tx.exec_params("UPDATE idempotency_keys SET response = $2 WHERE key = $1",
                   key, r.serialize());
}

}  // namespace transitlock::booking
