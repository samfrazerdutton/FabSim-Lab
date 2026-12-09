// fabsim_unified_demo -- Phase 6: one process, one event bus, one run.
//
// Two simulated facilities (FabTwin ClusterTool + WaferVision inspection,
// each with its own multi-chamber tool) and one FabControl-driven
// qualification chamber all publish onto a single shared EventBus, writing
// one combined NDJSON log and one combined fault-ground-truth manifest.
//
// This is the "single command" half of Phase 6's unified pipeline.
// FabPredict and FabCrypt are deliberately NOT linked into this binary --
// they run as separate subsequent steps against the one log this writes,
// the same cross-language boundary every earlier phase has kept (FabPredict
// is Python; FabCrypt depends on OpenFHE, optionally present). See
// scripts/integrated_demo.sh for the actual single command a reviewer runs.
//
//   build/bin/fabsim_unified_demo --config projects/fabtwin/config/faults_demo.json
//       --out runs/integrated/events.ndjson --manifest runs/integrated/manifest.json
//
// EDUCATIONAL SIMULATOR. See projects/fabtwin, projects/fabcontrol and
// projects/wafervision for what each piece does and does not model.

#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "fabcontrol/controller.hpp"
#include "fabsim/config.hpp"
#include "fabsim/event_bus.hpp"
#include "fabsim/logging.hpp"
#include "fabtwin/faults.hpp"
#include "fabtwin/tool.hpp"
#include "wafervision/inspector.hpp"

namespace {

void print_usage() {
    std::fputs(
        "fabsim_unified_demo -- Phase 6: one process, one event bus, one run\n"
        "\n"
        "Usage:\n"
        "  fabsim_unified_demo --config <fabtwin_config.json> [options]\n"
        "\n"
        "Options:\n"
        "  --config <file>     FabTwin tool configuration, used as the basis for\n"
        "                      both simulated facilities (each overrides\n"
        "                      facility_id, run.seed and lot.id; see the source)\n"
        "  --out <file>        one combined NDJSON event log for every facility\n"
        "                      plus the FabControl scenario\n"
        "  --manifest <file>   one combined JSON manifest: per-facility run\n"
        "                      summaries and fault ground truth\n"
        "  --log-level <lvl>   trace|debug|info|warn|error|off (default: info)\n"
        "  --help              this message\n",
        stdout);
}

bool write_text_file(const std::string& path, const std::string& text) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const std::size_t written = std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    return written == text.size();
}

struct FacilityResult {
    std::string facility_id;
    fabtwin::RunSummary summary;
    std::int64_t wafers_inspected = 0;
};

// Runs one simulated facility (a full multi-chamber ClusterTool lot, with
// WaferVision inspecting every wafer) on the shared bus. `base_path` is
// loaded fresh for each facility so the three calls cannot accidentally
// share mutated state.
FacilityResult run_facility(const std::string& base_path, fabsim::EventBus& bus,
                            const std::string& facility_id, std::uint64_t seed,
                            const std::string& lot_id, std::int64_t lot_size) {
    fabsim::Config cfg = fabsim::Config::from_file(base_path);
    cfg.apply_override("facility_id=" + facility_id);
    cfg.apply_override("run.seed=" + std::to_string(seed));
    cfg.apply_override("lot.id=" + lot_id);
    cfg.apply_override("lot.size=" + std::to_string(lot_size));

    const fabtwin::ToolConfig tool_cfg = fabtwin::ToolConfig::from_config(cfg);
    fabtwin::FaultInjector faults = fabtwin::FaultInjector::from_config(cfg);

    fabtwin::ClusterTool tool(tool_cfg, bus);
    tool.set_faults(faults);

    wafervision::InspectorConfig wv_cfg;
    fabsim::Publisher wv_publisher(bus, "wafervision", tool_cfg.facility_id, tool_cfg.seed);
    wafervision::Inspector inspector(wv_cfg, wv_publisher, tool_cfg.seed);

    std::int64_t wafers_seen = 0;
    tool.set_inspection_hook([&](const fabtwin::Wafer& w) {
        inspector.inspect(w.wafer_id, w.lot_id, w.outcome.zone_thickness_nm, w.outcome.within_spec,
                          w.stage_entered_s);
        ++wafers_seen;
    });

    FacilityResult result;
    result.facility_id = tool_cfg.facility_id;
    result.summary = tool.run();
    inspector.flush_statistics(tool.sim_time_s(), tool_cfg.lot_id);
    result.wafers_inspected = wafers_seen;
    return result;
}

