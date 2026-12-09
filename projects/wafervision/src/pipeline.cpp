#include "wafervision/pipeline.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <numeric>
#include <stdexcept>

#include "fabsim/config.hpp"

namespace wafervision {

namespace {

[[noreturn]] void bad_arg(const std::string& msg) {
    throw std::invalid_argument("wafervision: " + msg);
}

// 8-neighbor offsets, used by both morphology and the CCL pass.
constexpr int kNeighborDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int kNeighborDy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};

std::size_t idx(int x, int y, int width) {
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
           static_cast<std::size_t>(x);
}

}  // namespace

// ---------------------------------------------------------------------------
// Segmentation
// ---------------------------------------------------------------------------

WaferRegion segment_wafer(const Image& img) {
    const int width = img.width();
    const int height = img.height();

    // Otsu's method: the threshold that maximizes between-class variance
    // over a 256-bin histogram. Chosen because it makes no assumption about
    // which fixed intensity the background happens to be at -- only that the
    // image is bimodal (wafer disk versus background), which is the one
    // property any inspection image of a wafer on a mount actually has.
    std::array<std::int64_t, 256> hist{};
    for (std::size_t i = 0; i < img.size(); ++i)
        ++hist[img.data()[i]];

    const double total = static_cast<double>(img.size());
    double sum_all = 0.0;
    for (int t = 0; t < 256; ++t) {
        sum_all += static_cast<double>(t) * static_cast<double>(hist[static_cast<std::size_t>(t)]);
    }

    double best_variance = -1.0;
    int best_t = 127;
    double weight_below = 0.0;
    double sum_below = 0.0;
    for (int t = 0; t < 255; ++t) {
        weight_below += static_cast<double>(hist[static_cast<std::size_t>(t)]);
        sum_below +=
            static_cast<double>(t) * static_cast<double>(hist[static_cast<std::size_t>(t)]);
        if (weight_below <= 0.0 || weight_below >= total) continue;
        const double weight_above = total - weight_below;
        const double mean_below = sum_below / weight_below;
        const double mean_above = (sum_all - sum_below) / weight_above;
        const double variance =
            weight_below * weight_above * (mean_below - mean_above) * (mean_below - mean_above);
        if (variance > best_variance) {
            best_variance = variance;
            best_t = t;
        }
    }
    // A uniform (or near-uniform) image has no split that separates any
    // pixels at all -- every candidate t left all pixels on one side, so the
    // loop above never updated best_variance from its sentinel. That is not
    // a wafer image with low contrast; it is not a wafer image at all.
    if (best_variance < 0.0) {
        bad_arg("segment_wafer: image has no bimodal content to segment (uniform input)");
    }

    // The wafer disk is whichever side of the split has the higher mean
    // intensity in this project's synthetic images (background mount is
    // dark); that is a property of how the generator renders wafers, stated
    // once here rather than assumed silently in each caller.
    std::vector<std::uint8_t> raw_mask(img.size(), 0);
    for (std::size_t i = 0; i < img.size(); ++i) {
        raw_mask[i] = (img.data()[i] > best_t) ? 1 : 0;
    }

    const LabelResult labelled = label_connected_components(raw_mask, width, height, img);
    if (labelled.blobs.empty())
        bad_arg("segment_wafer: no foreground region found (image may be blank)");

    const Blob* largest = &labelled.blobs.front();
    for (const Blob& b : labelled.blobs) {
        if (b.area_px > largest->area_px) largest = &b;
    }

    WaferRegion region;
    region.width = width;
    region.height = height;
    region.center_x = largest->centroid_x();
    region.center_y = largest->centroid_y();
    // Equivalent-area radius: a convenient scalar for reporting and for the
    // (coarse, zone-granularity) radial classification later. It is not used
    // to redefine which pixels are "inside" below -- see why underneath.
    region.radius_px = std::sqrt(static_cast<double>(largest->area_px) / 3.14159265358979323846);

    // region.mask is the actual thresholded-and-labelled pixel set, not a
    // geometric disk re-derived from the equivalent-area radius. The two
    // differ by the rasterization error in that radius (sub-percent, but
    // nonzero), and re-deriving a disk from it would leak a thin ring of
    // true background pixels into every downstream mean/deviation/threshold
    // computation -- exactly the kind of boundary contamination a real
    // inspection pipeline cannot afford either.
    region.mask.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    double sum_intensity = 0.0;
    std::int64_t mask_count = 0;
    for (std::size_t i = 0; i < labelled.labels.size(); ++i) {
        if (labelled.labels[i] != largest->label) continue;
        region.mask[i] = 1;
        sum_intensity += static_cast<double>(img.data()[i]);
        ++mask_count;
    }
    region.mean_background_level =
        (mask_count > 0) ? sum_intensity / static_cast<double>(mask_count) : 0.0;
    return region;
}

