// FabTwin: the cluster tool -- the top-level digital twin.
//
// A ClusterTool owns the load locks, the vacuum transfer robot and one or more
// process chambers, runs a lot of wafers through them, and publishes the whole
// run as schema-conformant events. It is the thing a reviewer actually runs.
//
// Concurrency model: the tool advances every component by a fixed simulation
// step and dispatches transport work from a single scheduler. Chambers process
// genuinely concurrently -- two wafers are in two chambers at once -- while
// the robot and each load lock are serialized resources that the scheduler has
// to allocate. That is where the interesting behaviour lives: chamber
// utilization is bounded by transport, not by recipe time, and a RobotSlowdown
// fault reduces throughput without any chamber looking unhealthy.
//
// Determinism: the tool is a fixed-step simulation with a single ordering rule
// (components are advanced in a fixed order, and the scheduler considers
// chambers in configuration order). Together with the derived-stream RNG this
// means one seed reproduces one run exactly, including every event id. There
// are no threads inside the simulation; time acceleration changes the step
// size, not the ordering. Replaying a recorded log is therefore a byte-for-byte
// reproduction, which `test_determinism` asserts.
//
// Time acceleration: `wall_clock_factor` only governs how fast the loop runs
// against real time when the simulator is asked to run in real time (for the
// live dashboard). The physics step `dt_s` is independent of it, so
// accelerating a run does not change its results. Coarsening `dt_s` DOES
// change results, and the configuration validator warns when it is set large
// enough to matter relative to the fastest modelled time constant.

#ifndef FABTWIN_TOOL_HPP
#define FABTWIN_TOOL_HPP

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fabsim/config.hpp"
#include "fabsim/event_bus.hpp"
#include "fabsim/events.hpp"
#include "fabsim/rng.hpp"
#include "fabtwin/chamber.hpp"
#include "fabtwin/faults.hpp"
#include "fabtwin/robot.hpp"

namespace fabtwin {

// One wafer moving through the tool.
struct Wafer {
    std::string wafer_id;
    std::string lot_id;
    int slot = 1;
    fabsim::WaferStage stage = fabsim::WaferStage::Queued;
    double stage_entered_s = 0.0;
    // Identifier of whichever resource currently holds the wafer.
    std::string location;
    std::string assigned_chamber;
    std::string assigned_loadlock;
    bool finished = false;
    ProcessOutcome outcome;
};

struct ToolConfig {
    std::string facility_id = "FAB-A";
    std::string tool_id = "TOOL-A";
    std::uint64_t seed = 20261208;
    // Physics step. 0.05 s is the default and is what the models are tuned
    // for; see the note on accelerate above.
    double dt_s = 0.05;
    // How often telemetry is published per equipment. Independent of dt_s.
    double telemetry_interval_s = 1.0;
    // Simulated wall-clock limit. The run also ends when the lot is finished.
    double max_sim_time_s = 3600.0;
    int lot_size = 25;
    std::string lot_id = "LOT-0001";
    std::string recipe_id;  // which configured recipe the lot runs

    std::vector<ChamberConfig> chambers;
    std::vector<LoadlockConfig> loadlocks;
    RobotConfig robot;
    std::vector<Recipe> recipes;

    // Loads the whole tool from a config file. Throws fabsim::ConfigError with
    // the offending path on any problem.
    static ToolConfig from_config(const fabsim::Config& cfg);
    const Recipe* find_recipe(const std::string& id) const;
};

// Summary of a completed run. Everything here is counted during the run, not
// estimated afterwards.
struct RunSummary {
    double sim_time_s = 0.0;
    std::int64_t wafers_started = 0;
    std::int64_t wafers_completed = 0;
    std::int64_t wafers_aborted = 0;
    std::int64_t wafers_within_spec = 0;
    std::int64_t events_published = 0;
    std::int64_t robot_moves = 0;
    double robot_utilization = 0.0;
    // Wafers per hour, from wafers_completed over sim_time_s.
    double throughput_wph = 0.0;
    std::vector<std::pair<std::string, double>> chamber_utilization;
    // Ground-truth fault manifest. Written to the run manifest file, never
    // into the telemetry stream.
    fabsim::Json fault_manifest;

    fabsim::Json to_json() const;
};

class ClusterTool {
public:
    // The tool publishes through `bus`, which the caller owns and configures
    // with whatever sinks it wants.
    ClusterTool(ToolConfig cfg, fabsim::EventBus& bus);

    // Installs the fault schedule. Must be called before run().
    void set_faults(FaultInjector faults) { faults_ = std::move(faults); }
    const FaultInjector& faults() const { return faults_; }

    // Called with each wafer as it reaches inspection_queued. This is the
    // integration seam WaferVision attaches to: the tool hands over the wafer
    // identity and its per-zone process result, and the inspector decides what
    // image to produce. The tool does not know what inspection is.
    using InspectionHook = std::function<void(const Wafer&)>;
    void set_inspection_hook(InspectionHook hook) { inspection_hook_ = std::move(hook); }

    // Brings every chamber to base pressure and the load locks to their
    // starting state. Publishes the state changes it makes. Returns the
    // simulated seconds the initialization took.
    double initialize();

    // Runs until the lot is finished or max_sim_time_s is reached.
    RunSummary run();

    // Advances exactly one simulation step. Exposed so the integrated pipeline
    // and the dashboard can drive the tool at their own pace, and so tests can
    // step it deterministically.
    void step_once();

    bool lot_finished() const;
    double sim_time_s() const { return sim_time_s_; }
    const std::vector<Wafer>& wafers() const { return wafers_; }
    const std::vector<std::unique_ptr<Chamber>>& chambers() const { return chambers_; }
    const Robot& robot() const { return *robot_; }
    RunSummary summary() const;

    const ToolConfig& config() const { return cfg_; }

private:
    // Transport work the scheduler has dispatched to the robot.
    enum class MoveKind { LoadlockToChamber, ChamberToLoadlock };
    struct PendingMove {
        MoveKind kind = MoveKind::LoadlockToChamber;
        std::size_t wafer_index = 0;
        std::string loadlock_id;
        std::string chamber_id;
    };

    void publish_wafer_event(const Wafer& w, fabsim::WaferStage stage, double duration_s,
                             const ProcessOutcome* outcome, const std::string& abort_reason);
    void publish_telemetry();
    void advance_stage(Wafer& w, fabsim::WaferStage stage);
    void schedule_transport();
    void service_loadlocks();
    void service_chambers();
    void complete_move();
    Chamber* chamber_by_id(const std::string& id);
    Loadlock* loadlock_by_id(const std::string& id);
    double robot_slowdown() const;

    ToolConfig cfg_;
    fabsim::EventBus& bus_;
    fabsim::Publisher publisher_;
    fabsim::Rng rng_;
    FaultInjector faults_;
    InspectionHook inspection_hook_;

    std::vector<std::unique_ptr<Chamber>> chambers_;
    std::vector<std::unique_ptr<Loadlock>> loadlocks_;
    std::unique_ptr<Robot> robot_;
    const Recipe* recipe_ = nullptr;

    std::vector<Wafer> wafers_;
    std::deque<std::size_t> queue_;  // indices of wafers waiting in the carrier
    bool move_in_flight_ = false;
    PendingMove pending_move_;

    double sim_time_s_ = 0.0;
    double last_telemetry_s_ = -1.0e30;
    std::int64_t wafers_completed_ = 0;
    std::int64_t wafers_aborted_ = 0;
    std::int64_t wafers_within_spec_ = 0;
    bool initialized_ = false;
};

}  // namespace fabtwin

#endif  // FABTWIN_TOOL_HPP
