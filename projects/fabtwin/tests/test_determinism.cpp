// Determinism and reproducibility tests.
//
// FabSim-Lab claims that one seed reproduces one run exactly. That claim is
// load-bearing: it is what makes a regression baseline possible, what lets two
// detector configurations be compared on identical telemetry, and what makes a
// recorded log a faithful replay rather than an approximation. These tests
// assert it at the level that matters -- the serialized event stream, byte for
// byte, event ids included.

#include "fabtwin/tool.hpp"

#include "fabsim/test_harness.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace fabtwin;

namespace {

const char* kConfigText = R"CFG({
  "facility_id": "FAB-A",
  "tool_id": "TOOL-A",
  "run": { "seed": 4242, "dt_s": 0.05, "telemetry_interval_s": 2.0, "max_sim_time_s": 900.0 },
  "lot": { "id": "LOT-D1", "size": 3, "recipe_id": "quick_etch" },
  "recipes": {
    "quick_etch": {
      "target_thickness_nm": 120.0,
      "spec_thickness_tolerance_pct": 8.0,
      "spec_nonuniformity_pct": 3.0,
      "steps": [
        { "name": "main_etch", "duration_s": 14.0, "pressure_target_pa": 2.67,
          "gas_flow_sccm": 200.0, "rf_power_w": 1500.0, "chuck_setpoint_k": 338.15,
          "he_pressure_pa": 1333.0, "plasma_on": true, "max_stabilize_s": 30.0 }
      ]
    }
  },
  "chambers": {
    "ETCH-01": { "module_type": "plasma_etch" },
    "ETCH-02": { "module_type": "plasma_etch" }
  },
  "loadlocks": { "LL-01": {}, "LL-02": {} },
  "robot": { "equipment_id": "ROBOT-01" },
  "faults": []
})CFG";

fabsim::Config config_with_seed(std::int64_t seed) {
    fabsim::Config c = fabsim::Config::from_string(kConfigText, "<determinism>");
    c.set("run.seed", seed);
    return c;
}

// Runs a lot and returns the full serialized event stream, one line per event.
std::vector<std::string> run_and_serialize(std::int64_t seed) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    ClusterTool tool(ToolConfig::from_config(config_with_seed(seed)), bus);
    tool.run();

    std::vector<std::string> lines;
    lines.reserve(sink->events().size());
    for (const auto& e : sink->events()) {
        // timestamp_utc is wall-clock and is deliberately excluded: it is the
        // one field that cannot be reproducible, and the schema documents it as
        // emission time rather than simulated time. Everything else -- sim
        // time, sequence, event id, every sensor value -- must match.
        fabsim::Json j = e.to_json();
        fabsim::Json stripped = fabsim::Json::object();
        for (const auto& kv : j.as_object()) {
            if (kv.first == "timestamp_utc") continue;
            stripped[kv.first] = kv.second;
        }
        lines.push_back(stripped.dump());
    }
    return lines;
}

std::string read_file(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return std::string();
    std::string out;
    char buf[8192];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, n);
    std::fclose(f);
    return out;
}

}  // namespace

FABSIM_TEST(the_same_seed_reproduces_the_event_stream_exactly) {
    const std::vector<std::string> a = run_and_serialize(4242);
    const std::vector<std::string> b = run_and_serialize(4242);

    REQUIRE(!a.empty());
    CHECK_EQ(a.size(), b.size());
    std::size_t first_difference = a.size();
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        if (a[i] != b[i]) {
            first_difference = i;
            break;
        }
    }
    if (first_difference < a.size()) {
        FABSIM_FAIL_("event streams diverge at index " + std::to_string(first_difference) +
                     "\n       run A: " + a[first_difference] +
                     "\n       run B: " + b[first_difference]);
    }
}

FABSIM_TEST(a_different_seed_produces_a_different_stream) {
    // Reproducibility must not be achieved by the simulation being degenerate.
    const std::vector<std::string> a = run_and_serialize(4242);
    const std::vector<std::string> b = run_and_serialize(4243);
    REQUIRE(!a.empty());
    REQUIRE(!b.empty());

    bool differs = (a.size() != b.size());
    if (!differs) {
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (a[i] != b[i]) {
                differs = true;
                break;
            }
        }
    }
    CHECK_MSG(differs, "two different seeds produced an identical event stream");
}

