// FabTwin: a simulated process module (chamber).
//
// A Chamber composes the physical models, closes two control loops around
// them, runs a recipe, applies any injected faults to the *model parameters*,
// and reports its state through a sensor layer. It is the unit of concurrent
// processing: a cluster tool owns several of them and they advance
// independently.
//
// What a chamber deliberately does NOT do: decide whether it is allowed to
// process. Command admission, interlocking and the equipment state machine
// belong to FabControl (projects/fabcontrol), which drives this through a
// documented interface. Keeping the physics and the safety logic in different
// components is the point -- a simulator where the physics can bypass the
// interlocks teaches the wrong lesson.
//
// Scope statement: this models the *kind* of behaviour a plasma etch or
// deposition module exhibits, with the simplifications documented in
// models.hpp and projects/fabtwin/docs/MODELS.md. It is not a model of any
// vendor equipment and uses no proprietary recipe.

#ifndef FABTWIN_CHAMBER_HPP
#define FABTWIN_CHAMBER_HPP

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fabsim/config.hpp"
#include "fabsim/events.hpp"
#include "fabsim/rng.hpp"
#include "fabtwin/controller.hpp"
#include "fabtwin/faults.hpp"
#include "fabtwin/models.hpp"
#include "fabtwin/sensor.hpp"

namespace fabtwin {

// One step of a process recipe. A recipe is a sequence of these.
struct RecipeStep {
    std::string name = "step";
    double duration_s = 30.0;
    double pressure_target_pa = 2.67;   // ~20 mTorr
    double gas_flow_sccm = 200.0;
    double rf_power_w = 1500.0;
    double chuck_setpoint_k = 338.15;   // 65 degC
    double he_pressure_pa = 1333.0;     // ~10 Torr backside helium
    bool plasma_on = true;
    // The step is held in stabilization until both loops are inside tolerance
    // or the timeout expires. A timeout is recorded, not hidden: the resulting
    // wafer carries a stabilization warning and the step still runs, which is
    // what a real tool with a loose spec would do.
    double max_stabilize_s = 25.0;
};

// A recipe plus the spec window its result is judged against.
struct Recipe {
    std::string id = "recipe";
    std::vector<RecipeStep> steps;
    // Target removal (etch) or growth (deposition) in nanometres, summed over
    // every plasma-on step.
    double target_thickness_nm = 500.0;
    double spec_thickness_tolerance_pct = 3.0;
    double spec_nonuniformity_pct = 2.5;

    double nominal_duration_s() const;
    static Recipe from_config(const fabsim::Config& cfg);
};

enum class ChamberPhase {
    AtAtmosphere,  // vented, safe to open
    PumpingDown,
    AtBasePressure,  // under vacuum, idle
    Stabilizing,     // recipe step conditions coming into tolerance
    Processing,      // recipe step running
    Venting,
    Faulted,  // the chamber itself has detected an out-of-limit condition
};

const char* to_string(ChamberPhase p);

// Outcome of a completed recipe.
struct ProcessOutcome {
    bool completed = false;
    double mean_thickness_nm = 0.0;
    double nonuniformity_pct = 0.0;
    double mean_deviation_pct = 0.0;  // versus the recipe target
    bool within_spec = false;
    double processing_time_s = 0.0;
    // True if any step hit its stabilization timeout. Surfaced rather than
    // swallowed, because it is the earliest observable sign of a slow drift.
    bool stabilization_timeout = false;
    // Per-zone accumulated thickness, centre first. WaferVision uses this to
    // place synthetic process-signature defects where the physics says they
    // belong, instead of scattering them at random.
    std::vector<double> zone_thickness_nm;
    std::string abort_reason;  // empty unless the recipe was aborted
};

// Hard operating limits. Exceeding one of these puts the chamber into
// ChamberPhase::Faulted and aborts the recipe. These are the *equipment*
// limits -- the physical envelope the hardware must not leave. The *process*
// interlocks (is it allowed to start, is pressure inside the recipe window)
// live in FabControl and are a separate, stricter layer.
struct ChamberLimits {
    double max_pressure_during_plasma_pa = 13.3;  // ~100 mTorr
    double max_chuck_temperature_k = 423.15;      // 150 degC
    double max_wafer_temperature_k = 473.15;      // 200 degC
    double max_reflected_power_fraction = 0.30;
    double max_vibration_rms_m_s2 = 8.0;
};

struct ChamberConfig {
    std::string equipment_id = "ETCH-01";
    fabsim::ModuleType module_type = fabsim::ModuleType::PlasmaEtch;
    VacuumConfig vacuum;
    ThermalConfig thermal;
    MfcConfig mfc;
    RfConfig rf;
    RateConfig rate;
    PumpHealthConfig pump;
    ChamberLimits limits;
    PiConfig pressure_loop{-0.35, -0.9, 0.0, 1.0, 0.03};
    // Output range spans cooling to heating, matching ThermalConfig.
    PiConfig temperature_loop{90.0, 12.0, -1500.0, 5000.0, 0.01};
    // Pressure below which the chamber is considered at base and a wafer may
    // be transferred in.
    double base_pressure_threshold_pa = 0.05;
    // Pressure above which venting is complete.
    double vented_threshold_pa = 95000.0;
    // Chuck temperature held between wafers. A production tool keeps its
    // chuck at temperature continuously rather than letting it cool to the
    // coolant between wafers -- the thermal time constant is about 60 s, so a
    // cold start would spend minutes stabilizing on every single wafer. The
    // chamber therefore initialises at this temperature and keeps the
    // temperature loop closed whenever it is not faulted.
    double idle_chuck_setpoint_k = 338.15;
    // Initial bearing wear, 0..1. Lets a run start with an already-aged pump.
    double initial_pump_wear = 0.0;

