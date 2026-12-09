// Tests for the inspection pipeline stages. Each stage is checked against a
// known analytic property on a hand-built input, not against remembered
// pipeline output -- the same philosophy FabTwin's physics tests use: a
// failure here means a stage is wrong, not that some number moved.

#include "wafervision/pipeline.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "fabsim/test_harness.hpp"
#include "wafervision/generator.hpp"

using namespace wafervision;

namespace {

// A clean disk: background_level inside radius r of (cx, cy), a different
// level outside, no noise. The simplest input with a known, exact answer.
Image make_disk(int canvas, double cx, double cy, double radius, std::uint8_t inside,
                std::uint8_t outside) {
    Image img(canvas, canvas, outside);
    for (int y = 0; y < canvas; ++y) {
        for (int x = 0; x < canvas; ++x) {
            const double dx = static_cast<double>(x) + 0.5 - cx;
            const double dy = static_cast<double>(y) + 0.5 - cy;
            if (std::sqrt(dx * dx + dy * dy) <= radius) img.at(x, y) = inside;
        }
    }
    return img;
}

}  // namespace

// ---------------------------------------------------------------------------
// Segmentation
// ---------------------------------------------------------------------------

FABSIM_TEST(segment_wafer_recovers_a_known_disk_center_and_radius) {
    const Image img = make_disk(200, 100.0, 100.0, 60.0, 200, 20);
    const WaferRegion region = segment_wafer(img);
    CHECK_NEAR(region.center_x, 100.0, 1.0);
    CHECK_NEAR(region.center_y, 100.0, 1.0);
    CHECK_NEAR(region.radius_px, 60.0, 1.5);
    CHECK_NEAR(region.mean_background_level, 200.0, 1.0);
}

FABSIM_TEST(segment_wafer_tracks_an_off_center_disk) {
    const Image img = make_disk(200, 60.0, 140.0, 40.0, 220, 10);
    const WaferRegion region = segment_wafer(img);
    CHECK_NEAR(region.center_x, 60.0, 1.0);
    CHECK_NEAR(region.center_y, 140.0, 1.0);
    CHECK_NEAR(region.radius_px, 40.0, 1.5);
}

FABSIM_TEST(segment_wafer_on_a_blank_image_throws) {
    const Image img(50, 50, 128);  // perfectly uniform: no bimodal split possible
    CHECK_THROWS_AS(segment_wafer(img), std::invalid_argument);
}

// ---------------------------------------------------------------------------
// Threshold
// ---------------------------------------------------------------------------

FABSIM_TEST(threshold_recovers_exactly_a_single_high_contrast_blob) {
    Image img = make_disk(160, 80.0, 80.0, 60.0, 180, 10);
    // A sharp 5x5 square, far outside the noise floor (which is zero here).
    for (int y = 78; y < 83; ++y) {
        for (int x = 78; x < 83; ++x)
            img.at(x, y) = 250;
    }
    const WaferRegion region = segment_wafer(img);
    const std::vector<double> deviation = compute_deviation(img, region);
    const std::vector<std::uint8_t> defects = threshold_defects(deviation, region, 3.0);

    int flagged = 0;
    for (std::uint8_t v : defects)
        flagged += v;
    // Zero background noise means the threshold floor (a 1-level minimum)
    // flags exactly the 25 pixels that actually differ, no more.
    CHECK_EQ(flagged, 25);
}

FABSIM_TEST(threshold_flags_nothing_on_a_perfectly_uniform_wafer) {
    const Image img = make_disk(160, 80.0, 80.0, 60.0, 180, 10);
    const WaferRegion region = segment_wafer(img);
    const std::vector<double> deviation = compute_deviation(img, region);
    const std::vector<std::uint8_t> defects = threshold_defects(deviation, region, 3.0);
    for (std::uint8_t v : defects)
        CHECK_EQ(int(v), 0);
}

// ---------------------------------------------------------------------------
// Morphology
// ---------------------------------------------------------------------------

