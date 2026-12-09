"""FabPredict: staged predictive-maintenance detectors for FabSim-Lab.

Five detectors, deliberately staged from reliable to complex (static
threshold -> rolling z-score -> EWMA drift -> isolation forest ->
multivariate residual), each scored on detection latency and false-positive
rate against FabTwin's ground-truth fault manifest -- a label the detector
never sees, because it never enters the telemetry stream it reads.

    python3 -m fabpredict evaluate --log runs/faults.ndjson \
        --manifest runs/faults.manifest.json --out runs/fabpredict_alerts.ndjson
"""

__version__ = "0.1.0"
