# Intern Hiring — Round 1: Data Reconstruction

Deliverables for the Round 1 data-reconstruction challenge (fleet telemetry:
4 raw files, 4 formats, 3 sensor rates → one clean combined table).

## Files

| File | What it is |
|---|---|
| `WRITEUP.md` | Full write-up: file identification, alignment strategy, every data-quality issue and how it was handled (with row counts). **Read this first.** |
| `pipeline.py` | Clean, re-runnable end-to-end script: `data/raw/` → `output/cleaned_combined.parquet` + `audit_log.csv`. |
| `cleaned_combined.parquet` | Final merged, cleaned dataset — 10,388,637 rows · 67 vehicles · 2026-07-14→07-20 · 14 columns. |
| `audit_log.csv` | Per-rule row counts for every cleaning decision. |

## Result at a glance

- Acceleration (~1 Hz) used as the merge spine; dynamics (~9 s) and health (~60 s)
  attached via per-vehicle backward `merge_asof` with 12 s / 90 s tolerances.
- Corruption removed: junk timestamps (1970 / 2099 / unparseable), string-encoded
  numerics with junk tokens, out-of-range fuel/oil/speed/rpm/accel, odometer spikes,
  duplicate `(vehicle_id, timestamp)` rows, and **5 phantom (invalid-UUID) vehicle IDs**
  — which is what takes the fleet from an apparent 72 down to the true 67.

## Reproduce

```bash
# place the challenge's raw files at intern-hiring-round1/data/raw/, then:
cd intern-hiring-round1
python3 pipeline.py          # needs pandas, pyarrow, numpy ; ~90 s
```

The large raw inputs (`acceleration_data.parquet`, `driving_dynamics.jsonl`) are Git
LFS objects in the challenge repo — run `git lfs pull` there before reproducing.
