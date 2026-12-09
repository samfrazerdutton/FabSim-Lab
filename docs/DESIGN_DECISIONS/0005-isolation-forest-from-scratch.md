# 0005 — FabPredict's isolation forest is implemented from scratch, not taken from scikit-learn

* Status: accepted
* Date: 2026-12-09

## Context

ROADMAP.md's Phase 4 scope names isolation forest as FabPredict's fourth
detector stage, "implemented in numpy; justified in an ADR." Two real
options exist: implement the algorithm (Liu, Ting & Zhou, 2008) directly in
numpy, or depend on `scikit-learn`, which ships a mature, optimized
implementation.

`scikit-learn` is not installed in the reference environment, and nothing
before this phase has needed a Python runtime dependency at all —
`pyproject.toml`'s own comment says so. Adding it would be the first case of
"a library does the actual work" anywhere in this portfolio's detection or
simulation code.

## Decision

Implement isolation forest from scratch in numpy
(`projects/fabpredict/src/fabpredict/isolation_forest.py`): random binary
trees over random feature/split-value choices, path length averaged across
the forest, normalized against the expected path length of a uniformly
random point in a binary search tree of the same subsample size — the
algorithm's own closed-form definition, not an approximation of it.

This is consistent with every other "which implementation" decision in this
repository: FabTwin's physical models are hand-derived rather than taken
from a process simulator, FabControl's state machine is hand-written with
Rust as an independent *oracle* rather than a linked dependency (ADR 0004),
and WaferVision's CPU pipeline is hand-written with CUDA kernels meant to be
validated against it rather than calling a vision library. The recurring
rule is: implement the thing and show the result, don't call a library and
relabel the result as the work.

## What was rejected

| Option | Why not |
|---|---|
| `scikit-learn`'s `IsolationForest` | Not installed here, and would be the first case in this codebase of a detection algorithm being a library call rather than an implementation. The algorithm is short enough (a few hundred lines) that "too much work to implement" is not a real argument for it specifically, unlike e.g. a production-grade CKKS library (FabCrypt, Phase 5, correctly does depend on one). |
| A different, simpler multivariate method as a substitute (e.g. Mahalanobis distance) | Would mean not building what the roadmap actually asked for. Isolation forest's property of not needing a distance metric or an assumed distribution is also a genuine fit for sensor data that is not jointly Gaussian. |
| Vendoring a trimmed copy of scikit-learn's implementation | Same objection as depending on it, plus a licensing and provenance question neither this project nor its reviewer should have to resolve for a few hundred lines of math. |

## Consequences

* **Not optimized for scale.** This implementation builds trees with plain
  Python recursion and scores points one at a time; scikit-learn's is
  vectorized and uses Cython. For the data sizes this project produces (one
  run is at most a few thousand samples), this is not a real cost — the
  real evaluation run in `tests/test_evaluate.py`'s integration path takes
  well under a second — but it would not be the right choice at the scale a
  production fleet's telemetry reaches.
* **No feature importance, no `contamination` auto-threshold, and none of
  scikit-learn's other conveniences.** `IsolationForestDetector` in
  `multivariate.py` picks its own fixed score threshold instead, documented
  as a constant rather than derived from an unstated heuristic.
* The implementation is directly testable and read without crossing into a
  third-party codebase: `tests/test_isolation_forest.py` asserts the
  algorithm's own defining properties (a clear outlier scores higher than
  the cluster it sits outside, a point at the cluster center scores as
  normal) rather than merely checking that a call to someone else's
  function returns a number.

## Revisit if

The data volume FabPredict needs to process in one evaluation grows large
enough that this implementation's wall-clock cost becomes the actual
bottleneck (it is not, today) — at which point vectorizing the Python
implementation further is the first thing to try before reaching for a
dependency, since the bottleneck would be implementation efficiency, not a
missing algorithm.
