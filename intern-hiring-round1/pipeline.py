#!/usr/bin/env python3
"""
Round 1 - Data Reconstruction pipeline.

Reconstructs ONE clean, combined vehicle-telemetry table from four raw files
of different formats and sensor rates:

    data/raw/vehicle_health.b64        base64 -> gzip -> JSONL  (fuel/oil/odometer, ~60s)
    data/raw/acceleration_data.parquet parquet                 (long/lat accel,   ~1s)
    data/raw/driving_dynamics.jsonl    JSONL (streamed)         (speed/rpm/gear/ign, ~9s)
    data/raw/vehicle_metadata.csv      CSV                      (make/model/year)

Output (data-only, raw is never modified):
    output/cleaned_combined.parquet
    output/audit_log.csv               per-rule row counts (also printed)

Run:  python3 pipeline.py
"""
from __future__ import annotations
import base64, gzip, io, json, os, re, sys
from pathlib import Path
import numpy as np
import pandas as pd

# A genuine vehicle_id is a canonical UUIDv4: version nibble == '4' and
# variant nibble in {8,9,a,b}. All 67 metadata vehicles satisfy this; a handful
# of telemetry rows carry malformed ids (wrong version/variant) with no metadata
# and only single-digit row counts -> corrupt logging artifacts, dropped.
UUID_V4 = re.compile(r"^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$")

# Resolve data/raw relative to this script, whether it lives in round1/ or round1/output/.
_here = Path(__file__).resolve().parent
ROUND1 = _here.parent if (_here.name == "output") else _here
RAW = ROUND1 / "data" / "raw"
OUT = ROUND1 / "output"
OUT.mkdir(parents=True, exist_ok=True)

# ---------------------------------------------------------------------------
# Shared constants
# ---------------------------------------------------------------------------
# Tokens seen standing in for "missing" inside otherwise-numeric string columns.
# to_numeric(errors="coerce") maps all of these (and JSON null) to NaN anyway;
# the set is kept for documentation / auditing only.
JUNK_TOKENS = {"", "-", "null", "N/A", "NaN", "NaT", "ERROR", "#REF!", "None"}

# Valid observation window. The fleet week runs 2026-07-14..~07-21; anything
# outside July 2026 (epoch-1970, year-2099, corrupt strings) is a junk timestamp.
TS_LO = pd.Timestamp("2026-07-01")
TS_HI = pd.Timestamp("2026-08-01")

# Physically-plausible ranges (see WRITEUP for the bimodal evidence behind them).
FUEL_RANGE = (0.0, 100.0)
OIL_RANGE = (0.0, 100.0)
SPEED_RANGE = (0.0, 120.0)      # mph
RPM_RANGE = (0.0, 8000.0)       # gas/diesel redline
ACCEL_ABS_MAX = 3.0             # g; legit driving < ~2g, corruption clusters at 6-40g
ODO_SPIKE_MI = 5.0              # >5 mi change between ~60s samples => >300 mph => spike

# merge_asof tolerances (a fresh slow-sensor reading is carried forward this long)
DYN_TOL = pd.Timedelta("12s")   # dynamics cadence ~9s
HEALTH_TOL = pd.Timedelta("90s")  # health cadence ~60s

AUDIT: list[dict] = []
def log(file: str, rule: str, rows: int, detail: str = "") -> None:
    AUDIT.append({"file": file, "rule": rule, "rows_affected": int(rows), "detail": detail})
    print(f"  [{file:9}] {rule:38} rows={rows:>8}  {detail}")


# ---------------------------------------------------------------------------
# Generic cleaning helpers (shared across files)
# ---------------------------------------------------------------------------
def clean_timestamps(df: pd.DataFrame, file: str) -> pd.DataFrame:
    """Parse timestamps (mixed formats), drop unparseable + out-of-window rows."""
    ts = pd.to_datetime(df["timestamp"], format="mixed", errors="coerce")
    nat = ts.isna()
    log(file, "ts: unparseable dropped (NaT/corrupt)", int(nat.sum()))
    yr = ts.dt.year
    log(file, "ts: epoch-1970 dropped", int((yr == 1970).sum()))
    log(file, "ts: future-2099 dropped", int((yr >= 2027).sum()))
    keep = ts.notna() & (ts >= TS_LO) & (ts < TS_HI)
    df = df.loc[keep].copy()
    df["timestamp"] = ts.loc[keep]
    return df


def to_num_coerce(df: pd.DataFrame, col: str, file: str) -> pd.Series:
    """Coerce a string/object numeric column to float; count junk tokens -> NaN."""
    was_present = df[col].notna() & (df[col].astype("string").str.strip() != "")
    num = pd.to_numeric(df[col], errors="coerce")
    newly_nan = was_present & num.isna()
    log(file, f"num: '{col}' junk-token -> NaN", int(newly_nan.sum()))
    return num


