# Round 2 — Hard-Driving Events Write-up

## TL;DR

From the Round 1 cleaned dataset I detected **1,825** hard-driving events (runs of
`|g| > 0.35` on one axis/sign, lasting > 2 s, split on > 2 s gaps). Investigating them
surfaced a large **stuck-accelerometer artifact** population: **867 of the 1,825 events
(from 21 of 67 vehicles) are physically impossible** — sustained ~0.4–1.0 g for tens of
seconds to 30 minutes while the vehicle is parked. After flagging those, **958 plausible
driving events** remain, and they behave like real driving (short transients, speed
changes that match the g). Every event is kept in the output with a
`likely_sensor_artifact` boolean so nothing is hidden.

Deliverable table: `output/hard_driving_events.parquet` (+ `.csv`), one row per event.
Script: `detect_events.py`.

---

## Method

### Detection
Input is `round1/output/cleaned_combined.parquet` — acceleration on a ~1 s spine, with
speed/rpm/etc. aligned. Per vehicle, for each of four conditions I find maximal runs of
qualifying readings where consecutive qualifying readings are ≤ 2 s apart (a > 2 s gap
starts a new event), then keep runs whose span is **> 2 s**:

| Condition | Label |
|---|---|
| `long_g > +0.35` | `hard_acceleration` |
| `long_g < −0.35` | `hard_braking` |
| `lat_g > +0.35` | `hard_cornering` (one turn direction) |
| `lat_g < −0.35` | `hard_cornering` (other direction) |

Axes are treated independently, so a simultaneous hard brake **and** hard corner produce
two rows (different axes) — as the "same axis, same sign" rule intends.

**Sign convention was verified, not assumed.** Correlating longitudinal g against actual
speed changes: speed rises when `long_g > 0` and falls when `long_g < 0`. The detected
events confirm it — mean end−start speed is **+4.6 mph** for `hard_acceleration` and
**−12.4 mph** for `hard_braking`.

### Resolving speed & distance at the boundaries
Acceleration reports ~1 s but **speed reports only ~9 s** (and is null ~45 % of the time,
engine-off). A 2–4 s event therefore usually contains **no speed reading at all** — exactly
the cadence gap the brief warns about. So I don't expect an exact reading at a boundary:

- I reconstruct each vehicle's **real speed observations** (the ~9 s readings) as the
  change-points of the aligned speed column.
- `start_speed` / `end_speed` = **linear interpolation** between the nearest real reading
  before and after the boundary, requiring one within **12 s on each side** (the Round 1
  as-of tolerance). If the boundary falls in a gap with no bracketing reading (e.g. engine
  off), the speed is left **unresolved** (`NaN`).
- `distance_mi` = time-integral (trapezoidal) of the piecewise-linear speed over
  `[start, end]`, in miles. `NaN` if either boundary is unresolved.

*(A units trap worth flagging: the parquet stores timestamps as `datetime64[us]`, so a
naive `.astype('int64')/1e9` is 1000× off and silently merges hours of readings into one
"event." All time math uses a resolution-independent `total_seconds()`.)*

---

## Results

### Totals by type

| event_label | all detected | plausible (artifacts removed) |
|---|---:|---:|
| hard_cornering | 705 | **595** |
| hard_braking | 306 | **185** |
| hard_acceleration | 814 | **178** |
| **total** | **1,825** | **958** |

Cornering dominates real aggressive driving. Note the raw `hard_acceleration` count (814)
is inflated — most of it (757 longitudinal artifacts) is the stuck sensor; among *plausible*
events, braking and acceleration are about equal.

### By vehicle (plausible events)
All **67** vehicles have at least one plausible event. Per vehicle: median **10**, mean
**14.3**, max **75**. Busiest: `667d6382…` (75), `d969c7ba…` (70), `e0b711fa…` (46).

### Duration distribution

| | median | P90 | P95 | P99 | max |
|---|---:|---:|---:|---:|---:|
| **plausible** | 3.0 s | 6.0 s | 8.0 s | 12.0 s | **19.0 s** |
| all detected | 5.0 s | 59.0 s | 59.0 s | 298 s | **1,796 s** |

Plausible events are brief transients (median 3 s), as real hard-driving should be. The
**"unusually long" events are the artifacts**: in the raw set there is a sharp spike of
**516 events at exactly 59 s** and a tail out to ~30 minutes — none of which are real (next
section). After flagging, the longitudinal max is capped at 15 s by physics and the single
19 s survivor is a genuine, motion-corroborated sustained corner.

### Resolvable at both boundaries

- **All events: 75.6 %** resolvable speed/distance at both boundaries.
- **Plausible events: 91.2 %.** The gap is mostly the artifacts, which occur while parked /
  engine-off where the speed channel is null. Plausible total distance ≈ **31.1 miles**
  across 958 events (median ~0.03 mi ≈ 50 m per event — consistent with ~3 s at ~35 mph).

---

## Anything unusual — the stuck-accelerometer artifacts

This is the main finding. **867 detected events (21 of 67 vehicles) cannot be real:**

- They are **sustained near-constant g** (median |g| ≈ 0.41, some pinned at 1.04 g) held
  for **20 s to 30 minutes** at a clean 1 s cadence.
- The physics doesn't close: 0.43 g sustained for 59 s implies a **~557 mph** speed change,
  but the measured speed change is **~0.3 mph** and distance ≈ **0**. Of artifacts with
  resolved speed, **95 %** are essentially **parked (< 5 mph at both ends).**
- Some are pinned on **both axes simultaneously** at the *same* value (e.g. 1.04 g on
  longitudinal **and** lateral for 30 s) — impossible for a moving vehicle, unmistakable
  for a stuck/biased sensor.
- The **516 events at exactly 59 s** (≈ 60 readings each) suggest fixed-length injected /
  stuck blocks rather than organic sensor drift.

I flag rather than silently drop them, using an **airtight physical rule** (not an arbitrary
cutoff):

1. **Parked** — both boundary speeds resolve to < 5 mph → not driving.
2. **Longitudinal impossibility** — `|long_g| > 0.35` for **> 15 s** implies a > 115 mph
   speed change, impossible on a road → stuck.
3. **Uncorroborated lateral** — lateral held > 15 s with no supporting motion (unresolved /
   parked / ~zero distance) → stuck (usually the both-axes-pinned case).

Every event stays in the table with `likely_sensor_artifact ∈ {True, False}`, so a reviewer
can use the strict-definition set (1,825) or the physically-plausible set (958).

Other smaller notes:
- `n_messages == n_distinct_timestamps` for **every** event — Round 1 already removed
  duplicate `(vehicle_id, timestamp)` rows, so there are no multi-message timestamps left.
- Individual boundary speeds are **interpolation estimates**; at very low speeds (a few mph)
  they can be noisy, though the aggregate direction per event type is unambiguous.

---

## Reproduce

```bash
cd round2
python3 detect_events.py        # reads ../round1/output/cleaned_combined.parquet
                                # writes output/hard_driving_events.{parquet,csv}
```
Requires `pandas`, `pyarrow`, `numpy`.

### Output columns
`vehicle_id, event_label, axis, start_time, end_time, duration_s, start_speed, end_speed,
start_g, end_g, n_messages, n_distinct_timestamps, distance_mi, likely_sensor_artifact,
event_id`
