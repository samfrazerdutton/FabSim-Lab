#include "wafervision/inspector.hpp"

#include <algorithm>
#include <cmath>

namespace wafervision {

Inspector::Inspector(InspectorConfig cfg, fabsim::Publisher& publisher, std::uint64_t seed)
      : cfg_(std::move(cfg)), publisher_(publisher), rng_(seed) {
    radial_defect_count_.assign(cfg_.pipeline.radial_zones, 0.0);
}

void Inspector::inspect(const std::string& wafer_id, const std::string& lot_id,
                        const std::vector<double>& zone_thickness_nm, bool within_spec,
                        double sim_time_s) {
    Generator generator(cfg_.generator);
    fabsim::Rng image_rng = rng_.derive(wafer_id);
    const GeneratedWafer generated =
        generator.generate_from_process(zone_thickness_nm, within_spec, image_rng);

    const InspectionOutcome outcome = run_pipeline(generated.image, cfg_.pipeline);

    fabsim::InspectionResultPayload payload;
    payload.wafer_id = wafer_id;
    payload.lot_id = lot_id;
    payload.image.width = generated.image.width();
    payload.image.height = generated.image.height();
    payload.image.source = "synthetic_generator";
    payload.backend = cfg_.pipeline.backend;
    payload.disposition = outcome.disposition;
    for (const auto& [stage, ms] : outcome.timing_ms)
        payload.timing_ms.emplace_back(stage, ms);

    for (const Defect& d : outcome.defects) {
        fabsim::InspectionDefect fd;
        fd.defect_id = d.defect_id;
        fd.klass = d.klass;
        fd.centroid_x_px = d.centroid_x;
        fd.centroid_y_px = d.centroid_y;
        fd.bbox_x_px = d.bbox_x;
        fd.bbox_y_px = d.bbox_y;
        fd.bbox_w_px = d.bbox_w;
        fd.bbox_h_px = d.bbox_h;
        fd.area_px = d.area_px;
        fd.has_elongation = true;
        fd.elongation = d.elongation;
        fd.has_mean_intensity = true;
        fd.mean_intensity = d.mean_intensity;
        fd.confidence = d.confidence;
        fd.has_radial_zone = (d.radial_zone >= 0);
        fd.radial_zone = std::max(d.radial_zone, 0);
        payload.defects.push_back(fd);
    }

    publisher_.publish(fabsim::EventType::InspectionResult, sim_time_s, "", payload.to_json());
    accumulate(outcome);
}

void Inspector::accumulate(const InspectionOutcome& outcome) {
    ++wafers_inspected_;
    defects_total_ += static_cast<std::int64_t>(outcome.defects.size());

    if (outcome.disposition == "pass")
        ++disposition_pass_;
    else if (outcome.disposition == "review")
        ++disposition_review_;
    else
        ++disposition_reject_;

    for (const Defect& d : outcome.defects) {
        bool found = false;
        for (std::size_t i = 0; i < defects_by_class_name_.size(); ++i) {
            if (defects_by_class_name_[i] == d.klass) {
                ++defects_by_class_count_[i];
                found = true;
                break;
            }
        }
        if (!found) {
            defects_by_class_name_.push_back(d.klass);
            defects_by_class_count_.push_back(1);
        }
        if (d.radial_zone >= 0 &&
            static_cast<std::size_t>(d.radial_zone) < radial_defect_count_.size()) {
            radial_defect_count_[static_cast<std::size_t>(d.radial_zone)] += 1.0;
        }
    }
}

void Inspector::flush_statistics(double sim_time_s, const std::string& lot_id) {
    fabsim::DefectStatisticsPayload payload;
    payload.window_start_sim_time_s = window_start_s_;
    payload.window_end_sim_time_s = sim_time_s;
    payload.window_lot_id = lot_id;
    payload.wafers_inspected = wafers_inspected_;

    const double wafers = static_cast<double>(std::max<std::int64_t>(wafers_inspected_, 1));
    payload.metrics.emplace_back("defects_per_wafer", static_cast<double>(defects_total_) / wafers);
    payload.metrics.emplace_back("pass_rate", static_cast<double>(disposition_pass_) / wafers);
    payload.metrics.emplace_back("review_rate", static_cast<double>(disposition_review_) / wafers);
    payload.metrics.emplace_back("reject_rate", static_cast<double>(disposition_reject_) / wafers);

    for (std::size_t i = 0; i < defects_by_class_name_.size(); ++i) {
        payload.defects_by_class.emplace_back(defects_by_class_name_[i],
                                              defects_by_class_count_[i]);
    }

    // Equal-area zones (see radial_zone_for), so pixels per zone are equal
    // and a per-zone count is already proportional to a per-cm^2 density up
    // to one shared constant -- publish the normalized density directly so
    // the units documented on the schema (defects per cm^2) stay meaningful
    // without this synthetic pipeline claiming a real physical wafer area.
    const double wafer_area_cm2 =
        3.14159265358979323846 * (cfg_.generator.wafer_radius_px * cfg_.generator.wafer_radius_px) /
        (10000.0);  // placeholder px-to-cm^2 scale; see projects/wafervision/README.md
    const double zone_area_cm2 =
        wafer_area_cm2 / static_cast<double>(std::max<std::size_t>(radial_defect_count_.size(), 1));
    for (double count : radial_defect_count_) {
        payload.radial_density.push_back(zone_area_cm2 > 0.0 ? count / wafers / zone_area_cm2
                                                             : 0.0);
    }

    publisher_.publish(fabsim::EventType::DefectStatistics, sim_time_s, "", payload.to_json());

    window_start_s_ = sim_time_s;
    wafers_inspected_ = 0;
    defects_total_ = 0;
    defects_by_class_name_.clear();
    defects_by_class_count_.clear();
    std::fill(radial_defect_count_.begin(), radial_defect_count_.end(), 0.0);
    disposition_pass_ = disposition_review_ = disposition_reject_ = 0;
}

}  // namespace wafervision
