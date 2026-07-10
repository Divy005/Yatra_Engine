#!/usr/bin/env bash
# ============================================================================
# run_all.sh — build everything, run the unit tests, and drive every demo.
# Assumes the database is up (run scripts/setup_db.sh first).
# ============================================================================
set -euo pipefail
cd "$(dirname "$0")/.."

export TRANSITLOCK_DB_HOST="${TRANSITLOCK_DB_HOST:-localhost}"
export PGPASSWORD="${PGPASSWORD:-postgres}"

echo "### building"
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j"$(nproc)" >/dev/null
echo "build ok"

echo; echo "### unit tests"
./build/unit_tests

echo; echo "### feature demo (routing, booking, idempotency, waitlist, tracking)"
./build/transitlock all

echo; echo "### concurrency stress — pessimistic vs optimistic"
./build/booking_stress pessimistic 500 20 32
./build/booking_stress optimistic  500 20 32
echo "### extreme: 1000 threads, 1 seat"
./build/booking_stress pessimistic 1000 1 48

echo; echo "### DBMS demos (deadlock + isolation levels)"
./scripts/concurrency_demos.sh

echo; echo "All demos complete."
