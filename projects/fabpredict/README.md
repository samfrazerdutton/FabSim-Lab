# FabPredict — Staged Predictive-Maintenance Detectors

Five detectors, staged deliberately from reliable to complex, each scored on
detection latency and false-positive rate against FabTwin's real
ground-truth fault manifest — a label the detector never sees, because it
never enters the telemetry stream it reads.

---

## Quick start

```bash
build/bin/fabtwin_sim --config projects/fabtwin/config/faults_demo.json \
    --out runs/faults.ndjson --manifest runs/faults.manifest.json

PYTHONPATH=projects/fabpredict/src python3 -m fabpredict evaluate \
    --log runs/faults.ndjson --manifest runs/faults.manifest.json \
    --out runs/fabpredict_alerts.ndjson
```

Real measured output, seed 20261208, the 7-fault `faults_demo.json` lot
(1638 simulated seconds):

```
detector                 recall   mean latency  false positives   FP/hour
ewma_drift                 71%         42.0 s              190   417.67
isolation_forest           43%        171.6 s               29    63.75
multivariate_residual      14%        405.7 s                0     0.00
rolling_zscore             71%         48.6 s              181   397.89
static_threshold           57%         58.1 s               36    79.14
```

Validate the published alerts against the shipped schema:

```bash
python3 tests/test_schema_conformance.py runs/fabpredict_alerts.ndjson
```

`PYTHONPATH` is set explicitly rather than installing the package: nothing
before this phase needed a Python runtime dependency, and this follows the
same sys.path convention `tests/test_schema_conformance.py` already uses for
its sibling module (see `projects/fabpredict/tests/_pathfix.py`).

---

## The five stages

| Detector | What it does | Fit |
|---|---|---|
| `static_threshold` | A fixed limit on one signal, no notion of its normal range | the baseline every later stage must beat |
| `rolling_zscore` | A trailing window's own mean/stddev as the baseline | does not need the signal's normal level known in advance |
| `ewma_drift` | A slow-adapting exponential baseline; the gap between it and the raw signal is the score | catches a *drift* (`mfc_calibration_drift`, heater decay) that a rolling window's own mean would eventually absorb |
| `isolation_forest` | Random binary trees over every sensor jointly; a point that isolates quickly is an outlier | general-purpose, many signals at once; see [ADR 0005](../../docs/DESIGN_DECISIONS/0005-isolation-forest-from-scratch.md) for why it is implemented from scratch rather than taken from scikit-learn |
| `multivariate_residual` | Ordinary least squares fits vibration from rotor speed and motor current; flags when the *residual* deviates from its own baseline spread | purpose-built for `pump_bearing_wear`, which decouples a correlation three independent thresholds cannot see |

All five are edge-triggered with hysteresis (`fabpredict.detectors.edge_triggered_findings`):
a finding fires on the below→above crossing of a fire threshold and cannot
fire again until the score has dropped back below a lower re-arm threshold,
so one sustained excursion is one finding, not one per sample.

Every detector's `scan()` receives only a `TelemetrySeries` — `sim_time_s`
and a value, nothing else. Ground truth (`FaultSpec`) is read exclusively by
`evaluate.py`, after the fact, to score findings it had no part in
producing.

## Reading the comparison table honestly

Two real findings from the measured numbers above, not glossed over:

**`static_threshold` has a *lower* false-positive rate than `rolling_zscore`
or `ewma_drift`.** This looks backwards for a "staged, reliable-to-complex"
story, and the reason is informative: `static_threshold` only watches five
hand-picked signals with generous limits, while the other two sweep every
continuous sensor on every piece of equipment — including actuator signals
like `robot_motor_current`, `throttle_valve_position` and `loadlock_pressure`
that have large, entirely normal swings between an idle and an active duty
cycle. A point-anomaly detector with no model of "the robot is supposed to
draw high current while it is moving a wafer" reports every routine
transfer as a multi-hundred-sigma event — confirmed directly: a spot check
of `ROBOT-01/robot_motor_current` findings (see the bug below) showed scores
over 300 on ordinary robot moves, next to single-digit scores on the
telemetry actually touched by an injected fault. Broader sensor coverage
genuinely costs more false positives here; that is the real trade-off this
measurement makes visible, not a defect in the later stages.

**`multivariate_residual`'s 405.7 s mean latency is partly an artifact of
its own baseline requirement, not slowness.** Both multivariate detectors
fit on the first `baseline_fraction` (20%) of the run before they score
anything. For a 1638 s run, that is the first ~328 s — and
`etch01_pump_bearing_wear` (the one fault `multivariate_residual` is built
for) starts at `start_s=60`, already inside that window. The detector
cannot have reported anything before ~328 s regardless of how fast its
residual actually crosses threshold once it starts scoring. Comparing raw
latency numbers across detectors with different baseline requirements
without this caveat would be misleading.