// ---------------------------------------------------------------------------
// Threshold
// ---------------------------------------------------------------------------

std::vector<double> compute_deviation(const Image& img, const WaferRegion& region) {
    std::vector<double> deviation(region.mask.size(), 0.0);
    for (std::size_t i = 0; i < region.mask.size(); ++i) {
        if (region.mask[i] == 0) continue;
        deviation[i] = static_cast<double>(img.data()[i]) - region.mean_background_level;
    }
    return deviation;
}

std::vector<std::uint8_t> threshold_defects(const std::vector<double>& deviation,
                                            const WaferRegion& region, double sigma_multiple) {
    double sum_sq = 0.0;
    std::int64_t count = 0;
    for (std::size_t i = 0; i < region.mask.size(); ++i) {
        if (region.mask[i] == 0) continue;
        sum_sq += deviation[i] * deviation[i];
        ++count;
    }
    const double stddev = (count > 0) ? std::sqrt(sum_sq / static_cast<double>(count)) : 0.0;
    const double limit =
        sigma_multiple *
        std::max(stddev,
                 1.0);  // a 1-level floor avoids a near-zero-noise image flagging everything

    std::vector<std::uint8_t> out(region.mask.size(), 0);
    for (std::size_t i = 0; i < region.mask.size(); ++i) {
        if (region.mask[i] == 0) continue;
        out[i] = (std::fabs(deviation[i]) > limit) ? 1 : 0;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Morphology
// ---------------------------------------------------------------------------

std::vector<std::uint8_t> erode(const std::vector<std::uint8_t>& mask, int width, int height) {
    std::vector<std::uint8_t> out(mask.size(), 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (mask[idx(x, y, width)] == 0) continue;
            bool all_set = true;
            for (int n = 0; n < 8; ++n) {
                const int nx = x + kNeighborDx[n];
                const int ny = y + kNeighborDy[n];
                if (nx < 0 || ny < 0 || nx >= width || ny >= height ||
                    mask[idx(nx, ny, width)] == 0) {
                    all_set = false;
                    break;
                }
            }
            out[idx(x, y, width)] = all_set ? 1 : 0;
        }
    }
    return out;
}

std::vector<std::uint8_t> dilate(const std::vector<std::uint8_t>& mask, int width, int height) {
    std::vector<std::uint8_t> out(mask.size(), 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (mask[idx(x, y, width)] != 0) {
                out[idx(x, y, width)] = 1;
                continue;
            }
            bool any_set = false;
            for (int n = 0; n < 8; ++n) {
                const int nx = x + kNeighborDx[n];
                const int ny = y + kNeighborDy[n];
                if (nx >= 0 && ny >= 0 && nx < width && ny < height &&
                    mask[idx(nx, ny, width)] != 0) {
                    any_set = true;
                    break;
                }
            }
            out[idx(x, y, width)] = any_set ? 1 : 0;
        }
    }
    return out;
}

std::vector<std::uint8_t> morphological_open(const std::vector<std::uint8_t>& mask, int width,
                                             int height) {
    return dilate(erode(mask, width, height), width, height);
}

