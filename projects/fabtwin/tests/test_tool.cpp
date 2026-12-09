// Tests for the cluster tool: configuration validation, lot execution, the
// wafer lifecycle as it appears on the event bus, transport serialization, and
// the integration seam WaferVision attaches to.

#include "fabtwin/tool.hpp"

#include "fabsim/test_harness.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace fabtwin;

namespace {

// A small two-chamber tool with a short recipe, so a full lot runs quickly.
const char* kConfigText = R"CFG({
  "facility_id": "FAB-A",
  "tool_id": "TOOL-A",
  "run": { "seed": 777, "dt_s": 0.05, "telemetry_interval_s": 2.0, "max_sim_time_s": 1200.0 },
  "lot": { "id": "LOT-T1", "size": 4, "recipe_id": "quick_etch" },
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
  "loadlocks": {
    "LL-01": { "volume_m3": 0.004 },
    "LL-02": { "volume_m3": 0.004 }
  },
  "robot": { "equipment_id": "ROBOT-01", "base_move_s": 3.2, "align_s": 1.1 },
  "faults": []
})CFG";

fabsim::Config sample_config() {
    return fabsim::Config::from_string(kConfigText, "<test>");
}

ToolConfig sample_tool_config() {
    return ToolConfig::from_config(sample_config());
}

}  // namespace

// ---------------------------------------------------------------------------
// Configuration validation
// ---------------------------------------------------------------------------

FABSIM_TEST(config_loads_the_whole_tool) {
    const ToolConfig t = sample_tool_config();
    CHECK_EQ(t.facility_id, std::string("FAB-A"));
    CHECK_EQ(t.tool_id, std::string("TOOL-A"));
    CHECK_EQ(t.seed, std::uint64_t(777));
    CHECK_NEAR(t.dt_s, 0.05, 1e-12);
    CHECK_EQ(t.lot_size, 4);
    CHECK_EQ(t.chambers.size(), std::size_t(2));
    CHECK_EQ(t.loadlocks.size(), std::size_t(2));
    CHECK_EQ(t.recipes.size(), std::size_t(1));
    REQUIRE(t.find_recipe("quick_etch") != nullptr);
    CHECK_EQ(t.find_recipe("quick_etch")->steps.size(), std::size_t(1));
    CHECK(t.find_recipe("nope") == nullptr);
    // Chambers keep configuration order, which the scheduler relies on for
    // determinism.
    CHECK_EQ(t.chambers[0].equipment_id, std::string("ETCH-01"));
    CHECK_EQ(t.chambers[1].equipment_id, std::string("ETCH-02"));
}

FABSIM_TEST(config_rejects_an_unknown_recipe_for_the_lot) {
    fabsim::Config c = sample_config();
    c.set("lot.recipe_id", "does_not_exist");
    CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
}