### A bug this exposed, fixed rather than tuned around

The first measurement (before the fix below) showed `rolling_zscore` and
`ewma_drift` firing **over 1000 times combined**, including on
`robot_moves_completed` and `loadlock_cycles` — monotonic counters — and
`loadlock_occupied`, a binary flag. A point-anomaly statistical detector
assumes a roughly stationary continuous measurement; a counter's every
increment looks identical to the step the detector exists to find, and a
two-valued flag has no meaningful "deviation." Excluded from the sweep in
`evaluate.py` (`_NOT_A_CONTINUOUS_MEASUREMENT`) on that structural basis —
checked once, by inspecting what these specific sensors actually represent,
not by tuning thresholds until a number looked better. The duty-cycle
*continuous* actuator signals discussed above are **not** excluded: they are
real measurements with a real normal/abnormal distinction a more capable
detector could learn, which is a materially different situation from a
counter that a statistical detector was never going to handle regardless of
parameters.

---

## Code layout

```
src/fabpredict/
  ingest.py          NDJSON telemetry + fault-manifest reading (ground truth, read only here)
  detectors.py        static_threshold, rolling_zscore, ewma_drift + shared alerting logic
  isolation_forest.py  the algorithm itself, from scratch (ADR 0005)
  multivariate.py      isolation_forest and multivariate_residual, wired to the event bus's
                        telemetry shape
  health.py            composite health score + severity, both explicitly heuristic
  alerts.py            maintenance.alert payload builder + a minimal envelope writer
  evaluate.py          the offline evaluation harness: match findings to faults, score
  cli.py / __main__.py  `python -m fabpredict evaluate ...`
tests/                7 suites (unittest), 44 test methods
```

No dependency on `fabtwin_core` or any C++ code: FabPredict reads a plain
NDJSON log and a plain JSON manifest, the same files a human reviewer would
open. Nothing here imports anything from `projects/fabtwin` or
`projects/fabcontrol`.

## Tests

```bash
PYTHONPATH=projects/fabpredict/src python3 -m unittest discover \
    -s projects/fabpredict/tests -p "test_*.py"
```

| Suite | Cases | What it covers |
|---|---|---|
| `test_detectors` | 7 | static threshold edge-triggering + hysteresis, rolling z-score against a flat and a spiking baseline, EWMA drift against a sustained ramp and against pure noise |
| `test_multivariate` | 5 | residual detector against a signal that stays and one that leaves its correlates; isolation forest against a joint outlier; mismatched sample clocks rejected |
| `test_isolation_forest` | 6 | path-length edge cases, a clear outlier scores above 0.6, a cluster-center point scores as normal, a zero-variance feature does not produce NaN, fitting on fewer than 2 samples is rejected |
| `test_evaluate` | 5 | fault-window matching: true positive with correct latency, false positive outside every window, a repeat finding in the same window not double-counted, cross-equipment faults never match, recall/FP-rate arithmetic |
| `test_alerts` | 9 | payload schema-field completeness and validation, envelope sequence/event-id/timestamp shape, NDJSON round-trip |
| `test_health` | 6 | severity tiers, composite score monotonicity and its floor at 0 |
| `test_ingest` | 6 | NDJSON parsing (including a hard error on malformed JSON), telemetry extraction and sorting, fault-manifest active-window derivation |

The real end-to-end path (a genuine `fabtwin_sim` fault-injected run, scored
by every detector, published as real `maintenance.alert` events and
validated against the shipped schema) is the Quick Start above, not a unit
test — it needs the C++ binary built, the same reason `wafervision_demo` and
`fabcontrol_demo` are standalone executables rather than something
`scripts/run_tests.sh` runs.

## Known limitations

* No regime-awareness. Every detector sees raw telemetry with no model of
  "the equipment is currently in a scheduled transition" versus steady
  state — see the duty-cycle finding above. A real system would likely gate
  detectors on equipment state (from `equipment.state_change`) rather than
  running them blind across every sample.
* `health_score` is an explicitly heuristic weighted aggregate
  (`fabpredict.health`), not a validated remaining-useful-life estimate —
  the schema's own field description says so, and this implementation makes
  no attempt to be more than that.
* The static-threshold limits in `evaluate.py` were picked from FabTwin's
  own documented sensor ranges, not tuned against this specific fault
  manifest — but they are still five hand-picked values, not a general
  mechanism for deriving a sane limit for an arbitrary new sensor.
* `isolation_forest` and `multivariate_residual` both assume the first
  `baseline_fraction` of any run is fault-free. A fault active from the very
  start of a run would bias their own baseline and is not handled.
