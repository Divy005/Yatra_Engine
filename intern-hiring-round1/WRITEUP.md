# Round 1 — Data Reconstruction Write-up

## TL;DR

Four raw files (four formats, three sensor rates) were reconstructed into **one
clean table**: `output/cleaned_combined.parquet` — **10,388,637 rows · 67 vehicles ·
2026‑07‑14 → 2026‑07‑20 (one week) · 56 MB**. One row per vehicle per acceleration
timestamp, every parameter aligned. The full end‑to‑end script is `pipeline.py`;
every cleaning rule and the number of rows it touched is in `output/audit_log.csv`.

---

## 1. What each file is, and how I read it

| File | Format | How I read it | Raw rows | Vehicles | Cadence | Payload |
|---|---|---|---:|---:|---|---|
| `vehicle_health.b64` | base64 → gzip → JSONL | `b64decode` → `gzip.decompress` → `read_json(lines=True)` | 179,494 | 72 | ~60 s | fuel %, oil life %, odometer mi |
| `acceleration_data.parquet` | Parquet (10 row‑groups) | `read_parquet` (pyarrow) | 10,388,864 | 72 | ~1 s | longitudinal & lateral accel (g) |
| `driving_dynamics.jsonl` | JSONL, ~397 MB | **streamed** in 400k‑row chunks (`read_json(chunksize=…)`) — never loaded whole | 2,268,111 | 72 | ~9 s | speed mph, engine rpm, gear, ignition |
| `vehicle_metadata.csv` | CSV | `read_csv` | 67 | 67 | — | make, model, model_year |

The two large files arrived as **Git LFS pointer stubs** (~130 bytes). I resolved
the real objects from GitHub's media endpoint and **verified both against the SHA‑256
in the LFS pointer** before using them (parquet `170655d0…`, jsonl `42f4650d…` — both matched).

Notes discovered while reading:
- In the health, acceleration, and dynamics files, **numeric columns are stored as
  strings/objects** (e.g. `"63.0"`, `"-0.41"`), with assorted junk tokens mixed in.
- The fleet is **Ram (55), Jeep (8), Chrysler (4)**, model years 2022–2026.
- `speed_mph` lives in the **dynamics** file, not the acceleration file (the accel
  file is accel‑only).

---

## 2. Alignment strategy (how the files were combined)

The three telemetry streams report at very different rates — acceleration ~1 Hz,
dynamics ~9 s, health ~60 s — so there is no shared clock to join on directly.

**Chosen strategy: acceleration (1 Hz) is the spine; the slower streams are attached
with a per‑vehicle backward `merge_asof` within a tolerance.**

```
accel (1 Hz spine)
   ← merge_asof(dynamics, by=vehicle_id, direction=backward, tol=12 s)
   ← merge_asof(health,   by=vehicle_id, direction=backward, tol=90 s)
   ← left join metadata on vehicle_id
```

**Why this over resampling to a common grid:**
- Acceleration is a **transient** signal — the interesting structure (braking,
  cornering spikes) lives at the sub‑second scale. Resampling everything to a coarse
  common cadence would average that away. Keeping the accel timestamps as the spine
  preserves it losslessly.
- Speed, rpm, fuel, oil and odometer are **slow‑moving state variables**. For those,
  "the most recent reported value" is the physically correct reading at any instant,
  which is exactly what a **backward** as‑of join gives.
- **Tolerances prevent stale carry‑forward.** Dynamics cadence is ~9 s, so a reading
  is carried at most **12 s**; health cadence is ~60 s, carried at most **90 s**.
  Past that, the value goes `NaN` rather than pretending a dropped‑out sensor is still
  reporting. (This is why coverage of the slow channels is < 100 % — see §4.)

Result: one row per `(vehicle_id, acceleration_timestamp)`, timestamps unique and
sorted within each vehicle.

---

## 3. Data quality issues found & how each was handled

Every rule is applied in `pipeline.py` and counted in `output/audit_log.csv`. Raw is
never modified. The same **classes** of corruption appear in all telemetry files —
they look deliberately injected (a couple dozen of each per file), not gradual drift.

### 3.1 Junk timestamps → **drop the row**
A timestamp with no valid time anchor can't be aligned, so the row is dropped.
Parsed with `format="mixed"` (some values use a `T` separator, some a space) and
kept only if inside July 2026.

| Kind | Example | health | accel | dynamics |
|---|---|---:|---:|---:|
| Unparseable / corrupt string | `NOT_A_DATE`, `##CORRUPTED##`, `NaT`, `2026-13-45T99:99:99` | 14 | 7 | 34 (all junk ts) |
| Epoch‑zero 1970 | `1970-01-01T00:00:00.000000` | 5 | 10 | — |
| Impossible future 2099 | `2099-07-20…` | 13 | 11 | — |

### 3.2 Corrupt vehicle IDs → **drop the row**
5 `vehicle_id`s are **not valid UUIDv4** (wrong version/variant nibble, e.g.
`…-b6c9-2185-…`), have **no metadata**, and carry only **9–17 rows each (66 total)**.
These are phantom logging artifacts, not vehicles. Dropped from **all three** telemetry
files (66 rows each) using a structural UUIDv4 regex — independent of the metadata list.
This is what takes the fleet from an apparent 72 down to the true **67**.