FABSIM_TEST(event_ids_are_reproducible_and_unique_within_a_run) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    ClusterTool tool(ToolConfig::from_config(config_with_seed(99)), bus);
    tool.run();

    std::vector<std::string> ids;
    for (const auto& e : sink->events())
        ids.push_back(e.event_id);
    REQUIRE(!ids.empty());

    std::vector<std::string> sorted = ids;
    std::sort(sorted.begin(), sorted.end());
    const auto duplicate = std::adjacent_find(sorted.begin(), sorted.end());
    CHECK_MSG(duplicate == sorted.end(),
              duplicate == sorted.end() ? "" : "duplicate event id " + *duplicate);

    // A second run with the same seed must produce the same ids in the same
    // order, which is what makes two runs diffable.
    fabsim::EventBus bus2;
    auto sink2 = std::make_shared<fabsim::InMemorySink>();
    bus2.add_sink(sink2);
    ClusterTool tool2(ToolConfig::from_config(config_with_seed(99)), bus2);
    tool2.run();
    REQUIRE(sink2->events().size() == ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        CHECK_EQ(sink2->events()[i].event_id, ids[i]);
    }
}

FABSIM_TEST(run_summaries_match_for_the_same_seed) {
    fabsim::EventBus bus_a;
    ClusterTool a(ToolConfig::from_config(config_with_seed(31337)), bus_a);
    const RunSummary sa = a.run();

    fabsim::EventBus bus_b;
    ClusterTool b(ToolConfig::from_config(config_with_seed(31337)), bus_b);
    const RunSummary sb = b.run();

    CHECK_NEAR(sa.sim_time_s, sb.sim_time_s, 1e-12);
    CHECK_EQ(sa.wafers_completed, sb.wafers_completed);
    CHECK_EQ(sa.wafers_aborted, sb.wafers_aborted);
    CHECK_EQ(sa.wafers_within_spec, sb.wafers_within_spec);
    CHECK_EQ(sa.events_published, sb.events_published);
    CHECK_EQ(sa.robot_moves, sb.robot_moves);
    CHECK_NEAR(sa.robot_utilization, sb.robot_utilization, 1e-12);
    CHECK_NEAR(sa.throughput_wph, sb.throughput_wph, 1e-12);
    REQUIRE(sa.chamber_utilization.size() == sb.chamber_utilization.size());
    for (std::size_t i = 0; i < sa.chamber_utilization.size(); ++i) {
        CHECK_EQ(sa.chamber_utilization[i].first, sb.chamber_utilization[i].first);
        CHECK_NEAR(sa.chamber_utilization[i].second, sb.chamber_utilization[i].second, 1e-12);
    }
}

FABSIM_TEST(a_written_log_replays_to_the_same_events) {
    // The NDJSON log is the replay format. Reading it back must reconstruct
    // every envelope, so a replayed run is not an approximation of the
    // original.
    const std::string path = "fabtwin_determinism_replay.ndjson";
    std::vector<std::string> live;
    {
        fabsim::EventBus bus;
        auto file_sink = std::make_shared<fabsim::NdjsonFileSink>(path);
        auto mem = std::make_shared<fabsim::InMemorySink>();
        bus.add_sink(file_sink);
        bus.add_sink(mem);
        ClusterTool tool(ToolConfig::from_config(config_with_seed(5150)), bus);
        tool.run();
        for (const auto& e : mem->events())
            live.push_back(e.to_json().dump());
        CHECK_EQ(file_sink->events_written(), static_cast<std::int64_t>(live.size()));
    }

    const std::vector<fabsim::Envelope> replayed = fabsim::read_ndjson_log(path);
    REQUIRE(replayed.size() == live.size());
    for (std::size_t i = 0; i < live.size(); ++i) {
        CHECK_EQ(replayed[i].to_json().dump(), live[i]);
    }
    std::remove(path.c_str());
}

