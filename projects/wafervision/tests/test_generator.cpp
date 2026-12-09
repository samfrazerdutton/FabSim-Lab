// Tests for the synthetic wafer generator. The central claim: defects placed
// from a process result land in the zone the deviation actually came from,
// not scattered at random -- checked directly against the recorded ground
// truth, not inferred from pixels.

#include "wafervision/generator.hpp"

#include "fabsim/test_harness.hpp"

using namespace wafervision;

namespace {

GeneratorConfig base_config() {
    GeneratorConfig cfg;
    cfg.canvas_size = 160;
    cfg.wafer_radius_px = 70.0;
    cfg.background_noise_stddev = 2.0;
    cfg.baseline_particle_rate_per_wafer = 0.0;  // isolate process-driven placement
    cfg.process_defect_pressure = 50.0;  // force near-certain placement where deviation exists
    return cfg;
}

}  // namespace

FABSIM_TEST(a_blank_wafer_has_the_configured_canvas_and_wafer_geometry) {
    Generator gen(base_config());
    fabsim::Rng rng(1);
    const GeneratedWafer w = gen.generate_blank(rng);
    CHECK_EQ(w.image.width(), 160);
    CHECK_EQ(w.image.height(), 160);
    CHECK_NEAR(w.center_x, 80.0, 1e-9);
    CHECK_NEAR(w.center_y, 80.0, 1e-9);
    CHECK_NEAR(w.wafer_radius_px, 70.0, 1e-9);
}

FABSIM_TEST(zero_baseline_rate_places_no_defects_on_a_blank_wafer) {
    GeneratorConfig cfg = base_config();
    Generator gen(cfg);
    fabsim::Rng rng(2);
    // Run several seeds: a Poisson(0) baseline rate must never place anything,
    // not just happen not to on one draw.
    for (std::uint64_t seed = 0; seed < 20; ++seed) {
        fabsim::Rng r(seed);
        const GeneratedWafer w = gen.generate_blank(r);
        CHECK_EQ(w.ground_truth.size(), std::size_t(0));
    }
}

FABSIM_TEST(a_nonzero_baseline_rate_eventually_places_a_particle) {
    GeneratorConfig cfg = base_config();
    cfg.baseline_particle_rate_per_wafer = 3.0;
    Generator gen(cfg);
    bool saw_a_defect = false;
    for (std::uint64_t seed = 0; seed < 30 && !saw_a_defect; ++seed) {
        fabsim::Rng r(seed);
        const GeneratedWafer w = gen.generate_blank(r);
        if (!w.ground_truth.empty()) saw_a_defect = true;
    }
    CHECK(saw_a_defect);
}

FABSIM_TEST(a_single_badly_deviating_zone_gets_a_defect_placed_in_that_zone) {
    GeneratorConfig cfg = base_config();
    Generator gen(cfg);
    // 9 zones, uniform thickness except zone 4, which is wildly thin --
    // the physics-driven placement should land there with near certainty
    // given process_defect_pressure=50 above.
    std::vector<double> zones(9, 100.0);
    zones[4] = 10.0;

    bool found_in_zone_4 = false;
    for (std::uint64_t seed = 0; seed < 10; ++seed) {
        fabsim::Rng r(seed);
        const GeneratedWafer w = gen.generate_from_process(zones, /*within_spec=*/true, r);
        for (const GroundTruthDefect& d : w.ground_truth) {
            if (d.zone == 4) found_in_zone_4 = true;
        }
    }
    CHECK(found_in_zone_4);
}

FABSIM_TEST(uniform_zones_place_no_process_driven_defect) {
    GeneratorConfig cfg = base_config();
    cfg.baseline_particle_rate_per_wafer = 0.0;
    Generator gen(cfg);
    std::vector<double> zones(9, 100.0);  // zero deviation everywhere
    fabsim::Rng rng(7);
    const GeneratedWafer w = gen.generate_from_process(zones, /*within_spec=*/true, rng);
    CHECK_EQ(w.ground_truth.size(), std::size_t(0));
}

FABSIM_TEST(an_out_of_spec_result_always_leaves_a_defect_in_its_worst_zone) {
    GeneratorConfig cfg = base_config();
    cfg.baseline_particle_rate_per_wafer = 0.0;
    cfg.process_defect_pressure = 0.0;  // disable the probabilistic path entirely
    Generator gen(cfg);
    std::vector<double> zones(9, 100.0);
    zones[2] =
        95.0;  // mild deviation, worst zone is 2, but within_spec=false still forces a defect
    fabsim::Rng rng(11);
    const GeneratedWafer w = gen.generate_from_process(zones, /*within_spec=*/false, rng);
    REQUIRE(!w.ground_truth.empty());
    bool found_in_worst_zone = false;
    for (const GroundTruthDefect& d : w.ground_truth) {
        if (d.zone == 2) found_in_worst_zone = true;
    }
    CHECK(found_in_worst_zone);
}

FABSIM_TEST_MAIN()
