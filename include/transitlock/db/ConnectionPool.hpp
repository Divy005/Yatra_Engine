#pragma once
#include <condition_variable>
#include <memory>
#include <mutex>
#include <queue>

#include <pqxx/pqxx>

#include "transitlock/db/DbConfig.hpp"

namespace transitlock::db {

// ---------------------------------------------------------------------------
// ConnectionPool — Singleton.
//
// A fixed-size pool of live libpqxx connections shared across all worker
// threads. Opening a PostgreSQL connection per request would dominate the
// cost of a booking, so threads borrow a connection for the duration of one
// transaction and return it. acquire() blocks when the pool is drained, which
// naturally bounds the concurrency hitting the database.
//
// Borrowing is RAII: acquire() returns a Lease; when the Lease goes out of
// scope the connection is returned to the pool automatically, even if the
// transaction threw.
// ---------------------------------------------------------------------------
class ConnectionPool {
public:
    class Lease {
    public:
        Lease(ConnectionPool* pool, std::unique_ptr<pqxx::connection> conn)
            : pool_(pool), conn_(std::move(conn)) {}

        Lease(Lease&& other) noexcept
            : pool_(other.pool_), conn_(std::move(other.conn_)) {
            other.pool_ = nullptr;
        }
        Lease& operator=(Lease&&) = delete;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;

        ~Lease() {
            if (pool_ && conn_) pool_->release(std::move(conn_));
        }

        pqxx::connection& conn() { return *conn_; }
        pqxx::connection* operator->() { return conn_.get(); }

    private:
        ConnectionPool* pool_;
        std::unique_ptr<pqxx::connection> conn_;
    };

    static ConnectionPool& instance();

    // Opens `size` connections. Must be called once before acquire(). Safe to
    // call again to reconfigure (drops existing connections).
    void configure(const DbConfig& cfg, std::size_t size);

    // Borrow a connection, blocking until one is available.
    Lease acquire();

    std::size_t size() const { return size_; }

private:
    ConnectionPool() = default;
    void release(std::unique_ptr<pqxx::connection> conn);

    friend class Lease;

    DbConfig cfg_;
    std::size_t size_ = 0;
    std::mutex mu_;
    std::condition_variable cv_;
    std::queue<std::unique_ptr<pqxx::connection>> idle_;
};

}  // namespace transitlock::db
