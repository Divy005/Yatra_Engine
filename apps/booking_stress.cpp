// ============================================================================
// booking_stress — the headline concurrency proof.
//
// Spawns many threads that hammer a small pool of seats on one trip. Whatever
// the thread count, the invariants must hold:
//   * confirmed bookings == number of distinct seats contended (never more)
//   * no seat is ever confirmed to two users (checked directly in SQL)
//
// Usage:
//   booking_stress [strategy] [threads] [seats] [pool] [--advisory]
//   strategy : pessimistic | optimistic     (default pessimistic)
//   threads  : concurrent booking attempts  (default 200)
//   seats    : distinct seats contended     (default 20)
//   pool     : DB connections               (default 32)
//   --advisory : also take pg_advisory_xact_lock(trip) per booking
// ============================================================================
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "transitlock/booking/BookingService.hpp"
#include "transitlock/db/ConnectionPool.hpp"
#include "transitlock/util/EventLogger.hpp"

using namespace transitlock;
using booking::BookingOutcome;
using booking::BookingRequest;

namespace {
constexpr domain::Id kTrip = 1;

// Direct SQL audit: does any seat have more than one confirmed booking?
int maxBookingsPerSeat(domain::Id trip) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    auto r = tx.exec_params(
        "SELECT coalesce(max(c),0) FROM ("
        "  SELECT count(*) c FROM bookings "
        "  WHERE trip_id = $1 AND status = 'confirmed' GROUP BY seat_id) s",
        trip);
    return r[0][0].as<int>();
}
}  // namespace

int main(int argc, char** argv) {
    std::string strategy = argc > 1 ? argv[1] : "pessimistic";
    int threads = argc > 2 ? std::stoi(argv[2]) : 200;
    int seats   = argc > 3 ? std::stoi(argv[3]) : 20;
    int pool    = argc > 4 ? std::stoi(argv[4]) : 32;
    bool advisory = false;
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--advisory") advisory = true;

    db::ConnectionPool::instance().configure(db::DbConfig::fromEnv(), pool);

    booking::LockStrategy::Options opt;
    opt.useAdvisoryLock = advisory;
    booking::BookingService svc(booking::makeLockStrategy(strategy), opt);

    std::cout << "== booking_stress ==\n"
              << "strategy=" << strategy << "  threads=" << threads
              << "  seats=" << seats << "  pool=" << pool
              << "  advisory=" << (advisory ? "on" : "off") << "\n";

    svc.resetTrip(kTrip);
    int expected = std::min(threads, seats);

    std::atomic<int> confirmed{0}, taken{0}, conflict{0}, other{0}, retried{0};

    // Start gate so all threads launch their booking as simultaneously as
    // possible — maximises real contention.
    std::mutex m;
    std::condition_variable cv;
    bool go = false;

    std::vector<std::thread> workers;
    workers.reserve(threads);
    for (int i = 0; i < threads; ++i) {
        workers.emplace_back([&, i] {
            {
                std::unique_lock<std::mutex> lk(m);
                cv.wait(lk, [&] { return go; });
            }
            BookingRequest req;
            req.user_id = (i % 5) + 1;
            req.trip_id = kTrip;
            req.seat_no = "S" + std::to_string((i % seats) + 1);
            auto r = svc.book(req);
            if (r.attempts > 1) retried.fetch_add(1);
            switch (r.outcome) {
                case BookingOutcome::Confirmed: confirmed.fetch_add(1); break;
                case BookingOutcome::SeatTaken: taken.fetch_add(1); break;
                case BookingOutcome::Conflict:  conflict.fetch_add(1); break;
                default:                        other.fetch_add(1); break;
            }
        });
    }

    auto t0 = std::chrono::steady_clock::now();
    { std::lock_guard<std::mutex> lk(m); go = true; }
    cv.notify_all();
    for (auto& t : workers) t.join();
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    int dbConfirmed = svc.confirmedBookings(kTrip);
    int maxPerSeat  = maxBookingsPerSeat(kTrip);

    std::cout << "\n-- results --\n"
              << "confirmed=" << confirmed.load()
              << "  seat_taken=" << taken.load()
              << "  conflict=" << conflict.load()
              << "  other=" << other.load()
              << "  (retried " << retried.load() << ")\n"
              << "elapsed=" << ms << " ms  ("
              << (ms > 0 ? (threads / ms * 1000.0) : 0) << " req/s)\n"
              << "db confirmed bookings=" << dbConfirmed
              << "  expected=" << expected
              << "  max bookings on any single seat=" << maxPerSeat << "\n\n";

    bool ok = (dbConfirmed == expected) && (maxPerSeat == 1) &&
              (confirmed.load() == expected);
    std::cout << (ok ? "PASS: no double-booking; exactly the available seats sold\n"
                     : "FAIL: invariant violated!\n");
    return ok ? 0 : 1;
}
