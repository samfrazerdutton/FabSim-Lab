#include "fabtwin/chamber.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "fabsim/logging.hpp"

namespace fabtwin {
namespace {

constexpr const char* kComponent = "fabtwin.chamber";

[[noreturn]] void bad_arg(const std::string& msg) {
    throw std::invalid_argument("fabtwin/chamber: " + msg);
}

// Sensor layout. The order here is the order in the telemetry payload, and it
// is stable across a run so a consumer can build a fixed-length feature
// vector by position as well as by name.
enum SensorIndex : std::size_t {
    kChamberPressure = 0,
    kThrottleValvePosition,
    kGasFlowTotal,
    kChuckTemperature,
    kWaferTemperatureVirtual,
    kEscThermalPower,
    kRfForwardPower,
    kRfReflectedPower,
    kHeBacksidePressure,
    kPumpVibrationRms,
    kPumpRotorSpeed,
    kPumpMotorCurrent,
    kSensorCount,
};

}  // namespace

const char* to_string(ChamberPhase p) {
    switch (p) {
        case ChamberPhase::AtAtmosphere: return "at_atmosphere";
        case ChamberPhase::PumpingDown: return "pumping_down";
        case ChamberPhase::AtBasePressure: return "at_base_pressure";
        case ChamberPhase::Stabilizing: return "stabilizing";
        case ChamberPhase::Processing: return "processing";
        case ChamberPhase::Venting: return "venting";
        case ChamberPhase::Faulted: return "faulted";
    }
    bad_arg("unknown ChamberPhase value");
}

// ---------------------------------------------------------------------------
// Recipe
// ---------------------------------------------------------------------------

double Recipe::nominal_duration_s() const {
    double total = 0.0;
    for (const auto& s : steps)
        total += s.duration_s;
    return total;
}

Recipe Recipe::from_config(const fabsim::Config& cfg) {
    Recipe r;
    r.id = cfg.require_string("id");
    r.target_thickness_nm = cfg.number("target_thickness_nm", 500.0);
    r.spec_thickness_tolerance_pct = cfg.number("spec_thickness_tolerance_pct", 3.0);
    r.spec_nonuniformity_pct = cfg.number("spec_nonuniformity_pct", 2.5);

    const fabsim::Json& steps = cfg.require_value("steps");
    if (!steps.is_array() || steps.size() == 0) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): recipe '" + r.id +
                                  "' needs a non-empty steps array");
    }
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const fabsim::Json& s = steps[i];
        if (!s.is_object()) {
            throw fabsim::ConfigError("config (" + cfg.origin() + "): recipe '" + r.id + "' step " +
                                      std::to_string(i) + " must be an object");
        }
        RecipeStep step;
        step.name = s.string_or("name", "step" + std::to_string(i));
        step.duration_s = s.number_or("duration_s", 30.0);
        step.pressure_target_pa = s.number_or("pressure_target_pa", 2.67);
        step.gas_flow_sccm = s.number_or("gas_flow_sccm", 200.0);
        step.rf_power_w = s.number_or("rf_power_w", 1500.0);
        step.chuck_setpoint_k = s.number_or("chuck_setpoint_k", 338.15);
        step.he_pressure_pa = s.number_or("he_pressure_pa", 1333.0);
        step.plasma_on = s.bool_or("plasma_on", true);
        step.max_stabilize_s = s.number_or("max_stabilize_s", 25.0);
        if (step.duration_s <= 0.0) {
            throw fabsim::ConfigError("config (" + cfg.origin() + "): recipe '" + r.id +
                                      "' step '" + step.name + "' needs a positive duration_s");
        }
        if (step.pressure_target_pa <= 0.0) {
            throw fabsim::ConfigError("config (" + cfg.origin() + "): recipe '" + r.id +
                                      "' step '" + step.name +
                                      "' needs a positive pressure_target_pa");
        }
        r.steps.push_back(step);
    }
    return r;
}

// ---------------------------------------------------------------------------
// ChamberConfig
// ---------------------------------------------------------------------------