// ---------------------------------------------------------------------------
// Connected-component labelling: two-pass union-find, 8-connectivity.
// ---------------------------------------------------------------------------

namespace {

int uf_find(std::vector<int>& parent, int x) {
    while (parent[static_cast<std::size_t>(x)] != x) {
        x = parent[static_cast<std::size_t>(x)];
    }
    return x;
}

void uf_union(std::vector<int>& parent, int a, int b) {
    a = uf_find(parent, a);
    b = uf_find(parent, b);
    if (a != b) parent[static_cast<std::size_t>(std::max(a, b))] = std::min(a, b);
}

}  // namespace

LabelResult label_connected_components(const std::vector<std::uint8_t>& mask, int width, int height,
                                       const Image& intensity_img) {
    LabelResult result;
    result.labels.assign(mask.size(), 0);

    // Provisional labels, one union-find slot per provisional label
    // (slot 0 unused so "0" can keep meaning "background").
    std::vector<int> provisional(mask.size(), 0);
    std::vector<int> parent;
    parent.push_back(0);
    int next_label = 1;

    // Pass 1: for each foreground pixel, look at the already-visited
    // 8-neighbors in raster order (up-left, up, up-right, left cover every
    // previously-visited neighbor of an 8-connected pixel). Reuse the
    // smallest neighboring label and union the rest into it; if none of
    // those neighbors are foreground, mint a new label.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (mask[idx(x, y, width)] == 0) continue;
            int found = 0;
            const int checks[4][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}};
            for (const auto& d : checks) {
                const int nx = x + d[0];
                const int ny = y + d[1];
                if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
                const int nl = provisional[idx(nx, ny, width)];
                if (nl == 0) continue;
                if (found == 0 || nl < found) {
                    if (found != 0) uf_union(parent, found, nl);
                    found = std::min(found == 0 ? nl : found, nl);
                } else {
                    uf_union(parent, found, nl);
                }
            }
            if (found == 0) {
                found = next_label++;
                parent.push_back(found);
            }
            provisional[idx(x, y, width)] = found;
        }
    }

    // Pass 2: resolve to union-find roots, then compact roots to a dense
    // 1..K labelling while accumulating each blob's statistics in the same
    // sweep.
    std::vector<int> root_to_dense(parent.size(), 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int p = provisional[idx(x, y, width)];
            if (p == 0) continue;
            const int root = uf_find(parent, p);
            int dense = root_to_dense[static_cast<std::size_t>(root)];
            if (dense == 0) {
                dense = static_cast<int>(result.blobs.size()) + 1;
                root_to_dense[static_cast<std::size_t>(root)] = dense;
                Blob b;
                b.label = dense;
                b.min_x = b.max_x = x;
                b.min_y = b.max_y = y;
                result.blobs.push_back(b);
            }
            Blob& b = result.blobs[static_cast<std::size_t>(dense - 1)];
            const double fx = static_cast<double>(x);
            const double fy = static_cast<double>(y);
            const double intensity = static_cast<double>(intensity_img.at(x, y));
            b.area_px += 1;
            b.sum_x += fx;
            b.sum_y += fy;
            b.sum_xx += fx * fx;
            b.sum_yy += fy * fy;
            b.sum_xy += fx * fy;
            b.sum_intensity += intensity;
            b.min_x = std::min(b.min_x, x);
            b.max_x = std::max(b.max_x, x);
            b.min_y = std::min(b.min_y, y);
            b.max_y = std::max(b.max_y, y);
            result.labels[idx(x, y, width)] = dense;
        }
    }

    return result;
}

// ---------------------------------------------------------------------------
// Classification
// ---------------------------------------------------------------------------

