// WaferVision: synthetic wafer image generation.
//
// There is no real inspection dataset here and none is claimed -- see the
// disclaimer on every schema's `image.source` field. What there is: a
// generator that places defects according to a physically motivated signal
// (FabTwin's per-zone process result) rather than scattering them uniformly
// at random, so the pipeline has something non-trivial and non-arbitrary to
// detect. Ground truth is returned to the caller for testing and measurement
// only -- it is never part of what gets published as an inspection.result
// event, the same separation FabTwin's fault injector keeps between injected
// faults and the telemetry stream.

#ifndef WAFERVISION_GENERATOR_HPP
#define WAFERVISION_GENERATOR_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "fabsim/config.hpp"
#include "fabsim/rng.hpp"
#include "wafervision/image.hpp"

namespace wafervision {

// One defect as actually drawn onto the canvas. Never published; used by
// tests to measure recall/precision against what the pipeline reports.
struct GroundTruthDefect {
    std::string klass;
    double center_x = 0.0;
    double center_y = 0.0;
    double size_px = 0.0;  // radius for blobs, length for a scratch
    int zone = -1;         // radial zone it was placed to represent, -1 if not process-driven
};

struct GeneratedWafer {
    Image image;
    double center_x = 0.0;
    double center_y = 0.0;
    double wafer_radius_px = 0.0;
    std::vector<GroundTruthDefect> ground_truth;
};

struct GeneratorConfig {
    int canvas_size = 320;
    double wafer_radius_px = 150.0;
    std::uint8_t background_level = 180;
    double background_noise_stddev = 3.0;
    std::uint8_t outside_wafer_level = 10;

    // Defects that occur regardless of process health -- stray particles from
    // handling, independent of which radial zone they land in.
    double baseline_particle_rate_per_wafer = 1.5;

    // How strongly a zone's thickness deviation from the mean drives extra
    // defect probability in that zone. 0 disables process-driven placement
    // entirely (generate_blank uses this).
    double process_defect_pressure = 6.0;

    static GeneratorConfig from_config(const fabsim::Config& cfg);
};

class Generator {
public:
    explicit Generator(GeneratorConfig cfg) : cfg_(cfg) {}

    // A wafer with only the baseline (process-independent) defect rate.
    // Used where a known, simple ground truth is wanted -- pipeline-stage
    // tests and the false-positive control.
    GeneratedWafer generate_blank(fabsim::Rng& rng) const;

    // zone_thickness_nm is FabTwin's ProcessOutcome::zone_thickness_nm
    // (centre first, equal-area annuli). Zones that deviate further from the
    // mean get a higher defect probability; a recipe that finished
    // within_spec=false additionally guarantees at least one defect in its
    // worst zone, modeling a process excursion severe enough to be visible.
    GeneratedWafer generate_from_process(const std::vector<double>& zone_thickness_nm,
                                         bool within_spec, fabsim::Rng& rng) const;

private:
    GeneratedWafer blank_canvas(fabsim::Rng& rng) const;
    void place_baseline_particles(GeneratedWafer& w, fabsim::Rng& rng) const;
    // angle_rng draws the placement angle and in-zone radius; shape_rng draws
    // which defect class and its size, kept separate so adding a particle
    // does not perturb which class later process-driven defects pick.
    void place_one_defect(GeneratedWafer& w, double radius_px, int zone, fabsim::Rng& rng) const;

    GeneratorConfig cfg_;
};

}  // namespace wafervision

#endif  // WAFERVISION_GENERATOR_HPP