### 3.3 Numeric columns stored as strings with embedded null‑tokens → **coerce to `NaN`**
Tokens seen: `<NA>` (JSON null), `""`, `"-"`, `"null"`, `"N/A"`, `"NaN"`, `"ERROR"`,
`"#REF!"`. `to_numeric(errors="coerce")` maps all of them to `NaN` (missing) — the row
is **kept**, since its other channels may be fine.

| Column | file | junk‑token → NaN |
|---|---|---:|
| fuel_level_pct | health | 22 |
| oil_life_pct | health | 12 |
| odometer_mi | health | 16 |
| acceleration_long_g | accel | 24 |
| acceleration_lat_g | accel | 21 |

### 3.4 Out‑of‑range physical values → **`NaN` (not clamped)**
The legit and corrupt values are **bimodally separated** (e.g. accel has essentially
no values between 2–3 g, then a cluster at 6–40 g), so these are corruption, not
sensor saturation — clamping would invent plausible‑looking numbers, so they're nulled.

| Column | Valid band | Rationale | rows → NaN |
|---|---|---|---:|
| fuel_level_pct | 0–100 % | a percentage; raw had −19.98 … 355 | 88 |
| oil_life_pct | 0–100 % | a percentage; raw had −13.95 … 483 | 48 |
| speed_mph | 0–120 mph | raw had −48 … 783 mph | 39 |
| engine_rpm | 0–8000 | gas/diesel redline; raw had −496 … 39,926 | 39 |
| acceleration_long_g | \|g\| ≤ 3 | road vehicle < ~2 g; corruption at 6–40 g | 38 |
| acceleration_lat_g | \|g\| ≤ 3 | same | 40 |

**Genuine noise vs. artifact:** small jitter in accel (±0.1 g) and speed, and the
`gear`/`ignition` categoricals, were left **untouched** — that's real sensor behaviour.
Only the far‑separated, physically impossible values were removed.

### 3.5 Odometer runs backwards / single‑sample spikes → **spike value `NaN`**
An odometer is a cumulative, monotonic counter. The raw data had 100+ backward steps,
almost all as **paired spikes** (one reading dips or jumps, the next returns to trend —
e.g. −92 mi then +92 mi within 60 s). I null only the **local extremum** (a point whose
step to *both* neighbours exceeds 5 mi ≈ 300 mph in a minute), which removes the single
bad sample without touching the legitimate monotonic ramp. **88 rows** nulled. After
cleaning: **0 backward steps** remain in the combined table.

### 3.6 Duplicate `(vehicle_id, timestamp)` → **keep first**
Fully/near‑duplicate rows at the same instant: health 133, accel 133, dynamics 134.
Kept the first occurrence in each file.

### 3.7 Vehicles missing metadata
After dropping the phantom IDs (§3.2), **all 67 remaining vehicles have metadata** —
make/model/model_year coverage is 100 %. (Had any real vehicle lacked metadata, the
row would have been kept with those columns `NaN` — telemetry is not discarded for a
missing lookup.)

---

## 4. The combined dataset

`output/cleaned_combined.parquet` (zstd, 56 MB), columns:

```
vehicle_id, timestamp,
make, model, model_year,
acceleration_long_g, acceleration_lat_g,   # spine, ~1 Hz
speed_mph, engine_rpm, gear_position, ignition_status,   # asof ≤12 s
fuel_level_pct, oil_life_pct, odometer_mi                # asof ≤90 s
```

**Non‑null coverage** (share of the 10.39 M spine rows carrying a value):

| Column | Coverage | Why not 100 % |
|---|---:|---|
| vehicle_id, timestamp, make, model, model_year | 100 % | spine / joined key |
| acceleration_long_g / lat_g | 100 % | spine (a few isolated cells nulled by §3.3–3.4) |
| speed_mph, engine_rpm | 61 % | dynamics is sparse (~9 s) **and** ~45 % of its readings are null when the engine is off; carried only ≤12 s |
| gear_position | 61 % | same source, null when parked/off |
| ignition_status | 43 % | heavily null in source |
| fuel_level_pct, oil_life_pct, odometer_mi | 99 % | health (~60 s) carried ≤90 s; small leading gaps |

The remaining nulls are **honest gaps** (sensor genuinely silent, or a value we
refused to fabricate), not errors — that's the intended trade‑off of the tolerance‑bounded
alignment.

---

## 5. Reproducing this

```bash
cd round1
python3 pipeline.py     # data/raw/  ->  output/cleaned_combined.parquet + audit_log.csv
```

Requirements: `pandas`, `pyarrow`, `numpy`. Runtime ~90 s on 4 cores / 15 GB RAM.
The script is idempotent and reads only from `data/raw/` (never mutates it).

> If `acceleration_data.parquet` / `driving_dynamics.jsonl` are ~130‑byte Git LFS
> pointer stubs, run `git lfs pull` (or fetch the real objects) before running the
> pipeline.