ChamberConfig ChamberConfig::from_config(const fabsim::Config& cfg,
                                         const std::string& equipment_id) {
    ChamberConfig c;
    c.equipment_id = equipment_id;

    const std::string module = cfg.string("module_type", "plasma_etch");
    if (module == "plasma_etch") {
        c.module_type = fabsim::ModuleType::PlasmaEtch;
    } else if (module == "deposition") {
        c.module_type = fabsim::ModuleType::Deposition;
    } else {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): module_type '" + module +
                                  "' must be plasma_etch or deposition for a process chamber");
    }

    c.vacuum.chamber_volume_m3 = cfg.number("vacuum.chamber_volume_m3", c.vacuum.chamber_volume_m3);
    c.vacuum.turbo_speed_m3_s = cfg.number("vacuum.turbo_speed_m3_s", c.vacuum.turbo_speed_m3_s);
    c.vacuum.rough_speed_m3_s = cfg.number("vacuum.rough_speed_m3_s", c.vacuum.rough_speed_m3_s);
    c.vacuum.crossover_pa = cfg.number("vacuum.crossover_pa", c.vacuum.crossover_pa);
    c.vacuum.base_pressure_pa = cfg.number("vacuum.base_pressure_pa", c.vacuum.base_pressure_pa);
    c.vacuum.valve_max_conductance_m3_s =
        cfg.number("vacuum.valve_max_conductance_m3_s", c.vacuum.valve_max_conductance_m3_s);
    c.vacuum.leak_rate_pa_m3_s = cfg.number("vacuum.leak_rate_pa_m3_s", c.vacuum.leak_rate_pa_m3_s);

    c.thermal.coolant_temperature_k =
        cfg.number("thermal.coolant_temperature_k", c.thermal.coolant_temperature_k);
    c.thermal.wall_temperature_k =
        cfg.number("thermal.wall_temperature_k", c.thermal.wall_temperature_k);
    c.thermal.coolant_coupling_w_k =
        cfg.number("thermal.coolant_coupling_w_k", c.thermal.coolant_coupling_w_k);
    c.thermal.plasma_coupling_fraction =
        cfg.number("thermal.plasma_coupling_fraction", c.thermal.plasma_coupling_fraction);

    c.mfc.max_flow_sccm = cfg.number("mfc.max_flow_sccm", c.mfc.max_flow_sccm);
    c.rf.max_power_w = cfg.number("rf.max_power_w", c.rf.max_power_w);

    c.rate.reference_rate_nm_min =
        cfg.number("rate.reference_rate_nm_min", c.rate.reference_rate_nm_min);
    c.rate.radial_zones = static_cast<std::size_t>(
        cfg.integer("rate.radial_zones", static_cast<std::int64_t>(c.rate.radial_zones)));
    if (c.rate.radial_zones < 2 || c.rate.radial_zones > 64) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): rate.radial_zones must be 2..64");
    }

    c.pump.nominal_rotor_rpm = cfg.number("pump.nominal_rotor_rpm", c.pump.nominal_rotor_rpm);
    c.initial_pump_wear = cfg.number("initial_pump_wear", 0.0);
    if (c.initial_pump_wear < 0.0 || c.initial_pump_wear > 1.0) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): initial_pump_wear must be 0..1");
    }

    c.limits.max_pressure_during_plasma_pa =
        cfg.number("limits.max_pressure_during_plasma_pa", c.limits.max_pressure_during_plasma_pa);
    c.limits.max_chuck_temperature_k =
        cfg.number("limits.max_chuck_temperature_k", c.limits.max_chuck_temperature_k);
    c.limits.max_wafer_temperature_k =
        cfg.number("limits.max_wafer_temperature_k", c.limits.max_wafer_temperature_k);
    c.limits.max_vibration_rms_m_s2 =
        cfg.number("limits.max_vibration_rms_m_s2", c.limits.max_vibration_rms_m_s2);

    c.base_pressure_threshold_pa =
        cfg.number("base_pressure_threshold_pa", c.base_pressure_threshold_pa);
    return c;
}

// ---------------------------------------------------------------------------
// Chamber
// ---------------------------------------------------------------------------