FABSIM_TEST(erode_removes_an_isolated_single_pixel) {
    std::vector<std::uint8_t> mask(10 * 10, 0);
    mask[5 * 10 + 5] = 1;
    const std::vector<std::uint8_t> eroded = erode(mask, 10, 10);
    for (std::uint8_t v : eroded)
        CHECK_EQ(int(v), 0);
}

FABSIM_TEST(erode_of_a_full_image_shrinks_to_the_interior) {
    const int w = 8, h = 8;
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(w * h), 1);
    const std::vector<std::uint8_t> eroded = erode(mask, w, h);
    int count = 0;
    for (std::uint8_t v : eroded)
        count += v;
    // Every border pixel has an out-of-bounds (= 0) neighbor, so only the
    // (w-2) x (h-2) interior survives.
    CHECK_EQ(count, (w - 2) * (h - 2));
}

FABSIM_TEST(dilate_of_a_single_pixel_produces_its_full_3x3_neighborhood) {
    std::vector<std::uint8_t> mask(10 * 10, 0);
    mask[5 * 10 + 5] = 1;
    const std::vector<std::uint8_t> dilated = dilate(mask, 10, 10);
    int count = 0;
    for (std::uint8_t v : dilated)
        count += v;
    CHECK_EQ(count, 9);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            CHECK_EQ(int(dilated[static_cast<std::size_t>((5 + dy) * 10 + (5 + dx))]), 1);
        }
    }
}

FABSIM_TEST(open_removes_isolated_noise_but_keeps_a_solid_blob_intact) {
    const int w = 20, h = 20;
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(w * h), 0);
    // A solid 6x6 blob, well clear of the border.
    for (int y = 7; y < 13; ++y) {
        for (int x = 7; x < 13; ++x)
            mask[static_cast<std::size_t>(y * w + x)] = 1;
    }
    // Isolated single-pixel noise, far from the blob.
    mask[static_cast<std::size_t>(2 * w + 2)] = 1;

    const std::vector<std::uint8_t> opened = morphological_open(mask, w, h);
    CHECK_EQ(int(opened[static_cast<std::size_t>(2 * w + 2)]), 0);  // noise gone
    int blob_count = 0;
    for (int y = 7; y < 13; ++y) {
        for (int x = 7; x < 13; ++x)
            blob_count += opened[static_cast<std::size_t>(y * w + x)];
    }
    CHECK_EQ(blob_count, 36);  // the solid blob survives open unchanged
}

// ---------------------------------------------------------------------------
// Connected-component labelling
// ---------------------------------------------------------------------------

FABSIM_TEST(two_disjoint_blobs_are_labelled_as_two_components_with_exact_areas) {
    const int w = 30, h = 30;
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(w * h), 0);
    for (int y = 2; y < 5; ++y)  // 3x3 = 9 px
        for (int x = 2; x < 5; ++x)
            mask[static_cast<std::size_t>(y * w + x)] = 1;
    for (int y = 20; y < 24; ++y)  // 4x4 = 16 px
        for (int x = 20; x < 24; ++x)
            mask[static_cast<std::size_t>(y * w + x)] = 1;

    const Image intensity(w, h, 100);
    const LabelResult result = label_connected_components(mask, w, h, intensity);
    REQUIRE(result.blobs.size() == 2);

    std::vector<int> areas;
    for (const Blob& b : result.blobs)
        areas.push_back(b.area_px);
    std::sort(areas.begin(), areas.end());
    CHECK_EQ(areas[0], 9);
    CHECK_EQ(areas[1], 16);
}

FABSIM_TEST(diagonally_touching_pixels_are_one_component_under_8_connectivity) {
    const int w = 10, h = 10;
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(w * h), 0);
    mask[static_cast<std::size_t>(3 * w + 3)] = 1;
    mask[static_cast<std::size_t>(4 * w + 4)] = 1;  // touches (3,3) only diagonally
    const Image intensity(w, h, 100);
    const LabelResult result = label_connected_components(mask, w, h, intensity);
    REQUIRE(result.blobs.size() == 1);
    CHECK_EQ(result.blobs[0].area_px, 2);
}

