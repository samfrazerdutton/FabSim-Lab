# WaferVision — Wafer Inspection Pipeline

A synthetic wafer-image inspection pipeline: generate a plausible wafer
image, find defects in it, classify them, and publish the result against the
versioned schemas in `shared/schemas/v1/`. The CPU path is complete and
tested; CUDA kernels for the data-parallel stages are not written yet — see
[§ CUDA status](#cuda-status).

> **No real inspection data exists here, and none is claimed.** Every image
> is synthetic. `image.source` on every published event is
> `"synthetic_generator"`, and the schema's own description says why.

---

## Quick start

```bash
scripts/build.sh                 # builds wafervision_core, wafervision_demo, tests
build/bin/wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json \
                           --out runs/wafervision_demo.ndjson
```

This runs a **real FabTwin lot through a real `ClusterTool`** and inspects
every wafer as it reaches `inspection_queued`, through the
`InspectionHook` seam documented in
[`docs/ARCHITECTURE.md`](../../docs/ARCHITECTURE.md). The resulting NDJSON
log interleaves FabTwin's and WaferVision's events on one bus, exactly as the
integrated pipeline will.

```
WaferVision inspecting FabTwin lot LOT-A2
  facility / tool ..... FAB-A / TOOL-A
  wafers completed ..... 4
  wafers inspected ..... 4
  simulated time ....... 249.05 s
  events published ..... 1294 (FabTwin + WaferVision on one bus)
```

Validate the combined log against the shipped schemas:

```bash
python3 tests/test_schema_conformance.py runs/wafervision_demo.ndjson
```

---

## The pipeline

```
ingest → preprocess → wafer-region segmentation → threshold → morphology
  → connected-component labelling → feature extraction → classification
  → radial defect map → statistics → report
```

| Stage | What it does | Why this way |
|---|---|---|
| Segmentation | Otsu's method finds the bimodal split between the wafer disk and its background, then connected components picks the largest resulting region | makes no assumption about which fixed intensity the background happens to be at — only that the image is bimodal, which is the one property any wafer-on-a-mount image actually has |
| Threshold | flags pixels whose deviation from the region's mean exceeds a configurable multiple of the in-region standard deviation | adapts to the image's own noise floor rather than a fixed level |
| Morphology | 3×3 erode-then-dilate (open) | removes isolated single-pixel noise without shrinking a real blob net |
| Connected components | two-pass union-find labelling, 8-connectivity, accumulating each blob's area, centroid and second moments in the same sweep | the classic sequential CCL algorithm; also the stage CUDA will target first, since parallel CCL is genuinely hard |
| Classification | rule-based on area, elongation (the second-moment ellipse's major/minor axis ratio) and signed mean-intensity deviation | `confidence` is documented as a rule margin, not a calibrated probability, and the code says so at the point it is computed |
| Radial zone | equal-area annulus index, identical formula to `fabtwin::RateModel::zone_normalized_radius` | a defect's `radial_zone` means the same physical annulus FabTwin's `zone_thickness_nm` indexes, with no translation needed |

## The generator

There is no real inspection dataset, so a synthetic one has to be good enough
to exercise the pipeline meaningfully. `Generator::generate_from_process`
takes FabTwin's real `ProcessOutcome::zone_thickness_nm` (centre first,
equal-area zones) and:

* computes each zone's deviation from the mean thickness;
* places a defect in a zone with probability proportional to that deviation
  (scaled by `process_defect_pressure`), so defects land where the physics
  says the process actually drifted, not scattered uniformly at random;
* if the recipe finished `within_spec: false`, unconditionally places a
  defect in the worst zone — an excursion severe enough to fail the process
  is severe enough to leave something visible;
* separately places a Poisson-distributed count of baseline particles,
  independent of process health, because stray contamination happens on a
  perfectly healthy run too.

Four defect shapes with deliberately distinct visual signatures (not one
blob relabelled four ways): a bright compact **particle**, a thin **scratch**
with high elongation, a diffuse moderate-contrast **surface_irregularity**,
and a large, strongly dark **missing_region**.

`GroundTruthDefect` records exactly what was drawn and is returned to the
caller for testing and measurement only — it is never part of what gets
published. That is the same separation FabTwin's `FaultInjector` keeps
between injected faults and the telemetry stream, for the same reason: a
detector's measured recall means nothing if it can see the label.

## Statistics and units

`defect.statistics.radial_density` is documented as defects per cm². Equal-
area zones make a per-zone *count* already proportional to a per-cm² density
up to one constant, but **the pixel-to-physical-size mapping used to compute
that constant (`Inspector::flush_statistics`) is a placeholder** — this
synthetic generator has no real wafer diameter behind its canvas size. The
unit label on the schema is correct for when a real (or calibrated synthetic)
pixel pitch exists; today's numbers are internally consistent but should not
be read as absolute defect densities.

---

## Code layout

```
include/wafervision/
  image.hpp        Image, PGM (P5) read/write — no OpenCV, see ADR 0002
  generator.hpp     synthetic wafer + defect placement
  pipeline.hpp       segmentation through statistics, as free functions
  inspector.hpp       glue: generator + pipeline -> the event bus
src/                 the matching implementations, plus main.cpp (the demo)
tests/                4 suites
```

`wafervision_core` has no dependency on `fabtwin_core`: `Inspector::inspect`
takes plain data (a zone-thickness vector, a `within_spec` flag), not a
`fabtwin::Wafer`, so the library is testable standalone. Only
`wafervision_demo` links `fabtwin_core`, to do the `fabtwin::Wafer` -> plain-
data adaptation and actually exercise the integration end to end.

---

## Tests

```bash
scripts/run_tests.sh
```

| Suite | Cases | What it covers |
|---|---|---|
| `wafervision.pipeline` | 20 | segmentation, threshold, morphology, CCL, classification, radial zones, disposition, and full end-to-end detection |
| `wafervision.generator` | 6 | defects land in the zone their deviation came from; zero deviation places nothing; an out-of-spec result always leaves a visible defect |
| `wafervision.image` | 6 | PGM round-trips byte-for-byte; malformed input is rejected |
| `wafervision.inspector` | 3 | the right event types and counts publish; the statistics window resets after a flush |

Pipeline-stage tests follow FabTwin's philosophy: assert against a **known
analytic property** on a hand-built input (a rendered disk of known radius,
a single-pixel mask, two disjoint blobs of known area, a line of known
elongation), not against remembered output. `run_pipeline_finds_nothing_on_a_generated_wafer_with_no_defects`
is the false-positive control, checked across 15 seeds, not one.

### Bugs this caught

* `Image`'s constructor sized its pixel buffer from `width * height` in the
  member-initializer list, **before** the body's "must be positive" check
  ran — a negative height cast to `size_t` became an enormous allocation
  request instead of a clean rejection. Fixed by validating first, sizing
  the buffer in the constructor body second.
* `generate_from_process`'s early return on `process_defect_pressure <= 0`
  also skipped the unconditional "always leave a defect when out of spec"
  guarantee, which has nothing to do with that pressure setting — the two
  claims were wrongly coupled by one `return`.
* `segment_wafer` originally re-derived the "inside the wafer" mask as a
  geometric disk from the equivalent-area radius, rather than using the
  actual thresholded-and-labelled pixel set. The two differ by the disk's
  own rasterization error, which leaked a thin ring of true background
  pixels into every downstream mean/deviation/threshold computation —
  caught by a zero-noise test expecting an exact background level and an
  exact flagged-pixel count, both of which were off by a boundary ring
  until the mask was made pixel-exact instead of geometric.
* A uniform (no-contrast) input image produced no analytic variance peak,
  so `segment_wafer` silently treated the entire frame as "the wafer" rather
  than reporting that there was nothing to segment. Fixed to throw when
  Otsu's method finds no real split.

---

## CUDA status

**Not started.** Every current `InspectionResultPayload.backend` is
`"cpu_scalar"`. Connected-component labelling is the stage most worth a CUDA
kernel and also the genuinely hard one to parallelize correctly; threshold
and morphology are the easier, embarrassingly-parallel stages a kernel would
likely target first. No kernel will be claimed to accelerate anything until
it actually executes successfully on the target GPU (RTX 2060 Max-Q, sm_75)
and is validated bit-identical (or within a documented tolerance) against
this CPU path. See [`ROADMAP.md`](../../ROADMAP.md#phase-3--wafervision--cpu-path--cuda)
for the remaining scope.

## Known limitations

* No real inspection dataset, and none is claimed — see the disclaimer above.
* `radial_density`'s physical units rest on a placeholder pixel-to-cm²
  constant — see "Statistics and units" above.
* The classifier is rule-based on three features (area, elongation, signed
  intensity deviation). It has no learned component and makes no claim to
  generalize beyond the four synthetic defect shapes this generator draws.
* `ClusterTool` does not yet route its wafers through `wafervision_demo` by
  default — the integration is demonstrated by the dedicated demo binary,
  not folded into `fabtwin_sim`'s own run.
