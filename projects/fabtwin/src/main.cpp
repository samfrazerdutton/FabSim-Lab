// fabtwin_sim -- run the FabTwin digital twin from a configuration file.
//
//   fabtwin_sim --config projects/fabtwin/config/two_chamber_etch.json
//                --out runs/demo.ndjson
//
// Everything the run produces is a file you can read: an NDJSON event log and
// a JSON manifest holding the configuration actually used, the run summary,
// and the ground-truth fault schedule. The manifest is what makes a run
// reproducible by someone else and what an evaluation scores against; the
// fault labels live there and never in the telemetry.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "fabsim/config.hpp"
#include "fabsim/event_bus.hpp"
#include "fabsim/logging.hpp"
#include "fabtwin/tool.hpp"

namespace {

constexpr const char* kComponent = "fabtwin.main";

void print_usage() {
    std::fputs(
        "fabtwin_sim -- FabTwin semiconductor equipment digital twin\n"
        "\n"
        "Usage:\n"
        "  fabtwin_sim --config <file.json> [options]\n"
        "\n"
        "Options:\n"
        "  --config <file>     simulation configuration (required)\n"
        "  --set <path=value>  override a config value, repeatable\n"
        "                      e.g. --set run.seed=7 --set lot.size=5\n"
        "  --out <file>        NDJSON event log to write (default: stdout is not used;\n"
        "                      without this flag no log file is produced)\n"
        "  --manifest <file>   JSON run manifest: config, summary, fault ground truth\n"
        "  --log-level <lvl>   trace|debug|info|warn|error|off (default: info)\n"
        "  --log-json          emit logs as JSON instead of text\n"
        "  --print-config      print the fully resolved configuration and exit\n"
        "  --help              this message\n"
        "\n"
        "The event schemas this writes are specified in shared/schemas/v1/.\n"
        "The physical models and their assumptions are documented in\n"
        "projects/fabtwin/docs/MODELS.md. They are simplified and uncalibrated:\n"
        "see the scope statement at the top of include/fabtwin/models.hpp.\n",
        stdout);
}

bool write_text_file(const std::string& path, const std::string& text) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    // fclose() must run unconditionally. Folding it into the success check
    // with && would short-circuit past it on a short write, leaking the file
    // descriptor on exactly the failure path (e.g. disk full) where cleanup
    // matters most. Caught by clang-tidy's cppcoreguidelines-owning-memory
    // while triaging the differential test's own file writer, which had the
    // same bug.
    const std::size_t written = std::fwrite(text.data(), 1, text.size(), f);
    const bool write_ok = (written == text.size());
    const bool close_ok = (std::fclose(f) == 0);
    return write_ok && close_ok;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> rest;
    std::string out_path;
    std::string manifest_path;
    bool print_config = false;

    try {
        // Config and --set are handled by the shared parser; the rest are ours.
        fabsim::Config cfg = fabsim::Config::from_args(argc, argv, rest);

        for (std::size_t i = 0; i < rest.size(); ++i) {
            const std::string& a = rest[i];
            if (a == "--help" || a == "-h") {
                print_usage();
                return 0;
            } else if (a == "--out") {
                if (i + 1 >= rest.size()) throw std::runtime_error("--out needs a path");
                out_path = rest[++i];
            } else if (a == "--manifest") {
                if (i + 1 >= rest.size()) throw std::runtime_error("--manifest needs a path");
                manifest_path = rest[++i];
            } else if (a == "--log-level") {
                if (i + 1 >= rest.size()) throw std::runtime_error("--log-level needs a value");
                fabsim::set_log_level(fabsim::log_level_from_string(rest[++i]));
            } else if (a == "--log-json") {
                fabsim::set_log_format(fabsim::LogFormat::Json);
            } else if (a == "--print-config") {
                print_config = true;
            } else {
                std::fprintf(stderr, "fabtwin_sim: unknown argument '%s'\n", a.c_str());
                print_usage();
                return 2;
            }
        }

        if (cfg.origin() == "<defaults>") {
            std::fputs("fabtwin_sim: --config is required\n\n", stderr);
            print_usage();
            return 2;
        }

        if (print_config) {
            std::fputs(cfg.dump(2).c_str(), stdout);
            std::fputc('\n', stdout);
            return 0;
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

        const fabtwin::RunSummary summary = tool.run();

        // --- report ------------------------------------------------------
        std::printf("\nFabTwin run complete\n");
        std::printf("  facility / tool ..... %s / %s\n", tool_cfg.facility_id.c_str(),
                    tool_cfg.tool_id.c_str());
        std::printf("  seed ................ %llu\n",
                    static_cast<unsigned long long>(tool_cfg.seed));
        std::printf("  simulated time ...... %.2f s\n", summary.sim_time_s);
        std::printf("  wafers completed .... %lld / %d (%lld within spec, %lld aborted)\n",
                    static_cast<long long>(summary.wafers_completed), tool_cfg.lot_size,
                    static_cast<long long>(summary.wafers_within_spec),
                    static_cast<long long>(summary.wafers_aborted));
        std::printf("  throughput .......... %.2f wafers/hour\n", summary.throughput_wph);
        std::printf("  robot ............... %lld moves, %.1f%% utilization\n",
                    static_cast<long long>(summary.robot_moves), 100.0 * summary.robot_utilization);
        for (const auto& kv : summary.chamber_utilization) {
            std::printf("  chamber %-12s %.1f%% utilization\n", kv.first.c_str(),
                        100.0 * kv.second);
        }
        std::printf("  events published .... %lld\n",
                    static_cast<long long>(summary.events_published));
        if (file_sink) {
            std::printf("  event log ........... %s (%lld events)\n", out_path.c_str(),
                        static_cast<long long>(file_sink->events_written()));
        } else {
            std::printf("  event log ........... not written (pass --out <file>)\n");
        }
        if (!faults.empty()) {
            std::printf("  injected faults ..... %zu (ground truth in the manifest)\n",
                        faults.specs().size());
        }

        if (!manifest_path.empty()) {
            fabsim::Json manifest = fabsim::Json::object();
            manifest["schema_version"] = fabsim::kSchemaVersion;
            manifest["generated_utc"] = fabsim::utc_timestamp_now();
            manifest["config_origin"] = cfg.origin();
            manifest["config"] = cfg.root();
            manifest["summary"] = summary.to_json();
            if (!out_path.empty()) manifest["event_log"] = out_path;
            if (!write_text_file(manifest_path, manifest.dump(2) + "\n")) {
                std::fprintf(stderr, "fabtwin_sim: failed to write manifest '%s'\n",
                             manifest_path.c_str());
                return 1;
            }
            std::printf("  manifest ............ %s\n", manifest_path.c_str());
        }

        const std::int64_t errors = fabsim::log_count(fabsim::LogLevel::Error);
        const std::int64_t warnings = fabsim::log_count(fabsim::LogLevel::Warn);
        if (errors || warnings) {
            std::printf("  diagnostics ......... %lld error(s), %lld warning(s) on stderr\n",
                        static_cast<long long>(errors), static_cast<long long>(warnings));
        }
        std::printf("\n");

        // A run that completed no wafers is a failure even if nothing threw.
        if (summary.wafers_completed == 0) {
            LOG_ERROR(kComponent, "the run completed no wafers");
            return 1;
        }
        return 0;

    } catch (const std::exception& e) {
        std::fprintf(stderr, "fabtwin_sim: %s\n", e.what());
        return 1;
    }
}