Chamber::Chamber(const ChamberConfig& cfg, const fabsim::Rng& rng)
      : cfg_(cfg),
        vacuum_(cfg.vacuum),
        thermal_(cfg.thermal),
        mfc_(cfg.mfc),
        rf_(cfg.rf),
        rate_(cfg.rate),
        pump_(cfg.pump),
        integrator_(cfg.rate.radial_zones),
        pressure_pi_(cfg.pressure_loop),
        temperature_pi_(cfg.temperature_loop) {
    if (!fabsim::is_valid_identifier(cfg_.equipment_id)) {
        bad_arg("equipment_id '" + cfg_.equipment_id + "' is not a valid schema identifier");
    }
    pump_.set_wear_state(cfg_.initial_pump_wear);
    // Start at the idle chuck temperature rather than at the coolant
    // temperature: see ChamberConfig::idle_chuck_setpoint_k.
    thermal_.set_temperatures_k(cfg_.idle_chuck_setpoint_k, cfg_.idle_chuck_setpoint_k);
    temperature_pi_.preload(cfg_.thermal.coolant_coupling_w_k *
                            (cfg_.idle_chuck_setpoint_k - cfg_.thermal.coolant_temperature_k));
    build_sensors(rng);
    idx_pressure_ = kChamberPressure;
}

void Chamber::build_sensors(const fabsim::Rng& rng) {
    sensors_.clear();
    sensors_.reserve(kSensorCount);

    auto add = [&](const SensorConfig& sc) {
        sensors_.emplace_back(sc, rng, cfg_.equipment_id + "." + sc.name);
    };

    // Noise, bias and resolution figures below are representative of the class
    // of instrument, not of a specific part number.
    SensorConfig s;

    // Capacitance manometer: percent-of-reading noise dominates, with a small
    // absolute floor.
    s = {};
    s.name = "chamber_pressure";
    s.unit = "Pa";
    s.noise_abs = 2.0e-3;
    s.noise_rel = 0.004;
    s.resolution = 1.0e-3;
    s.sample_interval_s = 0.1;
    add(s);

    s = {};
    s.name = "throttle_valve_position";
    s.unit = "ratio";
    s.noise_abs = 0.0015;
    s.resolution = 0.001;
    s.sample_interval_s = 0.2;
    add(s);

    s = {};
    s.name = "gas_flow_total";
    s.unit = "sccm";
    s.noise_abs = 0.25;
    s.noise_rel = 0.003;
    s.resolution = 0.1;
    s.sample_interval_s = 0.2;
    add(s);

    // Chuck thermocouple / RTD: slow, quantized to 0.1 K.
    s = {};
    s.name = "chuck_temperature";
    s.unit = "K";
    s.noise_abs = 0.08;
    s.resolution = 0.1;
    s.sample_interval_s = 0.5;
    add(s);

    // Wafer temperature is a VIRTUAL sensor: a production tool does not
    // measure it directly during processing. It is published because virtual
    // metrology is a real industrial practice and because downstream models
    // need it, but it is named so no one mistakes it for an instrument.
    s = {};
    s.name = "wafer_temperature_virtual";
    s.unit = "K";
    s.noise_abs = 0.4;
    s.resolution = 0.1;
    s.sample_interval_s = 0.5;
    add(s);

    // Signed: positive is heating, negative is active chiller cooling. Named
    // for the actuator rather than for a heater, because it is both.
    s = {};
    s.name = "esc_thermal_power";
    s.unit = "W";
    s.noise_abs = 1.5;
    s.resolution = 1.0;
    s.sample_interval_s = 0.5;
    s.clamp_non_negative = false;
    add(s);

    s = {};
    s.name = "rf_forward_power";
    s.unit = "W";
    s.noise_abs = 2.0;
    s.noise_rel = 0.002;
    s.resolution = 1.0;
    s.sample_interval_s = 0.1;
    add(s);

    s = {};
    s.name = "rf_reflected_power";
    s.unit = "W";
    s.noise_abs = 0.8;
    s.noise_rel = 0.01;
    s.resolution = 0.5;
    s.sample_interval_s = 0.1;
    add(s);

    s = {};
    s.name = "he_backside_pressure";
    s.unit = "Pa";
    s.noise_abs = 6.0;
    s.resolution = 1.0;
    s.sample_interval_s = 0.5;
    add(s);

    s = {};
    s.name = "pump_vibration_rms";
    s.unit = "m_s2";
    s.noise_abs = 0.02;
    s.noise_rel = 0.03;
    s.resolution = 0.01;
    s.sample_interval_s = 1.0;
    add(s);

    s = {};
    s.name = "pump_rotor_speed";
    s.unit = "rpm";
    s.noise_abs = 8.0;
    s.resolution = 1.0;
    s.sample_interval_s = 1.0;
    add(s);

    s = {};
    s.name = "pump_motor_current";
    s.unit = "A";
    s.noise_abs = 0.01;
    s.noise_rel = 0.005;
    s.resolution = 0.01;
    s.sample_interval_s = 1.0;
    add(s);

    if (sensors_.size() != kSensorCount) {
        bad_arg("sensor table size does not match the SensorIndex enum");
    }
}