def clip_range(s: pd.Series, lo: float, hi: float, col: str, file: str) -> pd.Series:
    """Out-of-range physical values -> NaN (not clamped: they are corruption, not saturation)."""
    bad = s.notna() & ((s < lo) | (s > hi))
    log(file, f"range: '{col}' outside [{lo},{hi}] -> NaN", int(bad.sum()))
    return s.mask(bad)


def drop_bad_ids(df: pd.DataFrame, file: str) -> pd.DataFrame:
    """Drop rows whose vehicle_id is not a valid UUIDv4 (corrupt phantom ids)."""
    valid = df["vehicle_id"].astype("string").str.match(UUID_V4).fillna(False)
    bad_ids = df.loc[~valid, "vehicle_id"].nunique()
    log(file, "id: invalid UUIDv4 vehicle_id dropped", int((~valid).sum()),
        detail=f"{bad_ids} phantom ids")
    return df.loc[valid].copy()


def dedup(df: pd.DataFrame, file: str) -> pd.DataFrame:
    d = df.duplicated(subset=["vehicle_id", "timestamp"], keep="first")
    log(file, "dup: (vehicle_id,timestamp) -> keep first", int(d.sum()))
    return df.loc[~d].copy()


# ---------------------------------------------------------------------------
# Per-file loaders  (each returns a cleaned, per-vehicle time-sorted frame)
# ---------------------------------------------------------------------------
def load_health() -> pd.DataFrame:
    """base64 -> gzip -> JSONL. fuel/oil/odometer, ~60s cadence."""
    print("\n[load] vehicle_health.b64  (base64 -> gzip -> JSONL)")
    with open(RAW / "vehicle_health.b64", "rb") as f:
        jsonl = gzip.decompress(base64.b64decode(f.read()))
    df = pd.read_json(io.BytesIO(jsonl), lines=True)
    print(f"  raw rows={len(df)} vehicles={df['vehicle_id'].nunique()}")

    df = clean_timestamps(df, "health")
    df = drop_bad_ids(df, "health")
    df["fuel_level_pct"] = clip_range(to_num_coerce(df, "fuel_level_pct", "health"),
                                      *FUEL_RANGE, "fuel_level_pct", "health")
    df["oil_life_pct"] = clip_range(to_num_coerce(df, "oil_life_pct", "health"),
                                    *OIL_RANGE, "oil_life_pct", "health")
    df["odometer_mi"] = to_num_coerce(df, "odometer_mi", "health")
    df = dedup(df, "health")

    # Odometer is a cumulative, monotonic counter. Kill single-sample spikes
    # (local peaks/troughs where the step to BOTH neighbours exceeds ODO_SPIKE_MI).
    df = df.sort_values(["vehicle_id", "timestamp"])
    g = df.groupby("vehicle_id")["odometer_mi"]
    d_prev = df["odometer_mi"] - g.shift(1)
    d_next = df["odometer_mi"] - g.shift(-1)
    spike = ((d_prev > ODO_SPIKE_MI) & (d_next > ODO_SPIKE_MI)) | \
            ((d_prev < -ODO_SPIKE_MI) & (d_next < -ODO_SPIKE_MI))
    log("health", "odo: single-sample spike -> NaN", int(spike.sum()))
    df["odometer_mi"] = df["odometer_mi"].mask(spike)

    return df[["vehicle_id", "timestamp", "fuel_level_pct", "oil_life_pct", "odometer_mi"]]


def load_acceleration() -> pd.DataFrame:
    """parquet, long/lat acceleration in g, ~1s cadence (the merge spine)."""
    print("\n[load] acceleration_data.parquet")
    df = pd.read_parquet(RAW / "acceleration_data.parquet")
    print(f"  raw rows={len(df)} vehicles={df['vehicle_id'].nunique()}")

    df = clean_timestamps(df, "accel")
    df = drop_bad_ids(df, "accel")
    for col in ["acceleration_long_g", "acceleration_lat_g"]:
        s = to_num_coerce(df, col, "accel")
        bad = s.notna() & (s.abs() > ACCEL_ABS_MAX)
        log("accel", f"range: '{col}' |g|>{ACCEL_ABS_MAX} -> NaN", int(bad.sum()))
        df[col] = s.mask(bad)
    df = dedup(df, "accel")
    return df.sort_values(["vehicle_id", "timestamp"])[
        ["vehicle_id", "timestamp", "acceleration_long_g", "acceleration_lat_g"]]


