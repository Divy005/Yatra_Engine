#!/usr/bin/env bash
# ============================================================================
# setup_db.sh — bring up a local PostgreSQL cluster and load the TransitLock
# schema + seed data (and pgRouting, if available). Idempotent-ish: safe to
# re-run; it recreates the schema each time.
#
# Env overrides: PGDATA (default ./.pgdata), PGPORT (5432), PGUSER (postgres).
# ============================================================================
set -euo pipefail
cd "$(dirname "$0")/.."

PGDATA="${PGDATA:-$PWD/.pgdata}"
PGPORT="${PGPORT:-5432}"
PGUSER="${PGUSER:-postgres}"
PGDATABASE="${PGDATABASE:-transitlock}"
PGBIN="$(pg_config --bindir 2>/dev/null || echo /usr/lib/postgresql/16/bin)"
export PGPASSWORD="${PGPASSWORD:-postgres}"

echo "Using PGDATA=$PGDATA  port=$PGPORT  bin=$PGBIN"

if [ ! -f "$PGDATA/PG_VERSION" ]; then
  echo "initdb ..."
  "$PGBIN/initdb" -D "$PGDATA" -U "$PGUSER" --auth=trust -E UTF8 >/dev/null
fi

if ! "$PGBIN/pg_ctl" -D "$PGDATA" status >/dev/null 2>&1; then
  echo "starting server ..."
  "$PGBIN/pg_ctl" -D "$PGDATA" -l "$PGDATA/logfile" -o "-p $PGPORT" start
  sleep 1
fi

createdb -h localhost -p "$PGPORT" -U "$PGUSER" "$PGDATABASE" 2>/dev/null || true
psql -h localhost -p "$PGPORT" -U "$PGUSER" -d "$PGDATABASE" \
     -c "ALTER USER $PGUSER PASSWORD '$PGPASSWORD';" >/dev/null 2>&1 || true

echo "loading schema + seed ..."
psql -h localhost -p "$PGPORT" -U "$PGUSER" -d "$PGDATABASE" -v ON_ERROR_STOP=1 -f db/schema.sql >/dev/null
psql -h localhost -p "$PGPORT" -U "$PGUSER" -d "$PGDATABASE" -v ON_ERROR_STOP=1 -f db/seed.sql   >/dev/null

# pgRouting is optional; enable it if the extension is present.
if psql -h localhost -p "$PGPORT" -U "$PGUSER" -d "$PGDATABASE" -tAc \
     "SELECT 1 FROM pg_available_extensions WHERE name='pgrouting'" | grep -q 1; then
  psql -h localhost -p "$PGPORT" -U "$PGUSER" -d "$PGDATABASE" \
       -c "CREATE EXTENSION IF NOT EXISTS pgrouting CASCADE;" >/dev/null
  echo "pgRouting enabled."
else
  echo "pgRouting not installed (optional) — the C++ strategies still work."
fi

echo "Done. Connect with: psql -h localhost -p $PGPORT -U $PGUSER -d $PGDATABASE"