void Chamber::request_pumpdown() {
    if (phase_ == ChamberPhase::Processing || phase_ == ChamberPhase::Stabilizing) {
        bad_arg("cannot pump down " + cfg_.equipment_id + " while a recipe is running");
    }
    if (phase_ == ChamberPhase::Faulted) {
        bad_arg("cannot pump down " + cfg_.equipment_id + " while it is faulted");
    }
    phase_ = ChamberPhase::PumpingDown;
    // Pump down with the throttle wide open and no process gas.
    mfc_.set_setpoint_sccm(0.0);
    rf_.set_setpoint_w(0.0);
    valve_position_ = 1.0;
    he_pressure_pa_ = 0.0;
    pressure_pi_.reset(1.0);
    LOG_DEBUG(kComponent, "pump-down requested", fabsim::field("chamber", cfg_.equipment_id),
              fabsim::field("pressure_pa", vacuum_.pressure_pa()));
}

void Chamber::request_vent() {
    if (phase_ == ChamberPhase::Processing || phase_ == ChamberPhase::Stabilizing) {
        bad_arg("cannot vent " + cfg_.equipment_id + " while a recipe is running");
    }
    phase_ = ChamberPhase::Venting;
    mfc_.set_setpoint_sccm(0.0);
    rf_.set_setpoint_w(0.0);
    he_pressure_pa_ = 0.0;
    LOG_DEBUG(kComponent, "vent requested", fabsim::field("chamber", cfg_.equipment_id));
}

void Chamber::start_recipe(const Recipe& recipe, const std::string& wafer_id) {
    if (recipe.steps.empty()) bad_arg("recipe '" + recipe.id + "' has no steps");
    if (phase_ != ChamberPhase::AtBasePressure) {
        bad_arg("cannot start recipe '" + recipe.id + "' on " + cfg_.equipment_id +
                ": chamber is " + to_string(phase_) + ", not at_base_pressure");
    }
    if (recipe.steps.size() > 64) bad_arg("recipe '" + recipe.id + "' has more than 64 steps");

    recipe_ = &recipe;
    wafer_id_ = wafer_id;
    step_index_ = 0;
    step_elapsed_s_ = 0.0;
    step_stabilize_s_ = 0.0;
    step_stabilized_ = false;
    recipe_finished_ = false;
    outcome_ = ProcessOutcome{};
    integrator_ = RateIntegrator(cfg_.rate.radial_zones);
    phase_ = ChamberPhase::Stabilizing;

    // Reset both loops between wafers so one wafer cannot inherit another
    // wound-up integral, then preload them near the expected operating point
    // to avoid a spurious startup transient.
    const RecipeStep& step = recipe_->steps[0];
    pressure_pi_.reset();
    const double guess_valve = 0.45;
    pressure_pi_.preload(guess_valve);
    // The temperature loop is NOT reset between wafers: the chuck is already
    // at temperature from the idle hold, and discarding that integral would
    // re-introduce the cold-start transient on every wafer.
    (void)step;

    mfc_.set_setpoint_sccm(step.gas_flow_sccm);
    rf_.set_setpoint_w(step.plasma_on ? step.rf_power_w : 0.0);
    he_pressure_pa_ = step.he_pressure_pa;

    LOG_INFO(kComponent, "recipe started", fabsim::field("chamber", cfg_.equipment_id),
             fabsim::field("recipe", recipe.id), fabsim::field("wafer", wafer_id),
             fabsim::field("steps", recipe.steps.size()));
}

void Chamber::abort_recipe(const std::string& reason) {
    if (!recipe_ || recipe_finished_) return;
    finish_recipe(false, reason.empty() ? "aborted" : reason);
}

