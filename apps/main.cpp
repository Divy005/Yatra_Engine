// ============================================================================
// transitlock — flagship CLI demo. Exercises all three subsystems end-to-end
// against PostgreSQL.
//
//   transitlock [section]
//   section: route | book | idempotency | waitlist | track | all  (default all)
// ============================================================================
#include <chrono>
#include <iostream>
#include <memory>
#include <string>

#include "transitlock/booking/BookingService.hpp"
#include "transitlock/db/ConnectionPool.hpp"
#include "transitlock/routing/RouteFinder.hpp"
#include "transitlock/tracking/PositionSimulator.hpp"
#include "transitlock/tracking/TrackingService.hpp"
#include "transitlock/util/EventLogger.hpp"
#include "transitlock/util/Logger.hpp"

using namespace transitlock;

namespace {

void banner(const std::string& title) {
    std::cout << "\n\033[1m==== " << title << " ====\033[0m\n";
}

domain::Id stopId(const std::string& name) {
    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());
    auto r = tx.exec_params("SELECT id FROM stops WHERE name = $1", name);
    return r.empty() ? -1 : r[0][0].as<domain::Id>();
}

// ---------------------------------------------------------------------------
void demoRouting() {
    banner("ROUTING  (Dijkstra vs A*, shortest vs fastest)");
    domain::Id from = stopId("Central");
    domain::Id to   = stopId("Airport");

    for (auto metric : {routing::Graph::Weight::Distance, routing::Graph::Weight::Time}) {
        auto g = routing::Graph::loadFromDb(metric);
        const char* label = metric == routing::Graph::Weight::Distance
                                ? "SHORTEST (km)" : "FASTEST (min)";
        std::cout << "\n" << label << "  Central -> Airport\n";
        for (const char* algo : {"dijkstra", "astar", "pgrouting"}) {
            routing::RouteFinder finder(g, routing::makePathStrategy(algo));
            auto path = finder.find(from, to);
            std::cout << "  [" << algo << "]\t" << finder.describe(path) << "\n";
        }
    }
    std::cout << "\nNote: all three agree on the optimal cost (my Dijkstra/A* vs\n"
                 "      in-database pgRouting); A* expands fewer nodes; and\n"
                 "      shortest-by-distance differs from fastest-by-time.\n";
}

// ---------------------------------------------------------------------------
void demoBenchmark() {
    banner("BENCHMARK  (my Dijkstra/A* vs in-DB pgRouting)");
    domain::Id from = stopId("Central"), to = stopId("Airport");
    auto g = routing::Graph::loadFromDb(routing::Graph::Weight::Distance);
    constexpr int kIters = 2000;

    for (const char* algo : {"dijkstra", "astar", "pgrouting"}) {
        auto strat = routing::makePathStrategy(algo);
        // pgRouting round-trips to PostgreSQL each call, so time it fewer times.
        int iters = std::string(algo) == "pgrouting" ? 200 : kIters;
        auto t0 = std::chrono::steady_clock::now();
        double cost = 0;
        for (int i = 0; i < iters; ++i) cost = strat->find(g, from, to).cost;
        auto t1 = std::chrono::steady_clock::now();
        double us = std::chrono::duration<double, std::micro>(t1 - t0).count() / iters;
        std::cout << "  " << algo << "\tcost " << cost << "  avg "
                  << us << " us/query  (" << iters << " runs)\n";
    }
    std::cout << "\nIn-memory C++ routing is ~orders of magnitude faster per query\n"
                 "than round-tripping to pgRouting, but pgRouting keeps the graph\n"
                 "in the DB — the classic compute-in-app vs compute-in-DB tradeoff.\n";
}

