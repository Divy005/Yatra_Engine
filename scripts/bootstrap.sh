#!/usr/bin/env bash
# ============================================================================
# bootstrap.sh — best-effort one-shot environment setup for a fresh machine or
# CI runner. Installs the C++/Postgres dependencies (if missing), brings up a
# local PostgreSQL cluster and loads the schema, so `unit_tests` and the demos
# can run immediately. Every step is best-effort and never aborts the caller.
# ============================================================================
cd "$(dirname "$0")/.." || exit 0

# 1. Dependencies (no-op if already present).
if ! pkg-config --exists libpqxx 2>/dev/null; then
  sudo apt-get update -y            >/dev/null 2>&1 || apt-get update -y            >/dev/null 2>&1 || true
  sudo apt-get install -y libpqxx-dev libpq-dev postgresql >/dev/null 2>&1 \
    || apt-get install -y libpqxx-dev libpq-dev postgresql >/dev/null 2>&1 || true
fi

# 2. Database (uses a repo-local cluster under .pgdata).
export PGDATA="${PGDATA:-$PWD/.pgdata}" PGPORT="${PGPORT:-5432}"
export PGUSER="${PGUSER:-postgres}" PGPASSWORD="${PGPASSWORD:-postgres}"
export PGDATABASE="${PGDATABASE:-transitlock}" TRANSITLOCK_DB_HOST=localhost
# initdb/pg_ctl refuse to run as root — drop to the postgres user if needed.
if [ "$(id -u)" = "0" ] && id postgres >/dev/null 2>&1; then
  mkdir -p "$PGDATA" && chown -R postgres:postgres "$PGDATA"
  sudo -u postgres --preserve-env=PGDATA,PGPORT,PGUSER,PGPASSWORD,PGDATABASE \
    bash scripts/setup_db.sh >/dev/null 2>&1 || true
else
  bash scripts/setup_db.sh >/dev/null 2>&1 || true
fi

echo "TransitLock bootstrap complete (best-effort). Build: cmake -B build -S . && cmake --build build -j"