void Chamber::release_wafer() {
    if (wafer_id_.empty()) return;
    if (!recipe_finished_) {
        throw std::logic_error("fabtwin/chamber: cannot release " + wafer_id_ + " from " +
                               cfg_.equipment_id + " while its recipe is still running");
    }
    LOG_DEBUG(kComponent, "wafer released to transport",
              fabsim::field("chamber", cfg_.equipment_id), fabsim::field("wafer", wafer_id_));
    wafer_id_.clear();
    recipe_ = nullptr;
}

const RecipeStep& Chamber::active_step() const {
    if (!recipe_ || step_index_ >= recipe_->steps.size()) {
        bad_arg("no active recipe step on " + cfg_.equipment_id);
    }
    return recipe_->steps[step_index_];
}

const std::string& Chamber::current_step_name() const {
    static const std::string kNone;
    if (!recipe_ || recipe_finished_ || step_index_ >= recipe_->steps.size()) return kNone;
    return recipe_->steps[step_index_].name;
}

double Chamber::pump_load() const {
    // Fraction of the pump maximum throughput currently being moved. Used by
    // the pump health model; a pump working harder vibrates and draws more.
    const double q = mfc_.delivered_flow_sccm() * kPaM3PerSecPerSccm;
    const double q_max = cfg_.mfc.max_flow_sccm * kPaM3PerSecPerSccm;
    if (q_max <= 0.0) return 0.0;
    return std::clamp(q / q_max, 0.0, 1.0);
}

void Chamber::apply_faults(double sim_time_s, const FaultInjector& faults) {
    const std::string& id = cfg_.equipment_id;

    // Heater degradation: fractional efficiency loss.
    const double heater_loss = faults.applied(FaultKind::HeaterDegradation, id, sim_time_s);
    thermal_.set_heater_efficiency(1.0 - heater_loss);

    // Chamber leak: additional throughput in Pa m^3/s.
    vacuum_.set_extra_leak_pa_m3_s(faults.applied(FaultKind::ChamberLeak, id, sim_time_s));

    // MFC calibration drift: delivered flow relative to indicated.
    const double mfc_drift = faults.applied(FaultKind::MfcCalibrationDrift, id, sim_time_s);
    mfc_.set_calibration_factor(1.0 - mfc_drift);

    // Pump bearing wear, added to whatever wear the run started with.
    const double wear = faults.applied(FaultKind::PumpBearingWear, id, sim_time_s);
    pump_.set_wear_state(cfg_.initial_pump_wear + wear);

    // RF match degradation: the reflection the match can settle to.
    const double match_loss = faults.applied(FaultKind::MatchNetworkDegradation, id, sim_time_s);
    rf_.set_residual_reflection(cfg_.rf.residual_reflection + match_loss);

    // Throttle hunting: magnitude is the valve-position amplitude (0..1).
    throttle_oscillation_amplitude_ =
        std::clamp(faults.applied(FaultKind::ThrottleOscillation, id, sim_time_s), 0.0, 0.5);

    // Sensor degradation, per sensor. magnitude is interpreted as the extra
    // bias in the sensor's own unit; the noise multiplier scales with it.
    for (auto& sensor : sensors_) {
        const double bias =
            faults.applied_to_target(FaultKind::SensorDegradation, id, sensor.name(), sim_time_s);
        if (bias != 0.0) {
            sensor.set_degradation(
                1.0 + 2.0 * std::fabs(bias) / std::max(1e-9, std::fabs(bias) + 1.0), bias);
        } else {
            sensor.set_degradation(1.0, 0.0);
        }
    }
}

