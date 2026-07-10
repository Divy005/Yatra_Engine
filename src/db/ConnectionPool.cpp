#include "transitlock/db/ConnectionPool.hpp"

#include <stdexcept>

namespace transitlock::db {

ConnectionPool& ConnectionPool::instance() {
    static ConnectionPool pool;
    return pool;
}

void ConnectionPool::configure(const DbConfig& cfg, std::size_t size) {
    if (size == 0) throw std::invalid_argument("ConnectionPool size must be > 0");
    std::lock_guard<std::mutex> lk(mu_);
    cfg_ = cfg;
    size_ = size;
    // Drop any existing connections and rebuild the pool.
    std::queue<std::unique_ptr<pqxx::connection>> empty;
    idle_.swap(empty);
    for (std::size_t i = 0; i < size; ++i) {
        idle_.push(std::make_unique<pqxx::connection>(cfg_.connString()));
    }
    cv_.notify_all();
}

ConnectionPool::Lease ConnectionPool::acquire() {
    std::unique_lock<std::mutex> lk(mu_);
    if (size_ == 0) throw std::logic_error("ConnectionPool not configured");
    cv_.wait(lk, [this] { return !idle_.empty(); });
    auto conn = std::move(idle_.front());
    idle_.pop();
    lk.unlock();

    // If the connection was dropped by the server, transparently reopen it so
    // callers always receive a usable handle.
    if (!conn->is_open()) {
        conn = std::make_unique<pqxx::connection>(cfg_.connString());
    }
    return Lease(this, std::move(conn));
}

void ConnectionPool::release(std::unique_ptr<pqxx::connection> conn) {
    std::lock_guard<std::mutex> lk(mu_);
    idle_.push(std::move(conn));
    cv_.notify_one();
}

}  // namespace transitlock::db
