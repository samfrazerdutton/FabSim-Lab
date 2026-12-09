#include "wafervision/generator.hpp"

#include <algorithm>
#include <cmath>

#include "fabsim/config.hpp"

namespace wafervision {

namespace {

std::uint8_t clamp_u8(double v) {
    return static_cast<std::uint8_t>(std::clamp(v, 0.0, 255.0));
}

// Knuth's algorithm: the number of events of a Poisson process with mean
// lambda in one unit interval. Built on Rng::uniform() because fabsim::Rng
// does not carry a dedicated Poisson distribution and this project's
// determinism rule (ADR: hand-written distributions, not the standard
// library's, because libstdc++/libc++/MSVC genuinely differ) means adding
// one would belong in shared/, not duplicated here for one caller.
int sample_poisson(fabsim::Rng& rng, double lambda) {
    if (lambda <= 0.0) return 0;
    const double l = std::exp(-lambda);
    double p = 1.0;
    int k = 0;
    do {
        ++k;
        p *= rng.uniform();
    } while (p > l);
    return k - 1;
}

}  // namespace

GeneratorConfig GeneratorConfig::from_config(const fabsim::Config& cfg) {
    GeneratorConfig c;
    c.canvas_size = static_cast<int>(cfg.integer("generator.canvas_size", c.canvas_size));
    c.wafer_radius_px = cfg.number("generator.wafer_radius_px", c.wafer_radius_px);
    c.background_level =
        static_cast<std::uint8_t>(cfg.integer("generator.background_level", c.background_level));
    c.background_noise_stddev =
        cfg.number("generator.background_noise_stddev", c.background_noise_stddev);
    c.outside_wafer_level = static_cast<std::uint8_t>(
        cfg.integer("generator.outside_wafer_level", c.outside_wafer_level));
    c.baseline_particle_rate_per_wafer = cfg.number("generator.baseline_particle_rate_per_wafer",
                                                    c.baseline_particle_rate_per_wafer);
    c.process_defect_pressure =
        cfg.number("generator.process_defect_pressure", c.process_defect_pressure);

    if (c.canvas_size < 32 || c.canvas_size > 4096) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): generator.canvas_size must be 32..4096");
    }
    if (c.wafer_radius_px <= 0.0 || c.wafer_radius_px * 2.0 > static_cast<double>(c.canvas_size)) {
        throw fabsim::ConfigError(
            "config (" + cfg.origin() +
            "): generator.wafer_radius_px must be positive and fit inside the canvas");
    }
    return c;
}

GeneratedWafer Generator::blank_canvas(fabsim::Rng& rng) const {
    GeneratedWafer w;
    w.image = Image(cfg_.canvas_size, cfg_.canvas_size, cfg_.outside_wafer_level);
    w.center_x = static_cast<double>(cfg_.canvas_size) / 2.0;
    w.center_y = static_cast<double>(cfg_.canvas_size) / 2.0;
    w.wafer_radius_px = cfg_.wafer_radius_px;

    for (int y = 0; y < cfg_.canvas_size; ++y) {
        for (int x = 0; x < cfg_.canvas_size; ++x) {
            const double dx = static_cast<double>(x) + 0.5 - w.center_x;
            const double dy = static_cast<double>(y) + 0.5 - w.center_y;
            if (std::sqrt(dx * dx + dy * dy) <= w.wafer_radius_px) {
                const double noise = rng.normal(0.0, cfg_.background_noise_stddev);
                w.image.at(x, y) = clamp_u8(static_cast<double>(cfg_.background_level) + noise);
            }
        }
    }
    return w;
}