void Chamber::step(double dt_s, double sim_time_s, const FaultInjector& faults) {
    if (dt_s <= 0.0) bad_arg("dt_s must be positive");

    apply_faults(sim_time_s, faults);
    elapsed_time_s_ += dt_s;
    if (phase_ == ChamberPhase::Stabilizing || phase_ == ChamberPhase::Processing) {
        busy_time_s_ += dt_s;
    }

    switch (phase_) {
        case ChamberPhase::Venting: {
            vacuum_.vent_step(dt_s);
            mfc_.step(dt_s);
            rf_.step(dt_s);
            thermal_.step(dt_s, 0.0, 0.0, 0.0);
            if (vacuum_.pressure_pa() >= cfg_.vented_threshold_pa) {
                phase_ = ChamberPhase::AtAtmosphere;
                LOG_DEBUG(kComponent, "vent complete", fabsim::field("chamber", cfg_.equipment_id));
            }
            return;
        }

        case ChamberPhase::AtAtmosphere: {
            // Idle at atmosphere. The chuck is still held at its idle
            // temperature: a tool that is merely vented has not been shut down.
            mfc_.step(dt_s);
            rf_.step(dt_s);
            hold_idle_temperature(dt_s);
            return;
        }

        case ChamberPhase::PumpingDown: {
            valve_position_ = 1.0;
            mfc_.step(dt_s);
            rf_.step(dt_s);
            vacuum_.step(dt_s, mfc_.delivered_flow_sccm(), valve_position_);
            hold_idle_temperature(dt_s);
            if (vacuum_.pressure_pa() <= cfg_.base_pressure_threshold_pa) {
                phase_ = ChamberPhase::AtBasePressure;
                LOG_DEBUG(kComponent, "at base pressure",
                          fabsim::field("chamber", cfg_.equipment_id),
                          fabsim::field("pressure_pa", vacuum_.pressure_pa()));
            }
            check_limits();
            return;
        }

        case ChamberPhase::AtBasePressure: {
            // Hold under vacuum with the throttle open and no process gas.
            valve_position_ = 1.0;
            mfc_.step(dt_s);
            rf_.step(dt_s);
            vacuum_.step(dt_s, mfc_.delivered_flow_sccm(), valve_position_);
            hold_idle_temperature(dt_s);
            check_limits();
            return;
        }

        case ChamberPhase::Stabilizing:
        case ChamberPhase::Processing: {
            advance_recipe(dt_s);
            check_limits();
            return;
        }

        case ChamberPhase::Faulted: {
            // A faulted chamber keeps pumping and cooling but runs no process.
            // Recovery is FabControl's decision, not the chamber's.
            mfc_.set_setpoint_sccm(0.0);
            rf_.set_setpoint_w(0.0);
            he_pressure_pa_ = 0.0;
            valve_position_ = 1.0;
            heater_power_w_ = 0.0;
            mfc_.step(dt_s);
            rf_.step(dt_s);
            vacuum_.step(dt_s, mfc_.delivered_flow_sccm(), valve_position_);
            thermal_.step(dt_s, 0.0, 0.0, 0.0);
            return;
        }
    }
}

void Chamber::hold_idle_temperature(double dt_s) {
    // No wafer, so no backside helium and no plasma load: the only path is
    // heater against coolant.
    heater_power_w_ =
        temperature_pi_.update(cfg_.idle_chuck_setpoint_k, thermal_.chuck_temperature_k(), dt_s);
    thermal_.step(dt_s, heater_power_w_, 0.0, 0.0);
}