ClassifierConfig ClassifierConfig::from_config(const fabsim::Config& cfg) {
    ClassifierConfig c;
    c.min_area_px = static_cast<int>(cfg.integer("classifier.min_area_px", c.min_area_px));
    c.scratch_elongation_threshold =
        cfg.number("classifier.scratch_elongation_threshold", c.scratch_elongation_threshold);
    c.particle_max_area_px =
        static_cast<int>(cfg.integer("classifier.particle_max_area_px", c.particle_max_area_px));
    c.missing_region_intensity_threshold = cfg.number(
        "classifier.missing_region_intensity_threshold", c.missing_region_intensity_threshold);
    c.surface_irregularity_intensity_threshold =
        cfg.number("classifier.surface_irregularity_intensity_threshold",
                   c.surface_irregularity_intensity_threshold);
    if (c.min_area_px < 1) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): classifier.min_area_px must be >= 1");
    }
    if (c.scratch_elongation_threshold <= 1.0) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): classifier.scratch_elongation_threshold must be > 1");
    }
    return c;
}

namespace {

// sqrt(major/minor eigenvalue) of the blob's covariance matrix. A floor on
// the minor eigenvalue keeps a one-pixel-wide line finite rather than an
// arbitrarily large number driven by discretization noise.
double elongation_of(const Blob& b) {
    const double area = static_cast<double>(b.area_px);
    const double cx = b.centroid_x();
    const double cy = b.centroid_y();
    const double mu_xx = b.sum_xx / area - cx * cx;
    const double mu_yy = b.sum_yy / area - cy * cy;
    const double mu_xy = b.sum_xy / area - cx * cy;

    const double trace = mu_xx + mu_yy;
    const double diff = (mu_xx - mu_yy) / 2.0;
    const double disc = std::sqrt(std::max(0.0, diff * diff + mu_xy * mu_xy));
    double lambda_max = trace / 2.0 + disc;
    double lambda_min = trace / 2.0 - disc;
    lambda_max = std::max(lambda_max, 1.0 / 12.0);  // variance of a single pixel's own extent
    lambda_min = std::max(lambda_min, 1.0 / 12.0);
    return std::sqrt(lambda_max / lambda_min);
}

}  // namespace

std::vector<Defect> classify_blobs(const std::vector<Blob>& blobs, double background_level,
                                   const ClassifierConfig& cfg) {
    std::vector<Defect> out;
    int next_id = 0;
    for (const Blob& b : blobs) {
        if (b.area_px < cfg.min_area_px) continue;

        Defect d;
        d.defect_id = next_id++;
        d.centroid_x = b.centroid_x();
        d.centroid_y = b.centroid_y();
        d.bbox_x = b.min_x;
        d.bbox_y = b.min_y;
        d.bbox_w = b.max_x - b.min_x + 1;
        d.bbox_h = b.max_y - b.min_y + 1;
        d.area_px = b.area_px;
        d.elongation = elongation_of(b);
        d.mean_intensity = b.mean_intensity();

        const double intensity_dev = d.mean_intensity - background_level;

        if (d.elongation >= cfg.scratch_elongation_threshold) {
            d.klass = "scratch";
            d.confidence =
                std::clamp(d.elongation / cfg.scratch_elongation_threshold - 1.0, 0.0, 1.0);
        } else if (intensity_dev <= cfg.missing_region_intensity_threshold) {
            d.klass = "missing_region";
            d.confidence =
                std::clamp(intensity_dev / cfg.missing_region_intensity_threshold - 1.0, 0.0, 1.0);
        } else if (intensity_dev >= cfg.surface_irregularity_intensity_threshold &&
                   d.area_px > cfg.particle_max_area_px) {
            d.klass = "surface_irregularity";
            d.confidence = std::clamp(
                intensity_dev / cfg.surface_irregularity_intensity_threshold - 1.0, 0.0, 1.0);
        } else if (d.area_px <= cfg.particle_max_area_px) {
            d.klass = "particle";
            d.confidence = std::clamp(1.0 - static_cast<double>(d.area_px) /
                                                static_cast<double>(cfg.particle_max_area_px),
                                      0.1, 1.0);
        } else {
            d.klass = "unclassified";
            d.confidence = 0.1;
        }
        out.push_back(d);
    }
    return out;
}