FABSIM_TEST(the_log_file_is_one_line_per_event_with_no_embedded_newlines) {
    const std::string path = "fabtwin_determinism_lines.ndjson";
    std::int64_t written = 0;
    {
        fabsim::EventBus bus;
        auto file_sink = std::make_shared<fabsim::NdjsonFileSink>(path);
        bus.add_sink(file_sink);
        ClusterTool tool(ToolConfig::from_config(config_with_seed(2024)), bus);
        tool.run();
        written = file_sink->events_written();
    }
    const std::string content = read_file(path);
    REQUIRE(!content.empty());
    std::int64_t newlines = 0;
    for (char ch : content) {
        if (ch == '\n') ++newlines;
    }
    CHECK_EQ(newlines, written);
    CHECK_EQ(content.back(), '\n');
    std::remove(path.c_str());
}

FABSIM_TEST(two_logs_from_the_same_seed_differ_only_in_wall_clock_timestamps) {
    // The strongest form of the claim: write two runs to disk and diff them.
    // Only timestamp_utc may differ.
    const std::string path_a = "fabtwin_determinism_a.ndjson";
    const std::string path_b = "fabtwin_determinism_b.ndjson";
    for (const std::string& path : {path_a, path_b}) {
        fabsim::EventBus bus;
        bus.add_sink(std::make_shared<fabsim::NdjsonFileSink>(path));
        ClusterTool tool(ToolConfig::from_config(config_with_seed(8675309)), bus);
        tool.run();
        bus.flush();
    }

    const std::vector<fabsim::Envelope> a = fabsim::read_ndjson_log(path_a);
    const std::vector<fabsim::Envelope> b = fabsim::read_ndjson_log(path_b);
    REQUIRE(!a.empty());
    CHECK_EQ(a.size(), b.size());

    int timestamp_differences = 0;
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        CHECK_EQ(a[i].event_id, b[i].event_id);
        CHECK_EQ(a[i].sequence, b[i].sequence);
        CHECK_NEAR(a[i].sim_time_s, b[i].sim_time_s, 0.0);
        CHECK_EQ(a[i].equipment_id, b[i].equipment_id);
        CHECK_EQ(a[i].payload.dump(), b[i].payload.dump());
        if (a[i].timestamp_utc != b[i].timestamp_utc) ++timestamp_differences;
    }
    // Not asserted to be non-zero: two runs could in principle land in the
    // same microsecond. The point is only that nothing else differs.
    CHECK_GE(timestamp_differences, 0);
    std::remove(path_a.c_str());
    std::remove(path_b.c_str());
}

FABSIM_TEST(derived_sensor_streams_are_independent_across_chambers) {
    // Two identically configured chambers must not produce identical noise,
    // or a cross-chamber comparison would be meaningless.
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    ClusterTool tool(ToolConfig::from_config(config_with_seed(1234)), bus);
    tool.run();

    std::vector<double> etch01;
    std::vector<double> etch02;
    for (const auto& e : sink->events()) {
        if (e.event_type != fabsim::EventType::EquipmentTelemetry) continue;
        const fabsim::Json* sensors = e.payload.find("sensors");
        if (!sensors) continue;
        const fabsim::Json* p = sensors->find("chamber_pressure");
        if (!p) continue;
        if (e.equipment_id == "ETCH-01") etch01.push_back(p->at("value").as_double());
        if (e.equipment_id == "ETCH-02") etch02.push_back(p->at("value").as_double());
    }
    REQUIRE(etch01.size() > 10);
    REQUIRE(etch02.size() > 10);

    const std::size_t n = std::min(etch01.size(), etch02.size());
    std::size_t identical = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (etch01[i] == etch02[i]) ++identical;
    }
    // Some coincidental equality is possible because the gauge quantizes to
    // 1 mPa and both chambers idle at base pressure for part of the run, but
    // the two traces must not be the same sequence.
    CHECK_LT(identical, n);
}

FABSIM_TEST_MAIN()
