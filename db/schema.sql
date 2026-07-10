-- ============================================================================
-- TransitLock schema
-- Three subsystems share one PostgreSQL database:
--   1. Booking   (concurrency-controlled seat reservation)
--   2. Routing   (weighted stop-graph; also readable by pgRouting)
--   3. Tracking  (live simulated bus positions)
-- ============================================================================

DROP TABLE IF EXISTS bus_positions   CASCADE;
DROP TABLE IF EXISTS idempotency_keys CASCADE;
DROP TABLE IF EXISTS bookings         CASCADE;
DROP TABLE IF EXISTS waitlist         CASCADE;
DROP TABLE IF EXISTS seats            CASCADE;
DROP TABLE IF EXISTS trips            CASCADE;
DROP TABLE IF EXISTS routes           CASCADE;
DROP TABLE IF EXISTS edges            CASCADE;
DROP TABLE IF EXISTS stops            CASCADE;
DROP TABLE IF EXISTS buses            CASCADE;
DROP TABLE IF EXISTS users            CASCADE;

-- ---------------------------------------------------------------------------
-- Core entities
-- ---------------------------------------------------------------------------
CREATE TABLE users (
    id          BIGSERIAL   PRIMARY KEY,
    name        TEXT        NOT NULL,
    email       TEXT        NOT NULL UNIQUE,
    created_at  TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE buses (
    id           BIGSERIAL   PRIMARY KEY,
    name         TEXT    NOT NULL,
    operator     TEXT    NOT NULL DEFAULT 'TransitLock',
    total_seats  INT     NOT NULL CHECK (total_seats > 0)
);

-- Stops double as the nodes of the routing graph.
CREATE TABLE stops (
    id    BIGSERIAL   PRIMARY KEY,
    name  TEXT             NOT NULL,
    lat   DOUBLE PRECISION NOT NULL,
    lng   DOUBLE PRECISION NOT NULL
);

-- ---------------------------------------------------------------------------
-- Routing graph: directed weighted edges between stops.
-- pgRouting (pgr_dijkstra) can read this table directly, so the in-memory
-- C++ implementation and the in-database implementation share one source
-- of truth. effective_time_min is the weight A* / Dijkstra minimise.
-- ---------------------------------------------------------------------------
CREATE TABLE edges (
    id             BIGSERIAL   PRIMARY KEY,
    from_stop      BIGINT NOT NULL REFERENCES stops(id),
    to_stop        BIGINT NOT NULL REFERENCES stops(id),
    distance_km    DOUBLE PRECISION NOT NULL CHECK (distance_km >= 0),
    avg_time_min   DOUBLE PRECISION NOT NULL CHECK (avg_time_min >= 0),
    traffic_factor DOUBLE PRECISION NOT NULL DEFAULT 1.0 CHECK (traffic_factor > 0),
    UNIQUE (from_stop, to_stop)
);

-- Convenience view: the weight actually used for "fastest" routing.
CREATE OR REPLACE VIEW edge_cost AS
    SELECT id,
           from_stop,
           to_stop,
           distance_km,
           avg_time_min * traffic_factor AS effective_time_min
    FROM edges;

-- ---------------------------------------------------------------------------
-- Trips: a bus running a named origin->dest route at a departure time.
-- ---------------------------------------------------------------------------
CREATE TABLE routes (
    id          BIGSERIAL   PRIMARY KEY,
    name        TEXT   NOT NULL,
    origin_stop BIGINT NOT NULL REFERENCES stops(id),
    dest_stop   BIGINT NOT NULL REFERENCES stops(id)
);

CREATE TABLE trips (
    id           BIGSERIAL   PRIMARY KEY,
    bus_id       BIGINT      NOT NULL REFERENCES buses(id),
    route_id     BIGINT      NOT NULL REFERENCES routes(id),
    depart_time  TIMESTAMPTZ NOT NULL,
    status       TEXT        NOT NULL DEFAULT 'scheduled'
                 CHECK (status IN ('scheduled','boarding','departed','arrived','cancelled'))
);

-- ---------------------------------------------------------------------------
-- Seats & bookings — the concurrency-control core.
--   seats.status : available -> held -> booked
--   seats.version: optimistic-lock counter, bumped on every state change
-- ---------------------------------------------------------------------------
CREATE TABLE seats (
    id       BIGSERIAL   PRIMARY KEY,
    trip_id  BIGINT NOT NULL REFERENCES trips(id),
    seat_no  TEXT   NOT NULL,
    status   TEXT   NOT NULL DEFAULT 'available'
             CHECK (status IN ('available','held','booked')),
    version  BIGINT NOT NULL DEFAULT 0,
    UNIQUE (trip_id, seat_no)
);

CREATE TABLE bookings (
    id          BIGSERIAL   PRIMARY KEY,
    user_id     BIGINT      NOT NULL REFERENCES users(id),
    trip_id     BIGINT      NOT NULL REFERENCES trips(id),
    seat_id     BIGINT      NOT NULL REFERENCES seats(id),
    status      TEXT        NOT NULL DEFAULT 'confirmed'
                CHECK (status IN ('confirmed','cancelled')),
    created_at  TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- A seat can only have one *confirmed* booking at a time. This partial
-- unique index is the last-line-of-defence DB invariant behind all the
-- application-level locking: even a logic bug cannot double-book, the
-- second INSERT/UPDATE simply raises a unique_violation.
CREATE UNIQUE INDEX uniq_confirmed_seat
    ON bookings(seat_id) WHERE (status = 'confirmed');

-- Waitlist queue, drained with SELECT ... FOR UPDATE SKIP LOCKED.
CREATE TABLE waitlist (
    id          BIGSERIAL   PRIMARY KEY,
    trip_id     BIGINT      NOT NULL REFERENCES trips(id),
    user_id     BIGINT      NOT NULL REFERENCES users(id),
    created_at  TIMESTAMPTZ NOT NULL DEFAULT now(),
    fulfilled   BOOLEAN     NOT NULL DEFAULT FALSE
);

-- Idempotency: a retried booking request returns the stored result
-- instead of performing the booking a second time.
CREATE TABLE idempotency_keys (
    key         TEXT        PRIMARY KEY,
    user_id     BIGINT      NOT NULL REFERENCES users(id),
    response    TEXT        NOT NULL,
    created_at  TIMESTAMPTZ NOT NULL DEFAULT now()
);

-- ---------------------------------------------------------------------------
-- Tracking: latest simulated position per trip.
-- ---------------------------------------------------------------------------
CREATE TABLE bus_positions (
    id          BIGSERIAL   PRIMARY KEY,
    trip_id     BIGINT      NOT NULL REFERENCES trips(id),
    lat         DOUBLE PRECISION NOT NULL,
    lng         DOUBLE PRECISION NOT NULL,
    speed_kmph  DOUBLE PRECISION NOT NULL DEFAULT 0,
    updated_at  TIMESTAMPTZ NOT NULL DEFAULT now()
);
CREATE INDEX idx_bus_positions_trip ON bus_positions(trip_id, updated_at DESC);
