# TransitLock

A bus **booking, routing & tracking** system in modern C++17 on PostgreSQL.
Two hard subsystems tied together by clean OOP:

1. **Booking** — a concurrency-safe seat-reservation engine (pessimistic /
   optimistic locking, `pg_advisory_lock` coordination across nodes, idempotent
   requests, `SKIP LOCKED` waitlist) that guarantees **no double-booking** under
   thousands of concurrent requests.
2. **Routing** — Dijkstra and A\* shortest/fastest-path over a weighted
   stop-graph, benchmarked against in-database **pgRouting**.
3. **Tracking** — a simulated live-position feed written to PostgreSQL and
   polled by clients.

Everything here builds and runs against a **real PostgreSQL 16** instance —
the concurrency claims are proven by an included stress harness, not asserted.

---

## Why it's built this way (design patterns)

| Pattern | Where | Why |
|---|---|---|
| **Singleton** | `ConnectionPool` | one shared, thread-safe pool of libpqxx connections; borrowing is RAII |
| **Strategy** | `LockStrategy` → `Pessimistic`/`Optimistic`; `PathStrategy` → `Dijkstra`/`AStar`/`PgRouting` | swap the concurrency discipline / the routing algorithm without touching callers — clean symmetry across the two subsystems |
| **Template Method** | `LockStrategy::book()` | idempotency, advisory locking, the booking INSERT, retry/backoff and deadlock handling are shared; only *seat acquisition* differs per strategy |
| **Observer** | `Observable` + `EventLogger` | services publish domain events (`BookingConfirmed`, `Deadlock`, `PositionUpdated`…); loggers/metrics subscribe |
| **Factory** | `makeLockStrategy` / `makePathStrategy` | build a strategy by name (CLI-selectable) |

---

## Architecture

```
              apps/  transitlock · booking_stress · position_simulator
                              │
   ┌──────────────────────────┼──────────────────────────┐
   ▼                          ▼                          ▼
 BookingService          RouteFinder              TrackingService
   │  LockStrategy          │ PathStrategy            │ PositionSimulator
   │  IdempotencyManager    │ (Dijkstra/A*/pgRouting) │
   └──────────────┬─────────┴────────────┬────────────┘
                  ▼                       ▼
            ConnectionPool (Singleton, libpqxx)
                          │
                          ▼
                 PostgreSQL 16  (+ pgRouting)
      users · buses · stops · edges · routes · trips · seats
      bookings · waitlist · idempotency_keys · bus_positions
```

The `stops`/`edges` tables are the **single source of truth**: the C++
in-memory graph and pgRouting's `pgr_dijkstra` read the same rows, which is
what makes the benchmark honest.

```
include/transitlock/   public headers (db, domain, booking, routing, tracking, util)
src/                   implementations
apps/                  CLI demo, stress harness, position simulator
tests/                 dependency-free unit tests (routing + graph)
db/                    schema.sql, seed.sql
scripts/               setup_db.sh, run_all.sh, concurrency_demos.sh
```

---

## Concurrency control — the DBMS core

* **Pessimistic** — `SELECT … FOR UPDATE` row locks; for "any seat",
  `FOR UPDATE SKIP LOCKED` grabs the first free seat while skipping seats other
  bookers are already holding.
* **Optimistic** — a `version` column CAS: read unlocked, then
  `UPDATE … WHERE id=$1 AND version=$2`; zero rows affected means someone else
  won the race → bounded exponential-backoff retry.
* **Idempotency** — the key is claimed *inside* the booking transaction
  (`INSERT … ON CONFLICT DO NOTHING`), so a retried request replays the stored
  result instead of booking twice; racing duplicates resolve to one booking.
* **Cross-node coordination** — optional `pg_advisory_xact_lock(trip)`
  serialises writers on a hot trip across stateless server nodes.
* **Last line of defence** — a partial unique index
  (`uniq_confirmed_seat`) makes a double-booking physically impossible at the
  storage layer, even if the application logic had a bug.
* **Deadlocks & isolation** — reproduced and explained in
  `scripts/concurrency_demos.sh`.

---

## Build & run

**Requirements:** a C++17 compiler, CMake ≥ 3.16, `libpqxx` (`libpqxx-dev`),
and PostgreSQL 16. pgRouting (`postgresql-16-pgrouting`) is optional.

```bash
# 1. Bring up PostgreSQL and load schema + seed (+ pgRouting if present)
./scripts/setup_db.sh

# 2. Build, unit-test and run every demo
./scripts/run_all.sh
```

Or step by step:

```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
export TRANSITLOCK_DB_HOST=localhost PGPASSWORD=postgres

./build/unit_tests                       # routing/graph unit tests (no DB needed)
./build/transitlock all                  # routing, booking, idempotency, waitlist, tracking, benchmark
./build/booking_stress optimistic 1000 40 48   # 1000 threads, 40 seats, optimistic
./build/position_simulator 1 200         # stream live positions for trip 1
./scripts/concurrency_demos.sh           # deadlock + isolation-level demos
```

Connection settings come from the environment
(`TRANSITLOCK_DB_HOST/_PORT/_NAME/_USER/_PASSWORD`, falling back to standard
`PG*` vars), so the same binaries run unchanged across nodes and CI.

---

## What the demos show

**Routing** — shortest-by-distance and fastest-by-time legitimately diverge
(a short but congested corridor), and all three strategies agree on the
optimal cost while A\* expands fewer nodes:

```
SHORTEST (km)   Central -> Eastfield -> Airport   cost 14.00   (dijkstra 8 expanded, astar 4)
FASTEST (min)   Central -> Northgate -> Airport   cost 31.80
BENCHMARK       dijkstra ~1.5 µs   astar ~2 µs   pgrouting ~780 µs / query
```

**Booking stress** — the invariant holds at every scale (verified directly in
SQL: *no seat ever has two confirmed bookings*):

```
1000 threads, 1 seat   -> confirmed=1   (999 rejected)          PASS
1000 threads, 40 seats -> confirmed=40                          PASS
optimistic shows retries (version conflicts); pessimistic blocks instead.
--advisory serialises per-trip and shows the throughput cost.
```

**DBMS demos** — PostgreSQL detects & breaks a deliberate deadlock
(`SQLSTATE 40P01`), and a non-repeatable read appears at `READ COMMITTED` but
not at `REPEATABLE READ`.

---

## Tech

C++17 · CMake · libpqxx · PostgreSQL 16 · pgRouting · std::thread