int radial_zone_for(double normalized_radius, std::size_t zone_count) {
    const double r = std::clamp(normalized_radius, 0.0, 1.0);
    const double n = static_cast<double>(zone_count);
    int zone = static_cast<int>(std::floor(r * r * n));
    zone = std::clamp(zone, 0, static_cast<int>(zone_count) - 1);
    return zone;
}

void assign_radial_zones(std::vector<Defect>& defects, const WaferRegion& region,
                         std::size_t zone_count) {
    for (Defect& d : defects) {
        const double dx = d.centroid_x - region.center_x;
        const double dy = d.centroid_y - region.center_y;
        const double normalized = std::sqrt(dx * dx + dy * dy) / std::max(region.radius_px, 1.0);
        d.radial_zone = radial_zone_for(normalized, zone_count);
    }
}

std::string disposition_for(const std::vector<Defect>& defects, int reject_defect_count,
                            int reject_area_px) {
    if (defects.empty()) return "pass";
    int total_area = 0;
    for (const Defect& d : defects)
        total_area += d.area_px;
    if (static_cast<int>(defects.size()) >= reject_defect_count || total_area >= reject_area_px)
        return "reject";
    return "review";
}

// ---------------------------------------------------------------------------
// Orchestration
// ---------------------------------------------------------------------------

PipelineConfig PipelineConfig::from_config(const fabsim::Config& cfg) {
    PipelineConfig c;
    c.threshold_sigma = cfg.number("pipeline.threshold_sigma", c.threshold_sigma);
    c.classifier = ClassifierConfig::from_config(cfg);
    c.radial_zones = static_cast<std::size_t>(
        cfg.integer("pipeline.radial_zones", static_cast<std::int64_t>(c.radial_zones)));
    c.reject_defect_count =
        static_cast<int>(cfg.integer("pipeline.reject_defect_count", c.reject_defect_count));
    c.reject_area_px = static_cast<int>(cfg.integer("pipeline.reject_area_px", c.reject_area_px));
    c.backend = cfg.string("pipeline.backend", c.backend);
    if (c.threshold_sigma <= 0.0) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): pipeline.threshold_sigma must be positive");
    }
    if (c.radial_zones < 1) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): pipeline.radial_zones must be >= 1");
    }
    return c;
}

InspectionOutcome run_pipeline(const Image& img, const PipelineConfig& cfg) {
    using clock = std::chrono::steady_clock;
    auto stage = [](clock::time_point start) {
        return std::chrono::duration<double, std::milli>(clock::now() - start).count();
    };

    InspectionOutcome out;

    auto t0 = clock::now();
    out.region = segment_wafer(img);
    out.timing_ms["segment"] = stage(t0);

    auto t1 = clock::now();
    const std::vector<double> deviation = compute_deviation(img, out.region);
    out.timing_ms["deviation"] = stage(t1);

    auto t2 = clock::now();
    std::vector<std::uint8_t> defect_mask =
        threshold_defects(deviation, out.region, cfg.threshold_sigma);
    out.timing_ms["threshold"] = stage(t2);

    auto t3 = clock::now();
    defect_mask = morphological_open(defect_mask, img.width(), img.height());
    out.timing_ms["morphology"] = stage(t3);

    auto t4 = clock::now();
    const LabelResult labelled =
        label_connected_components(defect_mask, img.width(), img.height(), img);
    out.timing_ms["label"] = stage(t4);

    auto t5 = clock::now();
    out.defects = classify_blobs(labelled.blobs, out.region.mean_background_level, cfg.classifier);
    assign_radial_zones(out.defects, out.region, cfg.radial_zones);
    out.timing_ms["classify"] = stage(t5);

    out.disposition = disposition_for(out.defects, cfg.reject_defect_count, cfg.reject_area_px);
    return out;
}

}  // namespace wafervision
