#!/usr/bin/env bash
# ============================================================================
# concurrency_demos.sh — runnable PostgreSQL concurrency demonstrations that
# back the "DBMS concurrency control" story: deadlock detection/resolution and
# isolation-level effects. Each spins up two real sessions against the live DB.
#
#   PGHOST=localhost PGUSER=postgres PGPASSWORD=postgres ./scripts/concurrency_demos.sh
# ============================================================================
set -u
PGHOST="${PGHOST:-localhost}"; PGUSER="${PGUSER:-postgres}"
PGDATABASE="${PGDATABASE:-transitlock}"
export PGHOST PGUSER PGDATABASE PGPASSWORD="${PGPASSWORD:-postgres}"
PSQL="psql -qAtX"

hr() { printf '\n\033[1m== %s ==\033[0m\n' "$1"; }

# Ensure the two seats we use are free.
$PSQL -c "UPDATE seats SET status='available' WHERE trip_id=1 AND seat_no IN ('S1','S2');" >/dev/null

# ---------------------------------------------------------------------------
hr "DEADLOCK: two transactions lock seats S1,S2 in opposite order"
# Session A: lock S1, wait, then S2.  Session B: lock S2, wait, then S1.
# PostgreSQL's deadlock detector aborts one of them with SQLSTATE 40P01.
$PSQL >/tmp/tl_a.out 2>&1 <<'SQL' &
BEGIN;
SELECT id FROM seats WHERE trip_id=1 AND seat_no='S1' FOR UPDATE;
SELECT pg_sleep(1);
SELECT id FROM seats WHERE trip_id=1 AND seat_no='S2' FOR UPDATE;
COMMIT;
SQL
A_PID=$!
$PSQL >/tmp/tl_b.out 2>&1 <<'SQL' &
BEGIN;
SELECT id FROM seats WHERE trip_id=1 AND seat_no='S2' FOR UPDATE;
SELECT pg_sleep(1);
SELECT id FROM seats WHERE trip_id=1 AND seat_no='S1' FOR UPDATE;
COMMIT;
SQL
B_PID=$!
wait $A_PID; wait $B_PID
echo "session A:"; sed 's/^/  /' /tmp/tl_a.out
echo "session B:"; sed 's/^/  /' /tmp/tl_b.out
if grep -qi "deadlock detected" /tmp/tl_a.out /tmp/tl_b.out; then
  echo "-> PostgreSQL detected and broke the deadlock (one txn aborted, one won)."
  echo "   Fix in application code: always acquire seat locks in a fixed order"
  echo "   (e.g. ORDER BY seat id) so the cycle can never form."
fi

# ---------------------------------------------------------------------------
hr "NON-REPEATABLE READ: READ COMMITTED vs REPEATABLE READ"
$PSQL -c "UPDATE seats SET status='available' WHERE trip_id=1 AND seat_no='S1';" >/dev/null

run_reader() {  # $1 = isolation level
  $PSQL >/tmp/tl_r.out 2>&1 <<SQL &
BEGIN TRANSACTION ISOLATION LEVEL $1;
SELECT 'read#1: '||status FROM seats WHERE trip_id=1 AND seat_no='S1';
SELECT pg_sleep(1.2);
SELECT 'read#2: '||status FROM seats WHERE trip_id=1 AND seat_no='S1';
COMMIT;
SQL
  local rpid=$!
  sleep 0.4  # let read#1 happen, then a writer commits a change mid-transaction
  $PSQL -c "UPDATE seats SET status='booked' WHERE trip_id=1 AND seat_no='S1';" >/dev/null
  wait $rpid
  grep 'read#' /tmp/tl_r.out | sed 's/^/  /'
  $PSQL -c "UPDATE seats SET status='available' WHERE trip_id=1 AND seat_no='S1';" >/dev/null
}

echo "READ COMMITTED (default): the second read sees the writer's commit ->"
run_reader "READ COMMITTED"
echo "REPEATABLE READ: both reads return the same snapshot ->"
run_reader "REPEATABLE READ"
echo
echo "-> READ COMMITTED exposes a non-repeatable read; REPEATABLE READ (snapshot"
echo "   isolation) hides it. TransitLock's booking txns rely on row locks, so"
echo "   they are correct even at READ COMMITTED."