void Chamber::advance_recipe(double dt_s) {
    const RecipeStep& step = active_step();

    // --- pressure loop: throttle valve position ---------------------------
    double valve_cmd = pressure_pi_.update(step.pressure_target_pa, vacuum_.pressure_pa(), dt_s);

    // A throttle-oscillation fault makes the valve hunt around its command.
    // Applied to the actuator, so pressure oscillates for a physical reason
    // and the oscillation propagates into rate and uniformity.
    if (throttle_oscillation_amplitude_ > 0.0) {
        throttle_oscillation_phase_s_ += dt_s;
        const double omega = 2.0 * 3.14159265358979323846 / throttle_oscillation_period_s_;
        valve_cmd +=
            throttle_oscillation_amplitude_ * std::sin(omega * throttle_oscillation_phase_s_);
        valve_cmd = std::clamp(valve_cmd, 0.0, 1.0);
    }
    valve_position_ = valve_cmd;

    // --- temperature loop: heater power ----------------------------------
    heater_power_w_ =
        temperature_pi_.update(step.chuck_setpoint_k, thermal_.chuck_temperature_k(), dt_s);

    // --- integrate the plant ---------------------------------------------
    mfc_.step(dt_s);
    rf_.step(dt_s);
    vacuum_.step(dt_s, mfc_.delivered_flow_sccm(), valve_position_);
    thermal_.step(dt_s, heater_power_w_, rf_.delivered_power_w(), he_pressure_pa_);

    // --- stabilization gate ----------------------------------------------
    if (phase_ == ChamberPhase::Stabilizing) {
        step_stabilize_s_ += dt_s;
        const bool pressure_ok = pressure_pi_.settled();
        const bool temperature_ok =
            std::fabs(thermal_.chuck_temperature_k() - step.chuck_setpoint_k) <= 1.0;
        const bool rf_ok = !step.plasma_on || rf_.is_settled();
        if (pressure_ok && temperature_ok && rf_ok) {
            phase_ = ChamberPhase::Processing;
            step_stabilized_ = true;
        } else if (step_stabilize_s_ >= step.max_stabilize_s) {
            // Proceed anyway, and record that we did. A real tool with a loose
            // spec does this; hiding it would hide the earliest symptom of a
            // slow drift.
            phase_ = ChamberPhase::Processing;
            step_stabilized_ = false;
            outcome_.stabilization_timeout = true;
            LOG_WARN(kComponent, "recipe step proceeded without stabilizing",
                     fabsim::field("chamber", cfg_.equipment_id), fabsim::field("step", step.name),
                     fabsim::field("pressure_error_pa", pressure_pi_.last_error()),
                     fabsim::field("chuck_error_k",
                                   thermal_.chuck_temperature_k() - step.chuck_setpoint_k));
        }
        return;  // stabilization time does not etch
    }

    // --- processing: accumulate material ---------------------------------
    step_elapsed_s_ += dt_s;
    if (step.plasma_on) {
        const RateProfile p = rate_.profile(thermal_.wafer_temperature_k(), rf_.delivered_power_w(),
                                            mfc_.delivered_flow_sccm(), vacuum_.pressure_pa());
        integrator_.accumulate(p, dt_s);
    }
    outcome_.processing_time_s += dt_s;

    if (step_elapsed_s_ + 1e-12 >= step.duration_s) {
        ++step_index_;
        step_elapsed_s_ = 0.0;
        step_stabilize_s_ = 0.0;
        if (step_index_ >= recipe_->steps.size()) {
            finish_recipe(true, "");
            return;
        }
        // Set up the next step and re-enter stabilization.
        const RecipeStep& next = recipe_->steps[step_index_];
        mfc_.set_setpoint_sccm(next.gas_flow_sccm);
        rf_.set_setpoint_w(next.plasma_on ? next.rf_power_w : 0.0);
        he_pressure_pa_ = next.he_pressure_pa;
        phase_ = ChamberPhase::Stabilizing;
    }
}

void Chamber::finish_recipe(bool completed, const std::string& abort_reason) {
    outcome_.completed = completed;
    outcome_.abort_reason = abort_reason;
    outcome_.mean_thickness_nm = integrator_.mean_thickness_nm();
    outcome_.nonuniformity_pct = integrator_.nonuniformity_pct();
    outcome_.zone_thickness_nm = integrator_.zone_thickness_nm();

    const double target = recipe_ ? recipe_->target_thickness_nm : 0.0;
    outcome_.mean_deviation_pct =
        (target > 0.0) ? 100.0 * (outcome_.mean_thickness_nm - target) / target : 0.0;
    const double tol = recipe_ ? recipe_->spec_thickness_tolerance_pct : 0.0;
    const double uni_spec = recipe_ ? recipe_->spec_nonuniformity_pct : 0.0;
    outcome_.within_spec = completed && std::fabs(outcome_.mean_deviation_pct) <= tol &&
                           outcome_.nonuniformity_pct <= uni_spec;

    recipe_finished_ = true;
    if (completed) ++wafers_processed_;

    // The chamber returns to holding at base pressure with no process gas.
    mfc_.set_setpoint_sccm(0.0);
    rf_.set_setpoint_w(0.0);
    he_pressure_pa_ = 0.0;
    valve_position_ = 1.0;
    if (phase_ != ChamberPhase::Faulted) phase_ = ChamberPhase::AtBasePressure;

    LOG_INFO(kComponent, completed ? "recipe complete" : "recipe aborted",
             fabsim::field("chamber", cfg_.equipment_id), fabsim::field("wafer", wafer_id_),
             fabsim::field("thickness_nm", outcome_.mean_thickness_nm),
             fabsim::field("deviation_pct", outcome_.mean_deviation_pct),
             fabsim::field("nonuniformity_pct", outcome_.nonuniformity_pct),
             fabsim::field("within_spec", outcome_.within_spec),
             fabsim::field("reason", abort_reason));
}