FABSIM_TEST(config_rejects_invalid_identifiers) {
    {
        fabsim::Config c = sample_config();
        c.set("facility_id", "fab-a");  // lowercase
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
    {
        fabsim::Config c = sample_config();
        c.set("lot.id", "lot one");
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
}

FABSIM_TEST(config_rejects_an_out_of_range_lot_or_step) {
    {
        fabsim::Config c = sample_config();
        c.set("lot.size", 26);  // a 300 mm FOUP holds 25
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
    {
        fabsim::Config c = sample_config();
        c.set("lot.size", 0);
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
    {
        fabsim::Config c = sample_config();
        c.set("run.dt_s", 0.0);
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
    {
        fabsim::Config c = sample_config();
        c.set("run.dt_s", 2.0);
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
    {
        // Telemetry cannot be sampled faster than the simulation steps.
        fabsim::Config c = sample_config();
        c.set("run.telemetry_interval_s", 0.001);
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
}

FABSIM_TEST(config_rejects_a_duplicate_equipment_id) {
    // The event stream is routed by equipment id, so a duplicate would merge
    // two machines silently.
    fabsim::Config c = sample_config();
    c.set("robot.equipment_id", "ETCH-01");
    CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
}

FABSIM_TEST(config_rejects_a_recipe_whose_key_and_id_disagree) {
    fabsim::Config c = sample_config();
    c.set("recipes.quick_etch.id", "something_else");
    CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
}

FABSIM_TEST(config_rejects_a_recipe_with_no_steps_or_a_bad_step) {
    {
        fabsim::Config c = sample_config();
        c.set("recipes.quick_etch.steps", fabsim::Json::array());
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
    {
        fabsim::Config c = sample_config();
        c.apply_override("recipes.quick_etch.steps=[{\"duration_s\":-1}]");
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
    {
        fabsim::Config c = sample_config();
        c.apply_override("recipes.quick_etch.steps=[{\"pressure_target_pa\":0}]");
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
}

FABSIM_TEST(config_requires_at_least_one_chamber_and_supplies_a_loadlock) {
    {
        fabsim::Config c = sample_config();
        c.set("chambers", fabsim::Json::object());
        CHECK_THROWS_AS(ToolConfig::from_config(c), fabsim::ConfigError);
    }
    {
        // No load lock configured: one is supplied, because a cluster tool
        // without a load lock cannot move a wafer into vacuum at all.
        fabsim::Config c = sample_config();
        c.set("loadlocks", fabsim::Json::object());
        const ToolConfig t = ToolConfig::from_config(c);
        CHECK_EQ(t.loadlocks.size(), std::size_t(1));
    }
}

// ---------------------------------------------------------------------------
// Running a lot
// ---------------------------------------------------------------------------

FABSIM_TEST(a_full_lot_runs_to_completion) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);

    ClusterTool tool(sample_tool_config(), bus);
    const RunSummary s = tool.run();

    CHECK_EQ(s.wafers_completed, std::int64_t(4));
    CHECK_EQ(s.wafers_aborted, std::int64_t(0));
    CHECK_EQ(s.wafers_started, std::int64_t(4));
    CHECK(tool.lot_finished());
    CHECK_GT(s.sim_time_s, 0.0);
    CHECK_LT(s.sim_time_s, 1200.0);  // finished before the deadline
    CHECK_GT(s.throughput_wph, 0.0);
    CHECK_GT(s.events_published, std::int64_t(100));
    CHECK_EQ(s.events_published, bus.published());
    CHECK_EQ(bus.subscriber_errors(), std::int64_t(0));
    // A healthy run should put every wafer in spec.
    CHECK_EQ(s.wafers_within_spec, std::int64_t(4));
}

FABSIM_TEST(every_wafer_visits_the_lifecycle_stages_in_order) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    ClusterTool tool(sample_tool_config(), bus);
    tool.run();

    // Collect the stage sequence per wafer from the published events.
    std::map<std::string, std::vector<std::string>> stages;
    for (const auto& e : sink->events()) {
        if (e.event_type != fabsim::EventType::WaferProcessEvent) continue;
        stages[e.payload.at("wafer_id").as_string()].push_back(e.payload.at("stage").as_string());
    }
    REQUIRE(stages.size() == 4);

    const std::vector<std::string> expected = {
        "loadlock_enter",     "chamber_pumpdown", "robot_transfer_in",
        "recipe_stabilize",   "processing",       "recipe_complete",
        "robot_transfer_out", "chamber_vent",     "loadlock_exit",
        "inspection_queued",  "complete"};
    for (const auto& kv : stages) {
        std::string actual;
        for (const auto& st : kv.second) {
            if (!actual.empty()) actual += ",";
            actual += st;
        }
        CHECK_MSG(kv.second == expected,
                  "wafer " + kv.first + " stage sequence was [" + actual + "]");
    }
}

FABSIM_TEST(recipe_complete_carries_a_process_result) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    ClusterTool tool(sample_tool_config(), bus);
    tool.run();

    int results = 0;
    for (const auto& e : sink->events()) {
        if (e.event_type != fabsim::EventType::WaferProcessEvent) continue;
        if (e.payload.at("stage").as_string() != "recipe_complete") continue;
        ++results;
        const fabsim::Json& r = e.payload.at("process_result");
        // An etch module reports a depth, not a film thickness.
        CHECK(r.contains("etch_depth_nm"));
        CHECK(!r.contains("film_thickness_nm"));
        CHECK_GT(r.at("etch_depth_nm").as_double(), 0.0);
        CHECK_GE(r.at("uniformity_pct").as_double(), 0.0);
        CHECK(r.contains("within_spec"));
        // And the stage carries how long the previous stage took.
        CHECK(e.payload.contains("duration_s"));
        CHECK_GT(e.payload.at("duration_s").as_double(), 0.0);
    }
    CHECK_EQ(results, 4);
}

FABSIM_TEST(telemetry_is_published_for_every_equipment) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    ClusterTool tool(sample_tool_config(), bus);
    tool.run();

    std::set<std::string> seen;
    for (const auto& e : sink->events()) {
        if (e.event_type == fabsim::EventType::EquipmentTelemetry) seen.insert(e.equipment_id);
    }
    // Two chambers, two load locks, one robot.
    CHECK_EQ(seen.size(), std::size_t(5));
    CHECK(seen.count("ETCH-01") == 1);
    CHECK(seen.count("ETCH-02") == 1);
    CHECK(seen.count("LL-01") == 1);
    CHECK(seen.count("LL-02") == 1);
    CHECK(seen.count("ROBOT-01") == 1);
}

FABSIM_TEST(every_event_carries_the_facility_and_a_monotonic_sequence) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    ClusterTool tool(sample_tool_config(), bus);
    tool.run();

    std::int64_t expected_seq = 0;
    double last_sim_time = -1.0;
    for (const auto& e : sink->events()) {
        CHECK_EQ(e.facility_id, std::string("FAB-A"));
        CHECK_EQ(e.schema_version, std::string(fabsim::kSchemaVersion));
        CHECK_EQ(e.sequence, expected_seq);
        ++expected_seq;
        // Simulated time never goes backwards on the stream.
        CHECK_GE(e.sim_time_s, last_sim_time);
        last_sim_time = e.sim_time_s;
        // Every event round-trips through the schema validation in to_json().
        CHECK_EQ(fabsim::Envelope::from_json(e.to_json()).event_id, e.event_id);
    }
}

FABSIM_TEST(the_robot_moves_one_wafer_at_a_time) {
    // The robot is a serialized resource. Stepping the tool by hand lets us
    // assert that invariant at every step rather than inferring it.
    fabsim::EventBus bus;
    ClusterTool tool(sample_tool_config(), bus);
    tool.initialize();
    for (int i = 0; i < 20000 && !tool.lot_finished(); ++i) {
        tool.step_once();
        // RobotState has only Idle and Moving, so "at most one move" is
        // structural; what matters is that a move always has both endpoints.
        if (tool.robot().state() == RobotState::Moving) {
            CHECK(!tool.robot().from().empty());
            CHECK(!tool.robot().to().empty());
            CHECK_NE(tool.robot().from(), tool.robot().to());
        }
    }
    CHECK(tool.lot_finished());
    // Each wafer needs two moves: in and out.
    CHECK_EQ(tool.robot().moves_completed(), std::int64_t(8));
}

FABSIM_TEST(utilization_figures_are_fractions) {
    fabsim::EventBus bus;
    ClusterTool tool(sample_tool_config(), bus);
    const RunSummary s = tool.run();
    CHECK_GE(s.robot_utilization, 0.0);
    CHECK_LE(s.robot_utilization, 1.0);
    REQUIRE(s.chamber_utilization.size() == 2);
    for (const auto& kv : s.chamber_utilization) {
        CHECK_GE(kv.second, 0.0);
        CHECK_LE(kv.second, 1.0);
    }
    // Both chambers must have done work: the scheduler has to use more than
    // the first one.
    CHECK_GT(s.chamber_utilization[0].second, 0.0);
    CHECK_GT(s.chamber_utilization[1].second, 0.0);
}

FABSIM_TEST(both_chambers_process_wafers) {
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);
    ClusterTool tool(sample_tool_config(), bus);
    tool.run();

    std::map<std::string, int> per_chamber;
    for (const auto& e : sink->events()) {
        if (e.event_type != fabsim::EventType::WaferProcessEvent) continue;
        if (e.payload.at("stage").as_string() != "recipe_complete") continue;
        per_chamber[e.equipment_id]++;
    }
    CHECK_EQ(per_chamber.size(), std::size_t(2));
    CHECK_GT(per_chamber["ETCH-01"], 0);
    CHECK_GT(per_chamber["ETCH-02"], 0);
}

FABSIM_TEST(the_inspection_hook_sees_every_finished_wafer) {
    // This is the seam WaferVision attaches to.
    fabsim::EventBus bus;
    ClusterTool tool(sample_tool_config(), bus);
    std::vector<std::string> inspected;
    std::vector<double> depths;
    tool.set_inspection_hook([&](const Wafer& w) {
        inspected.push_back(w.wafer_id);
        depths.push_back(w.outcome.mean_thickness_nm);
        // The hook receives the per-zone profile, so an inspector can place
        // process-signature defects where the physics says they belong.
        CHECK_GT(w.outcome.zone_thickness_nm.size(), std::size_t(1));
        CHECK(w.outcome.completed);
    });
    tool.run();

    CHECK_EQ(inspected.size(), std::size_t(4));
    std::set<std::string> unique(inspected.begin(), inspected.end());
    CHECK_EQ(unique.size(), std::size_t(4));
    for (double d : depths)
        CHECK_GT(d, 0.0);
}

FABSIM_TEST(a_run_with_no_hook_still_completes) {
    fabsim::EventBus bus;
    ClusterTool tool(sample_tool_config(), bus);
    const RunSummary s = tool.run();
    CHECK_EQ(s.wafers_completed, std::int64_t(4));
}

FABSIM_TEST(max_sim_time_stops_the_run_and_is_reported) {
    fabsim::Config c = sample_config();
    c.set("run.max_sim_time_s", 90.0);  // not enough for four wafers
    c.set("lot.size", 4);
    fabsim::EventBus bus;
    ClusterTool tool(ToolConfig::from_config(c), bus);
    const RunSummary s = tool.run();
    CHECK_LE(s.sim_time_s, 90.0 + 1.0);
    CHECK_LT(s.wafers_completed, std::int64_t(4));
    CHECK(!tool.lot_finished());
}

FABSIM_TEST(faults_appear_in_the_summary_manifest_and_not_in_telemetry) {
    // Ground truth belongs in the manifest. If a fault label leaked into the
    // telemetry stream, any detection result measured against it would be
    // worthless.
    fabsim::EventBus bus;
    auto sink = std::make_shared<fabsim::InMemorySink>();
    bus.add_sink(sink);

    ClusterTool tool(sample_tool_config(), bus);
    FaultInjector faults;
    FaultSpec f;
    f.label = "etch01_heater_decay";
    f.kind = FaultKind::HeaterDegradation;
    f.profile = FaultProfile::Ramp;
    f.equipment_id = "ETCH-01";
    f.start_s = 10.0;
    f.ramp_s = 60.0;
    f.magnitude = 0.3;
    faults.add(f);
    tool.set_faults(faults);

    const RunSummary s = tool.run();
    REQUIRE(s.fault_manifest.is_array());
    CHECK_EQ(s.fault_manifest.size(), std::size_t(1));
    CHECK_EQ(s.fault_manifest[0].at("label").as_string(), std::string("etch01_heater_decay"));

    for (const auto& e : sink->events()) {
        const std::string text = e.to_json().dump();
        CHECK_MSG(text.find("etch01_heater_decay") == std::string::npos,
                  "a fault label leaked into the telemetry stream");
        CHECK_MSG(text.find("ground_truth") == std::string::npos,
                  "ground truth leaked into the telemetry stream");
    }
}

FABSIM_TEST(summary_json_is_complete_and_reparseable) {
    fabsim::EventBus bus;
    ClusterTool tool(sample_tool_config(), bus);
    const fabsim::Json j = tool.run().to_json();
    CHECK(j.contains("sim_time_s"));
    CHECK(j.contains("wafers_completed"));
    CHECK(j.contains("throughput_wafers_per_hour"));
    CHECK(j.contains("chamber_utilization"));
    CHECK(j.contains("fault_manifest"));
    CHECK_EQ(j.at("chamber_utilization").size(), std::size_t(2));
    CHECK_EQ(fabsim::Json::parse(j.dump()), j);
}

FABSIM_TEST(a_robot_slowdown_fault_reduces_throughput) {
    // The point of modelling transport as a serialized resource: a fault with
    // no chamber signature at all still costs throughput.
    double healthy_wph = 0.0;
    {
        fabsim::EventBus bus;
        ClusterTool tool(sample_tool_config(), bus);
        healthy_wph = tool.run().throughput_wph;
    }
    double slow_wph = 0.0;
    {
        fabsim::EventBus bus;
        ClusterTool tool(sample_tool_config(), bus);
        FaultInjector faults;
        FaultSpec f;
        f.label = "robot_slowdown";
        f.kind = FaultKind::RobotSlowdown;
        f.profile = FaultProfile::Step;
        f.equipment_id = "ROBOT-01";
        f.start_s = 0.0;
        f.magnitude = 1.5;  // moves take 2.5x as long
        faults.add(f);
        tool.set_faults(faults);
        slow_wph = tool.run().throughput_wph;
    }
    CHECK_GT(healthy_wph, 0.0);
    CHECK_LT(slow_wph, healthy_wph);
}

FABSIM_TEST(construction_rejects_an_unknown_recipe) {
    ToolConfig t = sample_tool_config();
    t.recipe_id = "missing";
    fabsim::EventBus bus;
    CHECK_THROWS_AS(ClusterTool(t, bus), std::invalid_argument);
}

FABSIM_TEST(a_long_lot_id_that_would_overflow_a_wafer_id_is_rejected) {
    // Wafer ids are derived from the lot id and must stay inside the schema
    // identifier pattern. A lot id long enough to overflow it must fail at
    // construction, not produce unroutable events.
    fabsim::Config c = sample_config();
    c.set("lot.id", "LOT-012345678901234567890123456");  // 31 chars, plus -W01
    fabsim::EventBus bus;
    CHECK_THROWS_AS(ClusterTool(ToolConfig::from_config(c), bus), std::invalid_argument);
}

FABSIM_TEST_MAIN()
