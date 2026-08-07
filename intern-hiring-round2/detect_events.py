#!/usr/bin/env python3
"""
Round 2 - Hard-driving event detection.

Reads the Round 1 cleaned dataset and emits one row per hard-driving event.

Event definition (from the brief):
  A continuous run of readings on ONE acceleration axis with ONE sign, where
  |g| > 0.35, the run lasts MORE than 2 seconds, and consecutive qualifying
  readings are never more than 2 seconds apart (a >2s gap ends the event).

  long_g > +0.35  -> hard_acceleration     long_g < -0.35 -> hard_braking
  lat_g  > +0.35  -> hard_cornering (one turn dir)   lat_g < -0.35 -> hard_cornering (other)

Signals report at very different rates: acceleration ~1s, speed ~9s. An event
(2-4s) usually has NO speed reading inside it, so speed at the event boundaries
is recovered by LINEAR INTERPOLATION between the nearest real speed readings that
bracket the boundary (within 12s each side); otherwise it is left unresolved.

Input  : ../round1/output/cleaned_combined.parquet
Outputs: output/hard_driving_events.parquet  (+ .csv)
Run    : python3 detect_events.py
"""
from __future__ import annotations
from pathlib import Path
import numpy as np
import pandas as pd

HERE = Path(__file__).resolve().parent
IN = HERE.parent / "round1" / "output" / "cleaned_combined.parquet"
OUT = HERE / "output"
OUT.mkdir(parents=True, exist_ok=True)

EPOCH = pd.Timestamp("1970-01-01")
def secs(ts: pd.Series) -> np.ndarray:
    """Timestamps -> float seconds, independent of datetime storage resolution
    (the parquet stores datetime64[us], so a raw .astype('int64') would be off)."""
    return (ts - EPOCH).dt.total_seconds().to_numpy()

G_THRESH = 0.35        # |g| must exceed this
MIN_DUR = 2.0          # event must last strictly MORE than 2 s
MAX_GAP = 2.0          # >2 s between qualifying readings ends the event
INTERP_TOL = 12.0      # s; a boundary is resolvable only if bracketed within this each side
MPH_S_PER_G = 21.937   # 1 g = 21.937 mph/s (used only for reference)

# (axis column, sign, label)
CONDITIONS = [
    ("acceleration_long_g", +1, "hard_acceleration"),
    ("acceleration_long_g", -1, "hard_braking"),
    ("acceleration_lat_g",  +1, "hard_cornering"),
    ("acceleration_lat_g",  -1, "hard_cornering"),
]


def detect_condition(df: pd.DataFrame, axis: str, sign: int, label: str) -> pd.DataFrame:
    """Vectorised run-detection for one (axis, sign). df sorted by vehicle_id, timestamp."""
    g = df[axis]
    qual = (g > G_THRESH) if sign > 0 else (g < -G_THRESH)
    q = df.loc[qual, ["vehicle_id", "timestamp", axis]].copy()
    if q.empty:
        return q
    t = secs(q["timestamp"])
    gap = np.diff(t, prepend=t[0])
    vid_change = q["vehicle_id"].to_numpy() != q["vehicle_id"].shift().to_numpy()
    new_event = vid_change | (gap > MAX_GAP)
    q["event_id"] = new_event.cumsum()

    agg = q.groupby("event_id").agg(
        vehicle_id=("vehicle_id", "first"),
        start_time=("timestamp", "first"),
        end_time=("timestamp", "last"),
        start_g=(axis, "first"),
        end_g=(axis, "last"),
        n_messages=("timestamp", "size"),
        n_distinct_timestamps=("timestamp", "nunique"),
    )
    agg["duration_s"] = (agg["end_time"] - agg["start_time"]).dt.total_seconds()
    agg = agg[agg["duration_s"] > MIN_DUR].copy()
    agg["event_label"] = label
    agg["axis"] = "longitudinal" if "long" in axis else "lateral"
    return agg


def build_speed_nodes(df: pd.DataFrame) -> dict[str, tuple[np.ndarray, np.ndarray]]:
    """Real speed readings per vehicle = change-points of the (backward-filled) speed
    column: each timestamp where speed takes a new value is a genuine dynamics reading."""
    d = df[["vehicle_id", "timestamp", "speed_mph"]].copy()
    prev = d.groupby("vehicle_id")["speed_mph"].shift()
    nn = d["speed_mph"].notna()
    node = nn & (d["speed_mph"] != prev)      # new value (incl. first reading after a gap)
    nodes = {}
    for vid, grp in d.loc[node].groupby("vehicle_id"):
        tn = secs(grp["timestamp"])
        vn = grp["speed_mph"].to_numpy(dtype=float)
        nodes[vid] = (tn, vn)
    return nodes


def interp_speed(tn: np.ndarray, vn: np.ndarray, t: float) -> float:
    """Linear interpolation of speed at time t; NaN if not bracketed within INTERP_TOL."""
    idx = np.searchsorted(tn, t)
    if idx < len(tn) and tn[idx] == t:
        return float(vn[idx])
    if idx == 0 or idx == len(tn):
        return np.nan                          # before first / after last reading
    pt, nt = tn[idx - 1], tn[idx]
    if (t - pt) > INTERP_TOL or (nt - t) > INTERP_TOL:
        return np.nan                          # gap too large to trust
    frac = (t - pt) / (nt - pt)
    return float(vn[idx - 1] + frac * (vn[idx] - vn[idx - 1]))


