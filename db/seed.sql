-- ============================================================================
-- TransitLock seed data
-- A small but non-trivial network so routing has interesting choices and
-- booking has real trips/seats. Coordinates are a compact fictional grid
-- (roughly Bangalore-scale spacing) so the Haversine heuristic is admissible.
-- ============================================================================

-- ---- Users ----
INSERT INTO users (name, email) VALUES
    ('Aisha Khan',   'aisha@example.com'),
    ('Bhavesh Rao',  'bhavesh@example.com'),
    ('Chen Wei',     'chen@example.com'),
    ('Divya Nair',   'divya@example.com'),
    ('Emeka Obi',    'emeka@example.com');

-- ---- Buses ----
INSERT INTO buses (name, operator, total_seats) VALUES
    ('Volvo-9600',   'TransitLock', 40),
    ('Scania-Metro', 'TransitLock', 32);

-- ---- Stops (graph nodes) ----
-- id order is used by edges below.
INSERT INTO stops (name, lat, lng) VALUES
    ('Central',      12.9716, 77.5946),  -- 1
    ('Northgate',    13.0200, 77.5900),  -- 2
    ('Eastfield',    12.9800, 77.6400),  -- 3
    ('Southpark',    12.9200, 77.6000),  -- 4
    ('Westend',      12.9700, 77.5400),  -- 5
    ('Airport',      13.1000, 77.6500),  -- 6
    ('Techpark',     12.9350, 77.6900),  -- 7
    ('Lakeside',     12.9500, 77.5600);  -- 8

-- ---- Edges (directed, weighted). Bidirectional roads are inserted both ways.
-- distance_km / avg_time_min are independent so "shortest" (km) and
-- "fastest" (min*traffic) can legitimately disagree.
INSERT INTO edges (from_stop, to_stop, distance_km, avg_time_min, traffic_factor) VALUES
    (1,2, 5.5,  12, 1.0), (2,1, 5.5,  12, 1.0),
    (1,3, 6.0,  10, 1.3), (3,1, 6.0,  10, 1.3),   -- Eastfield road is congested
    (1,4, 6.2,  14, 1.0), (4,1, 6.2,  14, 1.0),
    (1,5, 6.1,  13, 1.0), (5,1, 6.1,  13, 1.0),
    (1,8, 4.5,   9, 1.0), (8,1, 4.5,   9, 1.0),
    (2,6, 9.5,  18, 1.1), (6,2, 9.5,  18, 1.1),
    (3,6, 8.0,  16, 2.2), (6,3, 8.0,  16, 2.2),   -- short hop but heavily jammed
    (3,7, 6.5,  15, 1.2), (7,3, 6.5,  15, 1.2),
    (4,7, 8.5,  17, 1.0), (7,4, 8.5,  17, 1.0),
    (4,8, 5.0,  11, 1.0), (8,4, 5.0,  11, 1.0),
    (5,8, 3.0,   7, 1.0), (8,5, 3.0,   7, 1.0),
    (5,2, 7.0,  15, 1.0), (2,5, 7.0,  15, 1.0),
    (7,6, 11.0, 20, 1.4), (6,7, 11.0, 20, 1.4);   -- Techpark->Airport jammed

-- ---- Routes & trips ----
INSERT INTO routes (name, origin_stop, dest_stop) VALUES
    ('Central-Airport Express', 1, 6),
    ('Central-Techpark',        1, 7);

INSERT INTO trips (bus_id, route_id, depart_time, status) VALUES
    (1, 1, now() + interval '2 hours', 'scheduled'),
    (2, 2, now() + interval '3 hours', 'scheduled');

-- ---- Seats: generate the seat map for each trip from its bus capacity ----
INSERT INTO seats (trip_id, seat_no)
SELECT t.id, s.seat_no
FROM trips t
JOIN buses b ON b.id = t.bus_id
CROSS JOIN LATERAL (
    SELECT 'S' || gs AS seat_no
    FROM generate_series(1, b.total_seats) gs
) s;

-- ---- Initial bus positions (parked at origin) ----
INSERT INTO bus_positions (trip_id, lat, lng, speed_kmph)
SELECT t.id, st.lat, st.lng, 0
FROM trips t
JOIN routes r  ON r.id = t.route_id
JOIN stops  st ON st.id = r.origin_stop;