FABSIM_TEST(an_elongated_blob_has_high_elongation_and_a_compact_blob_has_low_elongation) {
    const int w = 60, h = 60;
    std::vector<std::uint8_t> line_mask(static_cast<std::size_t>(w * h), 0);
    for (int x = 10; x < 50; ++x)
        line_mask[static_cast<std::size_t>(30 * w + x)] = 1;  // 1px-wide, 40px-long line
    std::vector<std::uint8_t> square_mask(static_cast<std::size_t>(w * h), 0);
    for (int y = 20; y < 30; ++y)
        for (int x = 20; x < 30; ++x)
            square_mask[static_cast<std::size_t>(y * w + x)] = 1;  // 10x10 square

    const Image intensity(w, h, 100);
    const LabelResult line = label_connected_components(line_mask, w, h, intensity);
    const LabelResult square = label_connected_components(square_mask, w, h, intensity);
    REQUIRE(line.blobs.size() == 1);
    REQUIRE(square.blobs.size() == 1);

    ClassifierConfig cfg;
    const std::vector<Defect> line_defects = classify_blobs(line.blobs, 100.0, cfg);
    const std::vector<Defect> square_defects = classify_blobs(square.blobs, 100.0, cfg);
    REQUIRE(line_defects.size() == 1);
    REQUIRE(square_defects.size() == 1);
    CHECK_GT(line_defects[0].elongation, square_defects[0].elongation);
    CHECK_LT(square_defects[0].elongation, 2.0);
    CHECK_GT(line_defects[0].elongation, cfg.scratch_elongation_threshold);
}

// ---------------------------------------------------------------------------
// Classification
// ---------------------------------------------------------------------------

FABSIM_TEST(classification_rules_pick_distinct_classes_for_distinct_signatures) {
    ClassifierConfig cfg;
    const double background = 180.0;

    Blob particle;  // small, bright, compact
    particle.area_px = 12;
    particle.sum_x = 6 * 12;
    particle.sum_y = 6 * 12;
    particle.sum_xx = 40 * 12;
    particle.sum_yy = 40 * 12;
    particle.sum_xy = 36 * 12;
    particle.sum_intensity = (background + 60.0) * 12;

    Blob missing;  // large, strongly dark
    missing.area_px = 80;
    missing.sum_x = 6 * 80;
    missing.sum_y = 6 * 80;
    missing.sum_xx = 40 * 80;
    missing.sum_yy = 40 * 80;
    missing.sum_xy = 36 * 80;
    missing.sum_intensity = (background - 100.0) * 80;

    const std::vector<Defect> defects = classify_blobs({particle, missing}, background, cfg);
    REQUIRE(defects.size() == 2);
    CHECK_EQ(defects[0].klass, std::string("particle"));
    CHECK_EQ(defects[1].klass, std::string("missing_region"));
}

FABSIM_TEST(blobs_smaller_than_min_area_are_dropped_before_classification) {
    ClassifierConfig cfg;
    cfg.min_area_px = 10;
    Blob tiny;
    tiny.area_px = 2;
    tiny.sum_intensity = 200.0 * 2;
    const std::vector<Defect> defects = classify_blobs({tiny}, 180.0, cfg);
    CHECK_EQ(defects.size(), std::size_t(0));
}

// ---------------------------------------------------------------------------
// Radial zones
// ---------------------------------------------------------------------------

FABSIM_TEST(radial_zone_for_matches_the_equal_area_partition_exactly) {
    // n=4 zones: boundaries at r/R = sqrt(0.25), sqrt(0.5), sqrt(0.75), 1.
    CHECK_EQ(radial_zone_for(0.0, 4), 0);
    CHECK_EQ(radial_zone_for(0.49, 4), 0);
    CHECK_EQ(radial_zone_for(0.51, 4), 1);  // sqrt(0.25) = 0.5
    CHECK_EQ(radial_zone_for(std::sqrt(0.5) + 0.001, 4), 2);
    CHECK_EQ(radial_zone_for(std::sqrt(0.75) + 0.001, 4), 3);
    CHECK_EQ(radial_zone_for(1.0, 4), 3);
    CHECK_EQ(radial_zone_for(1.5, 4), 3);  // clamped, not out of range
}