struct ControlScenarioResult {
    std::int64_t commands_accepted = 0;
    std::int64_t commands_rejected = 0;
    bool completed = false;
};

// A real, trimmed FabControl scenario against its own qualification chamber
// -- a separate piece of equipment from either facility's own process
// chambers, publishing onto the SAME shared bus. This is what makes
// "FabControl coordinates" in the roadmap a demonstrated fact rather than a
// claim: a genuine interlocked refusal, a genuine accepted initialization,
// and a genuine accepted, completed recipe, all in the one combined log.
// The full fault/recovery/emergency-stop story is fabcontrol_demo's own and
// is not repeated here.
ControlScenarioResult run_control_scenario(fabsim::EventBus& bus, const std::string& facility_id,
                                           std::uint64_t seed) {
    fabsim::Rng rng(seed);
    fabtwin::ChamberConfig chamber_cfg;
    chamber_cfg.equipment_id = "QUAL-01";
    fabtwin::Chamber chamber(chamber_cfg, rng);

    fabcontrol::ControllerConfig ctrl_cfg;
    ctrl_cfg.facility_id = facility_id;
    ctrl_cfg.equipment_id = "QUAL-01";
    ctrl_cfg.initialization_s = 3.0;

    fabcontrol::EquipmentController controller(ctrl_cfg, chamber, bus, seed);
    fabtwin::FaultInjector no_faults;

    fabtwin::Recipe recipe;
    recipe.id = "qualification_etch";
    recipe.target_thickness_nm = 100.0;
    recipe.spec_thickness_tolerance_pct = 20.0;
    recipe.spec_nonuniformity_pct = 5.0;
    fabtwin::RecipeStep step;
    step.name = "main_etch";
    step.duration_s = 12.0;
    step.max_stabilize_s = 30.0;
    recipe.steps.push_back(step);

    double t = 0.0;
    auto advance = [&](double seconds) {
        const int steps = static_cast<int>(seconds / 0.05);
        for (int i = 0; i < steps; ++i) {
            controller.step(0.05, t, no_faults);
            t += 0.05;
        }
    };
    auto advance_until = [&](fabsim::EquipmentState target, double budget_s) {
        const int steps = static_cast<int>(budget_s / 0.05);
        for (int i = 0; i < steps; ++i) {
            if (controller.state() == target) return true;
            controller.step(0.05, t, no_faults);
            t += 0.05;
        }
        return controller.state() == target;
    };

    ControlScenarioResult result;
    auto tally = [&](const fabcontrol::CommandResult& r) {
        if (r.accepted())
            ++result.commands_accepted;
        else
            ++result.commands_rejected;
    };

    // Accepted: initialize, pump down, settle, reach READY.
    tally(controller.submit(fabcontrol::Trigger::CmdInitialize, t));
    if (!advance_until(fabsim::EquipmentState::Ready, 600.0)) return result;

    // Refused: no wafer is physically present yet (the WaferPresent
    // interlock), an ordinary auditable refusal rather than a caller-bug
    // exception -- submit_start() only throws on a *mismatched* wafer id,
    // not an absent one.
    tally(controller.submit_start(recipe, "QUAL-WFR-01", t));

    // Accepted: a transfer robot loads the wafer (READY permits it), then
    // start and run the recipe to completion.
    controller.load_wafer("QUAL-WFR-01");
    tally(controller.submit_start(recipe, "QUAL-WFR-01", t));
    advance(step.duration_s + step.max_stabilize_s + 5.0);
    result.completed = chamber.outcome().completed;

    controller.unload_wafer();
    return result;
}

}  // namespace