def resolve_speed_distance(nodes, vid, t0: float, t1: float):
    """Return (start_speed, end_speed, distance_mi). Distance = time-integral of the
    piecewise-linear speed over [t0,t1] in miles; NaN if either boundary unresolvable."""
    if vid not in nodes:
        return np.nan, np.nan, np.nan
    tn, vn = nodes[vid]
    v0 = interp_speed(tn, vn, t0)
    v1 = interp_speed(tn, vn, t1)
    if np.isnan(v0) or np.isnan(v1):
        return v0, v1, np.nan
    lo = np.searchsorted(tn, t0, "right")
    hi = np.searchsorted(tn, t1, "left")
    ts = np.concatenate(([t0], tn[lo:hi], [t1]))
    vs = np.concatenate(([v0], vn[lo:hi], [v1]))
    dist_mi = float(np.trapezoid(vs, ts) / 3600.0)   # mph * s / 3600 = miles
    return v0, v1, dist_mi


def main() -> None:
    print("[load]", IN)
    df = pd.read_parquet(IN, columns=["vehicle_id", "timestamp", "speed_mph",
                                      "acceleration_long_g", "acceleration_lat_g"])
    df = df.sort_values(["vehicle_id", "timestamp"]).reset_index(drop=True)
    print(f"  rows={len(df):,} vehicles={df['vehicle_id'].nunique()}")

    print("[detect] runs per (axis, sign)")
    events = pd.concat([detect_condition(df, ax, sg, lb) for ax, sg, lb in CONDITIONS],
                       ignore_index=True)
    print(f"  raw events (>2s): {len(events)}")

    print("[resolve] boundary speed + distance via interpolation on ~9s speed readings")
    nodes = build_speed_nodes(df)
    t0 = secs(events["start_time"])
    t1 = secs(events["end_time"])
    res = [resolve_speed_distance(nodes, vid, a, b)
           for vid, a, b in zip(events["vehicle_id"], t0, t1)]
    events[["start_speed", "end_speed", "distance_mi"]] = pd.DataFrame(res, index=events.index)

    # ---- physical plausibility flag ------------------------------------------
    # A hard-driving event is a brief transient. A stuck / biased accelerometer
    # instead reports sustained ~0.4-1.0 g for tens of seconds to minutes while the
    # car is parked, so speed & distance never corroborate the g. Flag those via
    # airtight physics rather than an arbitrary cutoff:
    #   * Longitudinal: |a|>0.35 g held for >LONG_MAX_S implies a speed change of
    #     >0.35*21.937*15 ≈ 115 mph -- impossible on a road, so any such run is stuck.
    #   * Parked: both boundary speeds resolve to < 5 mph -> not driving at all.
    #   * Lateral held >LONG_MAX_S with no corroborating motion (unresolved / parked /
    #     ~zero distance) -> stuck lateral sensor (often pinned on both axes at once).
    LONG_MAX_S = 15.0
    resolved = events["start_speed"].notna() & events["end_speed"].notna()
    max_spd = events[["start_speed", "end_speed"]].abs().max(axis=1)
    is_long = events["axis"] == "longitudinal"
    moving_with_distance = resolved & (max_spd >= 5.0) & (events["distance_mi"] >= 0.05)

    parked = resolved & (max_spd < 5.0)
    long_impossible = is_long & (events["duration_s"] > LONG_MAX_S)
    lat_uncorroborated = (~is_long) & (events["duration_s"] > LONG_MAX_S) & (~moving_with_distance)
    events["likely_sensor_artifact"] = parked | long_impossible | lat_uncorroborated

    # final column order / tidy
    events = events[[
        "vehicle_id", "event_label", "axis",
        "start_time", "end_time", "duration_s",
        "start_speed", "end_speed", "start_g", "end_g",
        "n_messages", "n_distinct_timestamps", "distance_mi",
        "likely_sensor_artifact",
    ]].sort_values(["vehicle_id", "start_time"]).reset_index(drop=True)
    events["event_id"] = np.arange(1, len(events) + 1)

    events.to_parquet(OUT / "hard_driving_events.parquet", index=False)
    events.to_csv(OUT / "hard_driving_events.csv", index=False)

    # ---- console summary ----
    def summarize(e, tag):
        both = e["start_speed"].notna() & e["end_speed"].notna()
        d = e["duration_s"]
        print(f"\n--- {tag}: {len(e)} events ---")
        print(" by type:", e["event_label"].value_counts().to_dict())
        print(f" resolvable speed at BOTH boundaries: {both.sum()}/{len(e)} ({both.mean()*100:.1f}%)")
        print(" duration s  median={:.1f}  P90={:.1f}  P95={:.1f}  P99={:.1f}  max={:.1f}".format(
            d.median(), d.quantile(.90), d.quantile(.95), d.quantile(.99), d.max()))
        for lbl in ["hard_acceleration", "hard_braking"]:
            m = (e["event_label"] == lbl) & both
            if m.any():
                dv = (e.loc[m, "end_speed"] - e.loc[m, "start_speed"]).mean()
                print(f"   mean (end-start) speed for {lbl}: {dv:+.2f} mph")

    print("\n" + "=" * 60)
    print(f"TOTAL DETECTED EVENTS: {len(events)}")
    art = events["likely_sensor_artifact"]
    print(f"likely stuck-accelerometer artifacts: {art.sum()} "
          f"(from {events.loc[art,'vehicle_id'].nunique()} vehicles)")
    summarize(events, "ALL detected events")
    summarize(events[~art], "PLAUSIBLE driving events (artifacts removed)")
    print("\nwritten:", OUT / "hard_driving_events.parquet")


if __name__ == "__main__":
    main()