FABSIM_TEST(assign_radial_zones_is_consistent_with_a_defects_actual_distance) {
    WaferRegion region;
    region.center_x = 100.0;
    region.center_y = 100.0;
    region.radius_px = 100.0;
    std::vector<Defect> defects(1);
    defects[0].centroid_x =
        100.0 + 100.0 * std::sqrt(0.5) + 0.5;  // r/R just past the zone-0/zone-1 boundary
    defects[0].centroid_y = 100.0;
    assign_radial_zones(defects, region, 2);
    CHECK_EQ(defects[0].radial_zone, 1);
}

// ---------------------------------------------------------------------------
// Disposition
// ---------------------------------------------------------------------------

FABSIM_TEST(disposition_escalates_with_defect_count_and_area) {
    CHECK_EQ(disposition_for({}, 5, 300), std::string("pass"));

    std::vector<Defect> few(2);
    few[0].area_px = 10;
    few[1].area_px = 10;
    CHECK_EQ(disposition_for(few, 5, 300), std::string("review"));

    std::vector<Defect> many(6);
    for (Defect& d : many)
        d.area_px = 1;
    CHECK_EQ(disposition_for(many, 5, 300), std::string("reject"));

    std::vector<Defect> big(1);
    big[0].area_px = 400;
    CHECK_EQ(disposition_for(big, 5, 300), std::string("reject"));
}

// ---------------------------------------------------------------------------
// End to end
// ---------------------------------------------------------------------------

FABSIM_TEST(run_pipeline_finds_nothing_on_a_generated_wafer_with_no_defects) {
    GeneratorConfig gen_cfg;
    gen_cfg.baseline_particle_rate_per_wafer = 0.0;
    Generator gen(gen_cfg);
    PipelineConfig pipe_cfg;

    for (std::uint64_t seed = 0; seed < 15; ++seed) {
        fabsim::Rng rng(seed);
        const GeneratedWafer w = gen.generate_blank(rng);
        const InspectionOutcome outcome = run_pipeline(w.image, pipe_cfg);
        CHECK_MSG(outcome.defects.empty(),
                  "false positive on a defect-free wafer, seed " + std::to_string(seed));
    }
}

FABSIM_TEST(run_pipeline_detects_an_obvious_injected_defect) {
    GeneratorConfig gen_cfg;
    gen_cfg.baseline_particle_rate_per_wafer = 4.0;  // guarantee at least one defect
    Generator gen(gen_cfg);
    PipelineConfig pipe_cfg;

    bool detected_something = false;
    for (std::uint64_t seed = 0; seed < 15 && !detected_something; ++seed) {
        fabsim::Rng rng(seed);
        const GeneratedWafer w = gen.generate_blank(rng);
        if (w.ground_truth.empty()) continue;  // this seed happened to draw zero
        const InspectionOutcome outcome = run_pipeline(w.image, pipe_cfg);
        if (!outcome.defects.empty()) detected_something = true;
    }
    CHECK(detected_something);
}

FABSIM_TEST(run_pipeline_records_every_stages_timing) {
    GeneratorConfig gen_cfg;
    Generator gen(gen_cfg);
    fabsim::Rng rng(3);
    const GeneratedWafer w = gen.generate_blank(rng);
    const InspectionOutcome outcome = run_pipeline(w.image, PipelineConfig{});
    for (const char* stage :
         {"segment", "deviation", "threshold", "morphology", "label", "classify"}) {
        REQUIRE(outcome.timing_ms.count(stage) == 1);
        CHECK_GE(outcome.timing_ms.at(stage), 0.0);
    }
}

FABSIM_TEST_MAIN()