void Generator::place_one_defect(GeneratedWafer& w, double radius_px, int zone,
                                 fabsim::Rng& rng) const {
    const double angle = rng.uniform(0.0, 2.0 * 3.14159265358979323846);
    const double cx = w.center_x + radius_px * std::cos(angle);
    const double cy = w.center_y + radius_px * std::sin(angle);

    // Four classes with distinct, deliberately different visual signatures so
    // the classifier (area, elongation, mean-intensity deviation) has a real
    // discriminating signal rather than one blob shape relabelled four ways.
    const double pick = rng.uniform();
    GroundTruthDefect gt;
    gt.zone = zone;
    gt.center_x = cx;
    gt.center_y = cy;

    if (pick < 0.3) {
        // particle: small, bright, roughly circular
        const double r = rng.uniform(2.0, 5.0);
        gt.klass = "particle";
        gt.size_px = r;
        for (int dy = -8; dy <= 8; ++dy) {
            for (int dx = -8; dx <= 8; ++dx) {
                if (std::sqrt(static_cast<double>(dx * dx + dy * dy)) > r) continue;
                const int x = static_cast<int>(std::lround(cx)) + dx;
                const int y = static_cast<int>(std::lround(cy)) + dy;
                if (w.image.in_bounds(x, y)) {
                    w.image.at(x, y) = clamp_u8(static_cast<double>(cfg_.background_level) + 60.0);
                }
            }
        }
    } else if (pick < 0.55) {
        // scratch: a thin elongated line -- the one shape with high elongation
        const double length = rng.uniform(20.0, 55.0);
        constexpr int kHalfWidthPx = 1;  // a 3-pixel-wide line
        gt.klass = "scratch";
        gt.size_px = length;
        const double dirx = std::cos(
            angle + 1.5707963267948966);  // perpendicular to radius, like a handling scratch
        const double diry = std::sin(angle + 1.5707963267948966);
        const int steps = static_cast<int>(length);
        for (int s = -steps / 2; s <= steps / 2; ++s) {
            const double px = cx + dirx * static_cast<double>(s);
            const double py = cy + diry * static_cast<double>(s);
            for (int wi = -kHalfWidthPx; wi <= kHalfWidthPx; ++wi) {
                const double wofs = static_cast<double>(wi);
                const int x = static_cast<int>(std::lround(px - diry * wofs));
                const int y = static_cast<int>(std::lround(py + dirx * wofs));
                if (w.image.in_bounds(x, y)) {
                    w.image.at(x, y) = clamp_u8(static_cast<double>(cfg_.background_level) - 70.0);
                }
            }
        }
    } else if (pick < 0.8) {
        // surface_irregularity: a diffuse, moderate-contrast blob
        const double r = rng.uniform(6.0, 14.0);
        gt.klass = "surface_irregularity";
        gt.size_px = r;
        const int ir = static_cast<int>(r) + 1;
        for (int dy = -ir; dy <= ir; ++dy) {
            for (int dx = -ir; dx <= ir; ++dx) {
                if (std::sqrt(static_cast<double>(dx * dx + dy * dy)) > r) continue;
                const int x = static_cast<int>(std::lround(cx)) + dx;
                const int y = static_cast<int>(std::lround(cy)) + dy;
                if (w.image.in_bounds(x, y)) {
                    w.image.at(x, y) = clamp_u8(static_cast<double>(cfg_.background_level) + 25.0);
                }
            }
        }
    } else {
        // missing_region: a larger, strongly dark blob (film ablated away)
        const double r = rng.uniform(8.0, 16.0);
        gt.klass = "missing_region";
        gt.size_px = r;
        const int ir = static_cast<int>(r) + 1;
        for (int dy = -ir; dy <= ir; ++dy) {
            for (int dx = -ir; dx <= ir; ++dx) {
                if (std::sqrt(static_cast<double>(dx * dx + dy * dy)) > r) continue;
                const int x = static_cast<int>(std::lround(cx)) + dx;
                const int y = static_cast<int>(std::lround(cy)) + dy;
                if (w.image.in_bounds(x, y)) {
                    w.image.at(x, y) = clamp_u8(static_cast<double>(cfg_.background_level) - 100.0);
                }
            }
        }
    }
    w.ground_truth.push_back(gt);
}

void Generator::place_baseline_particles(GeneratedWafer& w, fabsim::Rng& rng) const {
    const int count = sample_poisson(rng, cfg_.baseline_particle_rate_per_wafer);
    for (int i = 0; i < count; ++i) {
        const double radius_px = w.wafer_radius_px * std::sqrt(rng.uniform(0.0, 0.9));
        place_one_defect(w, radius_px, -1, rng);
    }
}

GeneratedWafer Generator::generate_blank(fabsim::Rng& rng) const {
    GeneratedWafer w = blank_canvas(rng);
    place_baseline_particles(w, rng);
    return w;
}

GeneratedWafer Generator::generate_from_process(const std::vector<double>& zone_thickness_nm,
                                                bool within_spec, fabsim::Rng& rng) const {
    GeneratedWafer w = blank_canvas(rng);
    place_baseline_particles(w, rng);

    if (zone_thickness_nm.empty()) return w;

    double mean = 0.0;
    for (double v : zone_thickness_nm)
        mean += v;
    mean /= static_cast<double>(zone_thickness_nm.size());
    if (mean <= 0.0) return w;

    const std::size_t n = zone_thickness_nm.size();
    std::size_t worst_zone = 0;
    double worst_deviation = 0.0;

    for (std::size_t z = 0; z < n; ++z) {
        const double deviation = std::fabs(zone_thickness_nm[z] - mean) / mean;
        if (deviation > worst_deviation) {
            worst_deviation = deviation;
            worst_zone = z;
        }
        // Gated on process_defect_pressure > 0 so a caller can disable this
        // probabilistic path (for a deterministic test) without also
        // disabling the unconditional within_spec==false guarantee below --
        // the two are separate claims and used to be coupled by an early
        // return that skipped both together.
        if (cfg_.process_defect_pressure <= 0.0) continue;
        const double probability = std::clamp(cfg_.process_defect_pressure * deviation, 0.0, 0.9);
        if (rng.bernoulli(probability)) {
            // Equal-area annulus for zone z of n: r/R in [sqrt(z/n), sqrt((z+1)/n)].
            // Matches fabtwin::RateModel::zone_normalized_radius exactly, so
            // this zone index means the same physical annulus FabTwin computed
            // zone_thickness_nm[z] for.
            const double r_in = std::sqrt(static_cast<double>(z) / static_cast<double>(n));
            const double r_out = std::sqrt(static_cast<double>(z + 1) / static_cast<double>(n));
            const double radius_px = w.wafer_radius_px * rng.uniform(r_in, r_out);
            place_one_defect(w, radius_px, static_cast<int>(z), rng);
        }
    }

    // A recipe that finished out of spec leaves a visible defect behind in
    // its worst zone even if the per-zone roll above did not place one --
    // an excursion severe enough to fail the process is severe enough to see.
    if (!within_spec) {
        const double r_in = std::sqrt(static_cast<double>(worst_zone) / static_cast<double>(n));
        const double r_out =
            std::sqrt(static_cast<double>(worst_zone + 1) / static_cast<double>(n));
        const double radius_px = w.wafer_radius_px * rng.uniform(r_in, r_out);
        place_one_defect(w, radius_px, static_cast<int>(worst_zone), rng);
    }

    return w;
}

}  // namespace wafervision
