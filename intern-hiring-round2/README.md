# Intern Hiring — Round 2: Hard-Driving Events

Detects hard acceleration / braking / cornering events from the Round 1 cleaned
dataset and emits one row per event.

**Event rule:** a run of readings on one acceleration axis + sign where `|g| > 0.35`,
lasting **> 2 s**, with consecutive qualifying readings never more than 2 s apart.

## Files

| File | What it is |
|---|---|
| `WRITEUP.md` | Method, results, and the main finding. **Read this first.** |
| `detect_events.py` | Re-runnable detector: `../round1/output/cleaned_combined.parquet` → `output/hard_driving_events.{parquet,csv}`. |
| `hard_driving_events.parquet` / `.csv` | The events table (1,825 rows), one per detected event. |

## Headline result

- **1,825** events detected under the literal definition.
- **867** of them (from 21 of 67 vehicles) are **stuck-accelerometer artifacts** —
  sustained ~0.4–1.0 g for 20 s to 30 min while the vehicle is *parked* (0.43 g for 59 s
  would imply a ~557 mph speed change; observed change ≈ 0.3 mph). Flagged, not dropped,
  via `likely_sensor_artifact`.
- **958 physically-plausible** driving events remain: cornering 595, braking 185,
  acceleration 178; median duration 3 s; 91 % have resolvable speed at both boundaries.

## Reproduce

```bash
cd intern-hiring-round2
python3 detect_events.py     # needs pandas, pyarrow, numpy
```

`detect_events.py` expects the Round 1 output at `../round1/output/cleaned_combined.parquet`.
In this repo the Round 1 deliverables live in `../intern-hiring-round1/`; point the `IN`
path there (or copy the parquet) if you re-run.
