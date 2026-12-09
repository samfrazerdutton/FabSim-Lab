// wafervision_demo -- runs a real FabTwin lot through a real ClusterTool and
// inspects every wafer as it reaches inspection_queued, through the same
// InspectionHook seam ARCHITECTURE.md documents as the FabTwin -> WaferVision
// integration point.
//
//   wafervision_demo --config projects/fabtwin/config/two_chamber_etch.json
//                     --out runs/wafervision_demo.ndjson
//
// This is the thing that proves the seam is real rather than merely declared:
// the hook receives an actual fabtwin::Wafer coming out of an actual recipe
// run (with real per-zone thickness data, including from any injected
// faults), not a value the demo invented for itself.

#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "fabsim/config.hpp"
#include "fabsim/event_bus.hpp"
#include "fabsim/logging.hpp"
#include "fabtwin/faults.hpp"
#include "fabtwin/tool.hpp"
#include "wafervision/inspector.hpp"

namespace {

void print_usage() {
    std::fputs(
        "wafervision_demo -- WaferVision inspecting a real FabTwin lot\n"
        "\n"
        "Usage:\n"
        "  wafervision_demo --config <fabtwin_config.json> [options]\n"
        "\n"
        "Options:\n"
        "  --config <file>     FabTwin tool configuration (required)\n"
        "  --set <path=value>  override a config value, repeatable\n"
        "  --out <file>        NDJSON event log to write (FabTwin and WaferVision\n"
        "                      events interleaved on one bus, like the real\n"
        "                      integration)\n"
        "  --log-level <lvl>   trace|debug|info|warn|error|off (default: info)\n"
        "  --help              this message\n",
        stdout);
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> rest;
    std::string out_path;

    try {
        fabsim::Config cfg = fabsim::Config::from_args(argc, argv, rest);

        for (std::size_t i = 0; i < rest.size(); ++i) {
            const std::string& a = rest[i];
            if (a == "--help" || a == "-h") {
                print_usage();
                return 0;
            } else if (a == "--out") {
                if (i + 1 >= rest.size()) throw std::runtime_error("--out needs a path");
                out_path = rest[++i];
            } else if (a == "--log-level") {
                if (i + 1 >= rest.size()) throw std::runtime_error("--log-level needs a value");
                fabsim::set_log_level(fabsim::log_level_from_string(rest[++i]));
            } else {
                std::fprintf(stderr, "wafervision_demo: unknown argument '%s'\n", a.c_str());
                print_usage();
                return 2;
            }
        }

        if (cfg.origin() == "<defaults>") {
            std::fputs("wafervision_demo: --config is required\n\n", stderr);
            print_usage();
            return 2;
        }

        const fabtwin::ToolConfig tool_cfg = fabtwin::ToolConfig::from_config(cfg);
        fabtwin::FaultInjector faults = fabtwin::FaultInjector::from_config(cfg);

        fabsim::EventBus bus;
        std::shared_ptr<fabsim::NdjsonFileSink> file_sink;
        if (!out_path.empty()) {
            file_sink = std::make_shared<fabsim::NdjsonFileSink>(out_path);
            bus.add_sink(file_sink);
        }

        fabtwin::ClusterTool tool(tool_cfg, bus);
        tool.set_faults(faults);

        wafervision::InspectorConfig wv_cfg;
        fabsim::Publisher wv_publisher(bus, "wafervision", tool_cfg.facility_id, tool_cfg.seed);
        wafervision::Inspector inspector(wv_cfg, wv_publisher, tool_cfg.seed);

        std::int64_t wafers_seen = 0;
        tool.set_inspection_hook([&](const fabtwin::Wafer& w) {
            inspector.inspect(w.wafer_id, w.lot_id, w.outcome.zone_thickness_nm,
                              w.outcome.within_spec, w.stage_entered_s);
            ++wafers_seen;
        });

        const fabtwin::RunSummary summary = tool.run();
        inspector.flush_statistics(tool.sim_time_s(), tool_cfg.lot_id);

        std::printf("\nWaferVision inspecting FabTwin lot %s\n", tool_cfg.lot_id.c_str());
        std::printf("  facility / tool ..... %s / %s\n", tool_cfg.facility_id.c_str(),
                    tool_cfg.tool_id.c_str());
        std::printf("  wafers completed ..... %lld\n",
                    static_cast<long long>(summary.wafers_completed));
        std::printf("  wafers inspected ..... %lld\n", static_cast<long long>(wafers_seen));
        std::printf("  simulated time ....... %.2f s\n", summary.sim_time_s);
        std::printf("  events published ..... %lld (FabTwin + WaferVision on one bus)\n",
                    static_cast<long long>(bus.published()));
        if (file_sink) {
            std::printf("  event log ............ %s (%lld events)\n", out_path.c_str(),
                        static_cast<long long>(file_sink->events_written()));
        } else {
            std::printf("  event log ............ not written (pass --out <file>)\n");
        }

        if (wafers_seen == 0) {
            std::fputs(
                "wafervision_demo: the inspection hook was never called; "
                "no wafer reached inspection_queued\n",
                stderr);
            return 1;
        }
        return 0;

    } catch (const std::exception& e) {
        std::fprintf(stderr, "wafervision_demo: %s\n", e.what());
        return 1;
    }
}
