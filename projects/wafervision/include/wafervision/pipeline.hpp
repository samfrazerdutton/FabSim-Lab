// WaferVision: the CPU-scalar inspection pipeline.
//
// ingest -> preprocess -> wafer-region segmentation -> threshold -> morphology
// -> connected-component labelling -> feature extraction -> classification ->
// radial defect map -> statistics.
//
// Each stage is a free function over plain data (Image, std::vector<>), not a
// method on a god object, so each is independently testable against a known
// analytic property -- the same "governing relation, not remembered output"
// philosophy FabTwin's physics tests use. run_pipeline() at the bottom wires
// them together and is what production code calls.

#ifndef WAFERVISION_PIPELINE_HPP
#define WAFERVISION_PIPELINE_HPP

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fabsim/config.hpp"
#include "wafervision/image.hpp"

namespace wafervision {

// ---------------------------------------------------------------------------
// Segmentation
// ---------------------------------------------------------------------------

struct WaferRegion {
    double center_x = 0.0;
    double center_y = 0.0;
    double radius_px = 0.0;
    // 1 inside the detected wafer disk, 0 outside. Same dimensions as the
    // source image.
    std::vector<std::uint8_t> mask;
    int width = 0;
    int height = 0;
    double mean_background_level =
        0.0;  // mean intensity inside the mask, filled in by segment_wafer
};

// Finds the wafer disk by thresholding against the known outside-wafer level
// and taking the bounding circle of the largest resulting connected region.
// This does not assume the center or radius -- it discovers both, which is
// what lets the rest of the pipeline work on a wafer placed anywhere in
// frame rather than one hand-centred for a demo.
WaferRegion segment_wafer(const Image& img);

// ---------------------------------------------------------------------------
// Threshold
// ---------------------------------------------------------------------------

// Per-pixel absolute deviation from the region's mean background level,
// restricted to the wafer mask (0 outside it).
std::vector<double> compute_deviation(const Image& img, const WaferRegion& region);

// A pixel is a candidate defect pixel when its deviation exceeds
// sigma_multiple standard deviations of the in-mask deviation distribution.
std::vector<std::uint8_t> threshold_defects(const std::vector<double>& deviation,
                                            const WaferRegion& region, double sigma_multiple);

// ---------------------------------------------------------------------------
// Morphology (3x3 structuring element, 8-connectivity)
// ---------------------------------------------------------------------------

std::vector<std::uint8_t> erode(const std::vector<std::uint8_t>& mask, int width, int height);
std::vector<std::uint8_t> dilate(const std::vector<std::uint8_t>& mask, int width, int height);
// open = erode then dilate: removes isolated single-pixel noise without
// shrinking larger blobs net.
std::vector<std::uint8_t> morphological_open(const std::vector<std::uint8_t>& mask, int width,
                                             int height);

// ---------------------------------------------------------------------------
// Connected-component labelling
// ---------------------------------------------------------------------------

struct Blob {
    int label = 0;
    int area_px = 0;
    double sum_x = 0.0, sum_y = 0.0;
    double sum_xx = 0.0, sum_yy = 0.0, sum_xy = 0.0;  // for the second-moment ellipse
    double sum_intensity = 0.0;
    int min_x = 0, min_y = 0, max_x = 0, max_y = 0;

    double centroid_x() const { return sum_x / static_cast<double>(area_px); }
    double centroid_y() const { return sum_y / static_cast<double>(area_px); }
    double mean_intensity() const { return sum_intensity / static_cast<double>(area_px); }
};

struct LabelResult {
    std::vector<int> labels;  // 0 = background, else 1-based blob index
    std::vector<Blob> blobs;
};

// Two-pass union-find labelling, 8-connectivity. intensity_img supplies the
// per-pixel intensities accumulated into each blob's moments.
LabelResult label_connected_components(const std::vector<std::uint8_t>& mask, int width, int height,
                                       const Image& intensity_img);

// ---------------------------------------------------------------------------
// Feature extraction and classification
// ---------------------------------------------------------------------------

struct Defect {
    int defect_id = 0;
    std::string klass;
    double centroid_x = 0.0, centroid_y = 0.0;
    int bbox_x = 0, bbox_y = 0, bbox_w = 0, bbox_h = 0;
    int area_px = 0;
    double elongation = 1.0;
    double mean_intensity = 0.0;
    double confidence = 0.0;
    int radial_zone = -1;
};

struct ClassifierConfig {
    // Blobs smaller than this are treated as sensor/threshold noise and
    // dropped before classification, not reported as unclassified.
    int min_area_px = 4;
    double scratch_elongation_threshold = 2.5;
    int particle_max_area_px = 50;
    // Signed deviation of a blob's mean intensity from the region background;
    // large negative selects missing_region, moderate positive selects
    // surface_irregularity.
    double missing_region_intensity_threshold = -40.0;
    double surface_irregularity_intensity_threshold = 15.0;

    static ClassifierConfig from_config(const fabsim::Config& cfg);
};

// Elongation is the major/minor axis ratio of the blob's second-moment
// ellipse (eigenvalues of the covariance matrix); it is >= 1 by construction
// and is what distinguishes a scratch from a round particle of the same area.
// background_level is the region's mean background, used to sign the
// intensity deviation each class rule reads.
std::vector<Defect> classify_blobs(const std::vector<Blob>& blobs, double background_level,
                                   const ClassifierConfig& cfg);

// Equal-area radial zone index for a point at normalized radius r/R in
// [0, 1], out of zone_count equal-area annuli. Zone i spans r/R in
// [sqrt(i/n), sqrt((i+1)/n)] -- the same partition
// fabtwin::RateModel::zone_normalized_radius uses, so a defect's radial_zone
// means the same physical annulus FabTwin's zone_thickness_nm indexes.
int radial_zone_for(double normalized_radius, std::size_t zone_count);

void assign_radial_zones(std::vector<Defect>& defects, const WaferRegion& region,
                         std::size_t zone_count);

std::string disposition_for(const std::vector<Defect>& defects, int reject_defect_count,
                            int reject_area_px);

// ---------------------------------------------------------------------------
// End-to-end orchestration
// ---------------------------------------------------------------------------

struct PipelineConfig {
    double threshold_sigma = 3.0;
    ClassifierConfig classifier;
    std::size_t radial_zones = 9;
    int reject_defect_count = 5;
    int reject_area_px = 300;
    std::string backend = "cpu_scalar";  // cpu_scalar | cpu_openmp | cuda

    static PipelineConfig from_config(const fabsim::Config& cfg);
};

struct InspectionOutcome {
    WaferRegion region;
    std::vector<Defect> defects;
    std::string disposition;
    std::map<std::string, double> timing_ms;
};

InspectionOutcome run_pipeline(const Image& img, const PipelineConfig& cfg);

}  // namespace wafervision

#endif  // WAFERVISION_PIPELINE_HPP
