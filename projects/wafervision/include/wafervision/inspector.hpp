// WaferVision: ties the generator and pipeline to the shared event bus.
//
// This is the integration seam ARCHITECTURE.md describes: something upstream
// (FabTwin's ClusterTool, or a standalone demo) calls inspect() with a
// wafer's identity and its per-zone process result; Inspector generates a
// synthetic image, runs it through the pipeline, publishes an
// inspection.result event, and folds the outcome into a running window that
// flush_statistics() periodically publishes as defect.statistics.
//
// Deliberately decoupled from fabtwin:: types -- inspect() takes plain data
// (a wafer id, a lot id, a zone-thickness vector, a within-spec flag, a sim
// time), not a fabtwin::Wafer. The caller (wavervision_demo, or FabTwin's own
// inspection hook lambda) does that adaptation, so this library has no
// dependency on fabtwin_core and is testable without it.

#ifndef WAFERVISION_INSPECTOR_HPP
#define WAFERVISION_INSPECTOR_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "fabsim/event_bus.hpp"
#include "wafervision/generator.hpp"
#include "wafervision/pipeline.hpp"

namespace wafervision {

struct InspectorConfig {
    GeneratorConfig generator;
    PipelineConfig pipeline;
    // How often flush_statistics should actually publish, in simulated
    // seconds, if the caller drives it on a timer. flush_statistics() itself
    // always publishes when called -- this is advisory for callers, not
    // enforced here, matching how fabcontrol::ControllerConfig::telemetry_interval_s
    // is a caller-side cadence rather than a library-enforced one.
    double statistics_window_s = 60.0;
};

class Inspector {
public:
    Inspector(InspectorConfig cfg, fabsim::Publisher& publisher, std::uint64_t seed);

    // Generates a synthetic image driven by the wafer's per-zone process
    // result, runs the full pipeline, publishes inspection.result, and
    // accumulates the outcome into the current statistics window.
    void inspect(const std::string& wafer_id, const std::string& lot_id,
                 const std::vector<double>& zone_thickness_nm, bool within_spec, double sim_time_s);

    // Publishes defect.statistics for everything accumulated since
    // construction or the last flush, then resets the window.
    void flush_statistics(double sim_time_s, const std::string& lot_id);

    std::int64_t wafers_inspected_in_window() const { return wafers_inspected_; }

private:
    InspectorConfig cfg_;
    fabsim::Publisher& publisher_;
    fabsim::Rng rng_;

    double window_start_s_ = 0.0;
    std::int64_t wafers_inspected_ = 0;
    std::int64_t defects_total_ = 0;
    std::vector<std::int64_t> defects_by_class_count_;
    std::vector<std::string> defects_by_class_name_;
    std::vector<double> radial_defect_count_;  // indexed by radial zone, reset per window
    std::int64_t disposition_pass_ = 0, disposition_review_ = 0, disposition_reject_ = 0;

    void accumulate(const InspectionOutcome& outcome);
};

}  // namespace wafervision

#endif  // WAFERVISION_INSPECTOR_HPP