void Chamber::check_limits() {
    violations_.clear();
    const bool plasma_running =
        (phase_ == ChamberPhase::Processing || phase_ == ChamberPhase::Stabilizing) &&
        rf_.forward_power_w() > 1.0;

    if (plasma_running && vacuum_.pressure_pa() > cfg_.limits.max_pressure_during_plasma_pa) {
        violations_.emplace_back("max_pressure_during_plasma");
    }
    if (thermal_.chuck_temperature_k() > cfg_.limits.max_chuck_temperature_k) {
        violations_.emplace_back("max_chuck_temperature");
    }
    if (thermal_.wafer_temperature_k() > cfg_.limits.max_wafer_temperature_k) {
        violations_.emplace_back("max_wafer_temperature");
    }
    // The reflected-power interlock applies to STEADY-STATE operation only.
    // A matching network starts every setpoint change detuned by design --
    // RfConfig::untuned_reflection is 0.35, above this 0.30 limit -- and tunes
    // in over a few hundred milliseconds. Enforcing the limit during that
    // transient would trip every recipe on a healthy tool, which is exactly
    // what it did before this was fixed. The stabilization gate already
    // requires RfModel::is_settled() before the phase becomes Processing, so
    // checking only in Processing is both correct and non-vacuous: a match
    // that degrades mid-step is still caught.
    if (phase_ == ChamberPhase::Processing && rf_.forward_power_w() > 1.0 &&
        rf_.reflection_coefficient() > cfg_.limits.max_reflected_power_fraction) {
        violations_.emplace_back("max_reflected_power_fraction");
    }
    if (pump_.vibration_rms_m_s2(pump_load()) > cfg_.limits.max_vibration_rms_m_s2) {
        violations_.emplace_back("max_vibration_rms");
    }

    if (!violations_.empty() && phase_ != ChamberPhase::Faulted) {
        std::string joined;
        for (const auto& v : violations_) {
            if (!joined.empty()) joined += ",";
            joined += v;
        }
        LOG_ERROR(kComponent, "equipment limit exceeded",
                  fabsim::field("chamber", cfg_.equipment_id), fabsim::field("limits", joined));
        const bool had_recipe = recipe_ && !recipe_finished_;
        phase_ = ChamberPhase::Faulted;
        if (had_recipe) finish_recipe(false, "equipment limit exceeded: " + joined);
    }
}

double Chamber::utilization() const {
    if (elapsed_time_s_ <= 0.0) return 0.0;
    return busy_time_s_ / elapsed_time_s_;
}

fabsim::TelemetryPayload Chamber::telemetry(double sim_time_s) {
    fabsim::TelemetryPayload p;
    p.module_type = cfg_.module_type;
    p.recipe_step = current_step_name();
    if (!wafer_id_.empty() && !recipe_finished_) p.wafer_id = wafer_id_;

    const double load = pump_load();
    double truth[kSensorCount];
    truth[kChamberPressure] = vacuum_.pressure_pa();
    truth[kThrottleValvePosition] = valve_position_;
    truth[kGasFlowTotal] = mfc_.indicated_flow_sccm();
    truth[kChuckTemperature] = thermal_.chuck_temperature_k();
    truth[kWaferTemperatureVirtual] = thermal_.wafer_temperature_k();
    truth[kEscThermalPower] = heater_power_w_;
    truth[kRfForwardPower] = rf_.forward_power_w();
    truth[kRfReflectedPower] = rf_.reflected_power_w();
    truth[kHeBacksidePressure] = he_pressure_pa_;
    truth[kPumpVibrationRms] = pump_.vibration_rms_m_s2(load);
    truth[kPumpRotorSpeed] = pump_.rotor_speed_rpm(load);
    truth[kPumpMotorCurrent] = pump_.motor_current_a(load);

    p.sensors.reserve(kSensorCount);
    for (std::size_t i = 0; i < kSensorCount; ++i) {
        p.sensors.push_back(sensors_[i].sample(sim_time_s, truth[i]));
    }
    return p;
}

}  // namespace fabtwin