// ---------------------------------------------------------------------------
void demoBooking() {
    banner("BOOKING  (pessimistic locking, single-threaded walk-through)");
    auto svc = booking::BookingService(booking::makeLockStrategy("pessimistic"));
    svc.subscribe(std::make_shared<util::EventLogger>(true));

    const domain::Id trip = 1;
    svc.resetTrip(trip);
    std::cout << "available seats on trip " << trip << ": "
              << svc.availableSeats(trip) << "\n\n";

    booking::BookingRequest r;
    r.user_id = 1; r.trip_id = trip; r.seat_no = "S1";
    auto a = svc.book(r);
    std::cout << "  -> " << a.outcomeName() << " booking#" << a.booking_id << "\n";

    // Same seat again: rejected.
    r.user_id = 2;
    auto b = svc.book(r);
    std::cout << "  -> " << b.outcomeName() << " (expected SeatTaken)\n";

    // "Any seat": grabs the next free one via FOR UPDATE SKIP LOCKED.
    booking::BookingRequest any;
    any.user_id = 3; any.trip_id = trip;  // empty seat_no
    auto c = svc.book(any);
    std::cout << "  -> " << c.outcomeName() << " got seat " << c.seat_no << "\n";
    std::cout << "confirmed bookings now: " << svc.confirmedBookings(trip) << "\n";
}

// ---------------------------------------------------------------------------
void demoIdempotency() {
    banner("IDEMPOTENCY  (retried request never double-books)");
    auto svc = booking::BookingService(booking::makeLockStrategy("pessimistic"));
    svc.subscribe(std::make_shared<util::EventLogger>(true));
    const domain::Id trip = 1;
    svc.resetTrip(trip);

    booking::BookingRequest r;
    r.user_id = 4; r.trip_id = trip; r.seat_no = "S5";
    r.idempotency_key = "trip1-user4-seatS5";

    auto first = svc.book(r);
    std::cout << "  first  -> " << first.outcomeName()
              << " booking#" << first.booking_id << "\n";

    auto retry = svc.book(r);  // same key: must replay, not re-book
    std::cout << "  retry  -> " << retry.outcomeName()
              << " booking#" << retry.booking_id << "\n";

    std::cout << (first.booking_id == retry.booking_id && svc.confirmedBookings(trip) == 1
                      ? "  OK: identical booking id, only one confirmed booking\n"
                      : "  ERROR: idempotency failed\n");
}

// ---------------------------------------------------------------------------
void demoWaitlist() {
    banner("WAITLIST  (FOR UPDATE SKIP LOCKED queue)");
    auto svc = booking::BookingService(booking::makeLockStrategy("pessimistic"));
    svc.subscribe(std::make_shared<util::EventLogger>(true));
    const domain::Id trip = 1;
    svc.resetTrip(trip);

    for (domain::Id u : {1, 2, 3}) svc.addToWaitlist(trip, u);
    std::cout << "draining waitlist...\n";
    while (auto id = svc.popNextWaitlisted(trip)) {
        std::cout << "  popped waitlist entry #" << *id << "\n";
    }
    std::cout << "  queue empty\n";
}

// ---------------------------------------------------------------------------
void demoTracking() {
    banner("TRACKING  (simulated live positions along A* route)");
    auto g = routing::Graph::loadFromDb(routing::Graph::Weight::Distance);
    routing::RouteFinder finder(std::move(g), routing::makePathStrategy("astar"));

    tracking::TrackingService svc;
    svc.subscribe(std::make_shared<util::EventLogger>(true));
    tracking::PositionSimulator sim(svc);

    tracking::PositionSimulator::Options opt;
    opt.intervalMs = 0;        // no wall-clock delay in the demo
    opt.stepsPerSegment = 2;
    int n = sim.runTrip(1, finder, opt);

    auto last = svc.latestPosition(1);
    std::cout << "wrote " << n << " updates; final position ("
              << (last ? last->lat : 0) << ", " << (last ? last->lng : 0) << ")\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::string section = argc > 1 ? argv[1] : "all";
    db::ConnectionPool::instance().configure(db::DbConfig::fromEnv(), 8);

    std::cout << "TransitLock — bus booking, routing & tracking\n";
    try {
        if (section == "route" || section == "all") demoRouting();
        if (section == "bench" || section == "all") demoBenchmark();
        if (section == "book" || section == "all") demoBooking();
        if (section == "idempotency" || section == "all") demoIdempotency();
        if (section == "waitlist" || section == "all") demoWaitlist();
        if (section == "track" || section == "all") demoTracking();
    } catch (const std::exception& e) {
        std::cerr << "\nERROR: " << e.what() << "\n";
        return 1;
    }
    std::cout << "\nDone.\n";
    return 0;
}