def load_dynamics(chunksize: int = 400_000) -> pd.DataFrame:
    """JSONL, ~397MB. Streamed in chunks (never loaded whole from disk at once).
    speed/rpm/gear/ignition, ~9s cadence."""
    print("\n[load] driving_dynamics.jsonl  (streamed in chunks)")
    parts = []
    total = 0
    reader = pd.read_json(RAW / "driving_dynamics.jsonl", lines=True, chunksize=chunksize)
    for chunk in reader:
        total += len(chunk)
        ts = pd.to_datetime(chunk["timestamp"], format="mixed", errors="coerce")
        chunk = chunk.assign(timestamp=ts)
        chunk = chunk[chunk["timestamp"].notna() &
                      (chunk["timestamp"] >= TS_LO) & (chunk["timestamp"] < TS_HI)]
        chunk["speed_mph"] = pd.to_numeric(chunk["speed_mph"], errors="coerce")
        chunk["engine_rpm"] = pd.to_numeric(chunk["engine_rpm"], errors="coerce")
        parts.append(chunk)
    df = pd.concat(parts, ignore_index=True)
    print(f"  raw rows={total} vehicles={df['vehicle_id'].nunique()}")
    log("dynamics", "ts: junk timestamps dropped", int(total - len(df)))
    df = drop_bad_ids(df, "dynamics")

    df["speed_mph"] = clip_range(df["speed_mph"], *SPEED_RANGE, "speed_mph", "dynamics")
    df["engine_rpm"] = clip_range(df["engine_rpm"], *RPM_RANGE, "engine_rpm", "dynamics")
    # gear_position / ignition_status: valid categoricals + None (engine off) -> leave as-is
    df = dedup(df, "dynamics")
    return df.sort_values(["vehicle_id", "timestamp"])[
        ["vehicle_id", "timestamp", "speed_mph", "engine_rpm", "gear_position", "ignition_status"]]


def load_metadata() -> pd.DataFrame:
    print("\n[load] vehicle_metadata.csv")
    df = pd.read_csv(RAW / "vehicle_metadata.csv")
    print(f"  rows={len(df)} vehicles={df['vehicle_id'].nunique()} makes={df['make'].value_counts().to_dict()}")
    return df.drop_duplicates(subset=["vehicle_id"])


# ---------------------------------------------------------------------------
# Combine
# ---------------------------------------------------------------------------
def asof_join(spine: pd.DataFrame, right: pd.DataFrame, tol: pd.Timedelta) -> pd.DataFrame:
    """Backward as-of join per vehicle: attach most-recent prior reading within tol."""
    return pd.merge_asof(
        spine.sort_values("timestamp"),
        right.sort_values("timestamp"),
        on="timestamp", by="vehicle_id", direction="backward", tolerance=tol,
    )


def main() -> None:
    print("=" * 72)
    print("ROUND 1  -  data reconstruction pipeline")
    print("=" * 72)

    health = load_health()
    accel = load_acceleration()
    dynamics = load_dynamics()
    meta = load_metadata()

    print("\n[combine] acceleration (1Hz) spine  <-  asof(dynamics)  <-  asof(health)  <-  metadata")
    combined = asof_join(accel, dynamics, DYN_TOL)
    combined = asof_join(combined, health, HEALTH_TOL)

    telem_vehicles = set(combined["vehicle_id"].unique())
    meta_vehicles = set(meta["vehicle_id"].unique())
    missing_meta = telem_vehicles - meta_vehicles
    combined = combined.merge(meta, on="vehicle_id", how="left")
    log("metadata", "vehicles with NO metadata (kept, cols NaN)",
        int(combined["vehicle_id"].isin(missing_meta).sum()),
        detail=f"{len(missing_meta)} vehicle_ids")

    # tight dtypes
    for c in ["acceleration_long_g", "acceleration_lat_g", "speed_mph", "engine_rpm",
              "fuel_level_pct", "oil_life_pct", "odometer_mi"]:
        combined[c] = combined[c].astype("float32")
    for c in ["gear_position", "ignition_status", "make", "model"]:
        combined[c] = combined[c].astype("category")
    combined["model_year"] = combined["model_year"].astype("Int16")

    combined = combined.sort_values(["vehicle_id", "timestamp"]).reset_index(drop=True)
    cols = ["vehicle_id", "timestamp", "make", "model", "model_year",
            "acceleration_long_g", "acceleration_lat_g",
            "speed_mph", "engine_rpm", "gear_position", "ignition_status",
            "fuel_level_pct", "oil_life_pct", "odometer_mi"]
    combined = combined[cols]

    out_parquet = OUT / "cleaned_combined.parquet"
    combined.to_parquet(out_parquet, index=False, compression="zstd")
    pd.DataFrame(AUDIT).to_csv(OUT / "audit_log.csv", index=False)

    print("\n" + "=" * 72)
    print("RESULT")
    print("=" * 72)
    print(f"  rows                : {len(combined):,}")
    print(f"  vehicles            : {combined['vehicle_id'].nunique()}")
    print(f"  timestamp range     : {combined['timestamp'].min()}  ->  {combined['timestamp'].max()}")
    print(f"  columns             : {list(combined.columns)}")
    print(f"  non-null coverage   :")
    for c in cols:
        print(f"      {c:22} {combined[c].notna().mean()*100:5.1f}%")
    print(f"  written             : {out_parquet}  ({out_parquet.stat().st_size/1e6:.1f} MB)")
    print(f"  audit log           : {OUT/'audit_log.csv'}")


if __name__ == "__main__":
    main()