    static ChamberConfig from_config(const fabsim::Config& cfg, const std::string& equipment_id);
};

class Chamber {
public:
    // The chamber derives its sensor noise streams from `rng`, labelled by
    // equipment id and sensor name, so two chambers in one run have
    // independent noise and adding a third does not disturb the first two.
    Chamber(const ChamberConfig& cfg, const fabsim::Rng& rng);

    const std::string& equipment_id() const { return cfg_.equipment_id; }
    fabsim::ModuleType module_type() const { return cfg_.module_type; }
    ChamberPhase phase() const { return phase_; }
    const ChamberConfig& config() const { return cfg_; }

    // --- commands, issued by the tool or by FabControl -------------------
    void request_pumpdown();
    void request_vent();
    // Starts a recipe. The recipe must outlive the run; the chamber keeps a
    // pointer, which is why a tool owns its recipes. Throws
    // std::invalid_argument if the chamber is not at base pressure or the
    // recipe has no steps.
    void start_recipe(const Recipe& recipe, const std::string& wafer_id);
    void abort_recipe(const std::string& reason);
    // Hands the wafer back: called when transport has physically removed it.
    // Until this is called the chamber still reports the wafer as present, so
    // a scheduler cannot dispatch new work into a module that is still
    // occupied. Throws std::logic_error if the recipe has not finished, since
    // removing a wafer mid-process is not a thing that can happen.
    void release_wafer();

    // --- simulation ------------------------------------------------------
    // Advances every model, both control loops and the phase logic by dt_s.
    // Faults are applied from `faults` at sim_time_s before integration, so a
    // fault perturbs model parameters and the physics propagates it.
    void step(double dt_s, double sim_time_s, const FaultInjector& faults);

    // True once the recipe has finished (or aborted). outcome() is then valid.
    bool recipe_finished() const { return recipe_finished_; }
    const ProcessOutcome& outcome() const { return outcome_; }
    const std::string& current_wafer_id() const { return wafer_id_; }
    const std::string& current_step_name() const;
    std::size_t current_step_index() const { return step_index_; }

    // --- observation -----------------------------------------------------
    // Samples every sensor and builds a schema-conformant telemetry payload.
    // Sensors that are not due to update report their held value with quality
    // "stale", so the payload always carries a full feature vector.
    fabsim::TelemetryPayload telemetry(double sim_time_s);

    // Underlying true (noise-free) model state, for tests and for the
    // dashboard's model-versus-sensor view. Not telemetry.
    double true_pressure_pa() const { return vacuum_.pressure_pa(); }
    double true_chuck_temperature_k() const { return thermal_.chuck_temperature_k(); }
    double true_wafer_temperature_k() const { return thermal_.wafer_temperature_k(); }
    double valve_position() const { return valve_position_; }
    double heater_power_w() const { return heater_power_w_; }
    double delivered_rf_w() const { return rf_.delivered_power_w(); }
    double pump_wear() const { return pump_.wear_state(); }
    bool pressure_loop_saturated() const { return pressure_pi_.saturated(); }

    // Cumulative utilization: the fraction of elapsed simulated time this
    // chamber has spent in Stabilizing or Processing.
    double utilization() const;
    double busy_time_s() const { return busy_time_s_; }
    double elapsed_time_s() const { return elapsed_time_s_; }
    std::int64_t wafers_processed() const { return wafers_processed_; }

    // Names of the limits currently violated. Empty when healthy.
    const std::vector<std::string>& active_limit_violations() const { return violations_; }

private:
    void build_sensors(const fabsim::Rng& rng);
    void hold_idle_temperature(double dt_s);
    void apply_faults(double sim_time_s, const FaultInjector& faults);
    void advance_recipe(double dt_s);
    void check_limits();
    void finish_recipe(bool completed, const std::string& abort_reason);
    const RecipeStep& active_step() const;
    double pump_load() const;

    ChamberConfig cfg_;
    VacuumModel vacuum_;
    ThermalModel thermal_;
    MfcModel mfc_;
    RfModel rf_;
    RateModel rate_;
    PumpHealthModel pump_;
    RateIntegrator integrator_;
    PiController pressure_pi_;
    PiController temperature_pi_;

    ChamberPhase phase_ = ChamberPhase::AtAtmosphere;
    const Recipe* recipe_ = nullptr;
    std::string wafer_id_;
    std::size_t step_index_ = 0;
    double step_elapsed_s_ = 0.0;
    double step_stabilize_s_ = 0.0;
    bool step_stabilized_ = false;
    bool recipe_finished_ = false;
    ProcessOutcome outcome_;

    double valve_position_ = 1.0;
    // Signed: positive heats, negative cools. Reported as esc_thermal_power.
    double heater_power_w_ = 0.0;
    double he_pressure_pa_ = 0.0;
    // Throttle-hunting fault state. The amplitude comes from the fault
    // magnitude; the period is fixed at a value slow enough to be visible in
    // 0.1 s pressure telemetry and fast enough to average out over a recipe
    // step, which is the regime in which valve hunting is genuinely hard to
    // spot from pressure alone.
    double throttle_oscillation_amplitude_ = 0.0;
    double throttle_oscillation_period_s_ = 4.0;
    double throttle_oscillation_phase_s_ = 0.0;

    double busy_time_s_ = 0.0;
    double elapsed_time_s_ = 0.0;
    std::int64_t wafers_processed_ = 0;
    std::vector<std::string> violations_;

    std::vector<Sensor> sensors_;
    // Index into sensors_ for the readings the chamber needs by name.
    std::size_t idx_pressure_ = 0;
};

}  // namespace fabtwin

#endif  // FABTWIN_CHAMBER_HPP