int main(int argc, char** argv) {
    std::string config_path;
    std::string out_path;
    std::string manifest_path;

    try {
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--help" || a == "-h") {
                print_usage();
                return 0;
            } else if (a == "--config") {
                if (i + 1 >= argc) throw std::runtime_error("--config needs a path");
                config_path = argv[++i];
            } else if (a == "--out") {
                if (i + 1 >= argc) throw std::runtime_error("--out needs a path");
                out_path = argv[++i];
            } else if (a == "--manifest") {
                if (i + 1 >= argc) throw std::runtime_error("--manifest needs a path");
                manifest_path = argv[++i];
            } else if (a == "--log-level") {
                if (i + 1 >= argc) throw std::runtime_error("--log-level needs a value");
                fabsim::set_log_level(fabsim::log_level_from_string(argv[++i]));
            } else {
                std::fprintf(stderr, "fabsim_unified_demo: unknown argument '%s'\n", a.c_str());
                print_usage();
                return 2;
            }
        }

        if (config_path.empty()) {
            std::fputs("fabsim_unified_demo: --config is required\n\n", stderr);
            print_usage();
            return 2;
        }

        fabsim::EventBus bus;
        std::shared_ptr<fabsim::NdjsonFileSink> file_sink;
        if (!out_path.empty()) {
            file_sink = std::make_shared<fabsim::NdjsonFileSink>(out_path);
            bus.add_sink(file_sink);
        }

        // A short lot keeps the combined run (two facilities plus the control
        // scenario, all in one process) fast enough to run on every build,
        // the same choice tests/test_schema_conformance.py already makes
        // (lot.size=4) for the same reason.
        const FacilityResult fab_a =
            run_facility(config_path, bus, "FAB-A", 20261209, "LOT-UNIFIED-A", 6);
        const FacilityResult fab_b =
            run_facility(config_path, bus, "FAB-B", 20261210, "LOT-UNIFIED-B", 6);
        const ControlScenarioResult control = run_control_scenario(bus, "FAB-A", 20261211);

        std::printf("FabSim-Lab unified pipeline (Phase 6)\n");
        for (const FacilityResult* r : {&fab_a, &fab_b}) {
            std::printf("  %-6s wafers completed=%lld inspected=%lld sim_time=%.1fs\n",
                        r->facility_id.c_str(), static_cast<long long>(r->summary.wafers_completed),
                        static_cast<long long>(r->wafers_inspected), r->summary.sim_time_s);
        }
        std::printf(
            "  FabControl qualification scenario: accepted=%lld refused=%lld completed=%s\n",
            static_cast<long long>(control.commands_accepted),
            static_cast<long long>(control.commands_rejected),
            control.completed ? "true" : "false");
        std::printf("  total events published ..... %lld\n",
                    static_cast<long long>(bus.published()));
        if (file_sink) {
            std::printf("  event log ................... %s (%lld events)\n", out_path.c_str(),
                        static_cast<long long>(file_sink->events_written()));
        }

        if (!manifest_path.empty()) {
            fabsim::Json manifest = fabsim::Json::object();
            manifest["schema_version"] = fabsim::kSchemaVersion;
            manifest["generated_utc"] = fabsim::utc_timestamp_now();
            manifest["config_origin"] = config_path;
            if (!out_path.empty()) manifest["event_log"] = out_path;
            fabsim::Json facilities = fabsim::Json::array();
            for (const FacilityResult* r : {&fab_a, &fab_b}) {
                fabsim::Json f = fabsim::Json::object();
                f["facility_id"] = r->facility_id;
                f["summary"] = r->summary.to_json();
                facilities.push_back(f);
            }
            manifest["facilities"] = facilities;
            fabsim::Json ctrl = fabsim::Json::object();
            ctrl["commands_accepted"] = control.commands_accepted;
            ctrl["commands_rejected"] = control.commands_rejected;
            ctrl["recipe_completed"] = control.completed;
            manifest["fabcontrol_qualification_scenario"] = ctrl;
            if (!write_text_file(manifest_path, manifest.dump(2) + "\n")) {
                std::fprintf(stderr, "fabsim_unified_demo: failed to write manifest '%s'\n",
                             manifest_path.c_str());
                return 1;
            }
            std::printf("  manifest .................... %s\n", manifest_path.c_str());
        }

        if (fab_a.wafers_inspected == 0 || fab_b.wafers_inspected == 0) {
            std::fputs("fabsim_unified_demo: a facility's inspection hook never fired\n", stderr);
            return 1;
        }
        if (!control.completed) {
            std::fputs(
                "fabsim_unified_demo: the FabControl qualification scenario did not complete\n",
                stderr);
            return 1;
        }
        return 0;

    } catch (const std::exception& e) {
        std::fprintf(stderr, "fabsim_unified_demo: %s\n", e.what());
        return 1;
    }
}
