#include "fabtwin/robot.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "fabsim/logging.hpp"

namespace fabtwin {
namespace {

constexpr const char* kComponent = "fabtwin.transport";

[[noreturn]] void bad_arg(const std::string& msg) {
    throw std::invalid_argument("fabtwin/robot: " + msg);
}

[[noreturn]] void bad_state(const std::string& msg) {
    throw std::logic_error("fabtwin/robot: " + msg);
}

}  // namespace

const char* to_string(RobotState s) {
    switch (s) {
        case RobotState::Idle: return "idle";
        case RobotState::Moving: return "moving";
    }
    bad_arg("unknown RobotState value");
}

const char* to_string(LoadlockState s) {
    switch (s) {
        case LoadlockState::AtAtmosphere: return "at_atmosphere";
        case LoadlockState::PumpingDown: return "pumping_down";
        case LoadlockState::AtVacuum: return "at_vacuum";
        case LoadlockState::Venting: return "venting";
        case LoadlockState::Cycling: return "cycling";
    }
    bad_arg("unknown LoadlockState value");
}

// ---------------------------------------------------------------------------
// Robot
// ---------------------------------------------------------------------------

Robot::Robot(const RobotConfig& cfg, const fabsim::Rng& rng)
    : cfg_(cfg), rng_(rng.derive(cfg.equipment_id)) {
    if (!fabsim::is_valid_identifier(cfg_.equipment_id)) {
        bad_arg("equipment_id '" + cfg_.equipment_id + "' is not a valid schema identifier");
    }
    if (cfg_.base_move_s <= 0.0) bad_arg("base_move_s must be positive");
}

void Robot::begin_move(const std::string& from, const std::string& to, double slowdown) {
    if (state_ != RobotState::Idle) {
        bad_state("begin_move called while the robot is already moving " + from_ + " -> " + to_);
    }
    if (from.empty() || to.empty()) bad_arg("a move needs both a source and a destination");

    const double nominal = cfg_.base_move_s + cfg_.align_s;
    // Jitter is multiplicative and clamped so a move can never take a
    // non-positive or absurd amount of time, however the tail of the normal
    // distribution falls.
    const double jitter = std::clamp(1.0 + rng_.normal(0.0, cfg_.move_time_jitter_rel), 0.8, 1.3);
    const double factor = 1.0 + std::max(0.0, slowdown);
    last_duration_s_ = nominal * jitter * factor;
    remaining_s_ = last_duration_s_;
    progress_s_ = 0.0;
    from_ = from;
    to_ = to;
    state_ = RobotState::Moving;
}

bool Robot::step(double dt_s) {
    if (dt_s <= 0.0) bad_arg("dt_s must be positive");
    elapsed_s_ += dt_s;
    if (state_ != RobotState::Moving) return false;

    busy_s_ += dt_s;
    remaining_s_ -= dt_s;
    progress_s_ += dt_s;
    if (remaining_s_ > 1e-12) return false;

    remaining_s_ = 0.0;
    state_ = RobotState::Idle;
    ++moves_;
    LOG_TRACE(kComponent, "move complete", fabsim::field("robot", cfg_.equipment_id),
              fabsim::field("from", from_), fabsim::field("to", to_),
              fabsim::field("duration_s", last_duration_s_));
    return true;
}

double Robot::utilization() const {
    if (elapsed_s_ <= 0.0) return 0.0;
    return busy_s_ / elapsed_s_;
}

double Robot::noisy(double value, double sigma) {
    return sigma > 0.0 ? value + rng_.normal(0.0, sigma) : value;
}

fabsim::TelemetryPayload Robot::telemetry(double sim_time_s) {
    (void)sim_time_s;
    fabsim::TelemetryPayload p;
    p.module_type = fabsim::ModuleType::WaferRobot;
    if (state_ == RobotState::Moving) p.recipe_step = from_ + "->" + to_;

    // Arm extension follows a raised-cosine profile across the move, which is
    // what a trapezoidal-velocity move looks like in position. It is reported
    // as a position, not derived from a dynamics model.
    double extension_mm = 0.0;
    double current_a = 0.15;  // holding current when idle
    if (state_ == RobotState::Moving && last_duration_s_ > 0.0) {
        const double u = std::clamp(progress_s_ / last_duration_s_, 0.0, 1.0);
        extension_mm = cfg_.arm_extension_mm * 0.5 *
                       (1.0 - std::cos(2.0 * 3.14159265358979323846 * u));
        // Current peaks during acceleration and deceleration, i.e. at the ends.
        const double accel_shape = std::fabs(std::cos(2.0 * 3.14159265358979323846 * u));
        current_a = 0.3 + (cfg_.max_motor_current_a - 0.3) * accel_shape;
    }

    p.sensors.push_back({"robot_arm_extension", std::max(0.0, noisy(extension_mm, 0.15)), "mm",
                         fabsim::SensorQuality::Good});
    p.sensors.push_back({"robot_motor_current", std::max(0.0, noisy(current_a, 0.01)), "A",
                         fabsim::SensorQuality::Good});
    p.sensors.push_back({"robot_moves_completed", static_cast<double>(moves_), "count",
                         fabsim::SensorQuality::Good});
    p.sensors.push_back({"robot_utilization", utilization(), "ratio",
                         fabsim::SensorQuality::Good});
    return p;
}

// ---------------------------------------------------------------------------
// Loadlock
// ---------------------------------------------------------------------------

namespace {

VacuumConfig loadlock_vacuum_config(const LoadlockConfig& cfg) {
    VacuumConfig v;
    v.chamber_volume_m3 = cfg.volume_m3;
    v.rough_speed_m3_s = cfg.rough_speed_m3_s;
    // A load lock has no turbomolecular pump: it only needs to reach a
    // transfer pressure, not a process base pressure. Modelled by setting the
    // crossover below the transfer threshold so the roughing branch is the one
    // that runs, and by giving the (nominal) turbo stage a modest speed.
    v.crossover_pa = 1.0e-3;
    v.turbo_speed_m3_s = cfg.rough_speed_m3_s;
    v.base_pressure_pa = 1.0e-4;
    v.valve_max_conductance_m3_s = cfg.rough_speed_m3_s * 4.0;
    v.leak_rate_pa_m3_s = 1.0e-6;
    return v;
}

}  // namespace

Loadlock::Loadlock(const LoadlockConfig& cfg, const fabsim::Rng& rng)
    : cfg_(cfg), rng_(rng.derive(cfg.equipment_id)), vacuum_(loadlock_vacuum_config(cfg)) {
    if (!fabsim::is_valid_identifier(cfg_.equipment_id)) {
        bad_arg("equipment_id '" + cfg_.equipment_id + "' is not a valid schema identifier");
    }
    if (cfg_.volume_m3 <= 0.0) bad_arg("volume_m3 must be positive");
    vacuum_.set_pressure_pa(kAtmospherePa);
}

void Loadlock::load_wafer(const std::string& wafer_id) {
    if (state_ != LoadlockState::AtAtmosphere) {
        bad_state("cannot load " + wafer_id + " into " + cfg_.equipment_id + ": it is " +
                  to_string(state_));
    }
    if (occupied()) {
        bad_state(cfg_.equipment_id + " already holds " + occupant_);
    }
    occupant_ = wafer_id;
    after_cycle_ = LoadlockState::PumpingDown;
    state_ = LoadlockState::Cycling;
    door_remaining_s_ = cfg_.door_cycle_s;
}

void Loadlock::release_to_vacuum() {
    if (state_ != LoadlockState::AtVacuum) {
        bad_state("cannot release from " + cfg_.equipment_id + " to vacuum: it is " +
                  to_string(state_));
    }
    if (!occupied()) bad_state(cfg_.equipment_id + " has no wafer to release");
    occupant_.clear();
    // The lock stays at vacuum, ready to accept a processed wafer. It only
    // vents once it is holding one.
}

void Loadlock::accept_from_vacuum(const std::string& wafer_id) {
    if (state_ != LoadlockState::AtVacuum) {
        bad_state("cannot accept " + wafer_id + " into " + cfg_.equipment_id + ": it is " +
                  to_string(state_));
    }
    if (occupied()) bad_state(cfg_.equipment_id + " already holds " + occupant_);
    occupant_ = wafer_id;
    after_cycle_ = LoadlockState::Venting;
    state_ = LoadlockState::Cycling;
    door_remaining_s_ = cfg_.door_cycle_s;
}

void Loadlock::release_to_atmosphere() {
    if (state_ != LoadlockState::AtAtmosphere) {
        bad_state("cannot release from " + cfg_.equipment_id + " to atmosphere: it is " +
                  to_string(state_));
    }
    if (!occupied()) bad_state(cfg_.equipment_id + " has no wafer to release");
    occupant_.clear();
    cycles_ += 1.0;
}

void Loadlock::step(double dt_s, double extra_leak_pa_m3_s) {
    if (dt_s <= 0.0) bad_arg("dt_s must be positive");
    vacuum_.set_extra_leak_pa_m3_s(std::max(0.0, extra_leak_pa_m3_s));

    switch (state_) {
        case LoadlockState::Cycling:
            door_remaining_s_ -= dt_s;
            if (door_remaining_s_ <= 1e-12) {
                door_remaining_s_ = 0.0;
                state_ = after_cycle_;
            }
            return;

        case LoadlockState::PumpingDown:
            vacuum_.step(dt_s, 0.0, 1.0);
            if (vacuum_.pressure_pa() <= cfg_.vacuum_threshold_pa) {
                state_ = LoadlockState::AtVacuum;
            }
            return;

        case LoadlockState::Venting:
            vacuum_.vent_step(dt_s, cfg_.vent_conductance_m3_s);
            if (vacuum_.pressure_pa() >= cfg_.atmosphere_threshold_pa) {
                state_ = LoadlockState::AtAtmosphere;
            }
            return;

        case LoadlockState::AtVacuum:
            // Hold under vacuum. The leak and the pump both keep acting, which
            // is how a leak fault shows up as a rising hold pressure.
            vacuum_.step(dt_s, 0.0, 1.0);
            return;

        case LoadlockState::AtAtmosphere:
            return;
    }
}

fabsim::TelemetryPayload Loadlock::telemetry(double sim_time_s) {
    (void)sim_time_s;
    fabsim::TelemetryPayload p;
    p.module_type = fabsim::ModuleType::VacuumSystem;
    p.recipe_step = to_string(state_);
    if (occupied()) p.wafer_id = occupant_;

    const double noise = rng_.normal(0.0, 1.0);
    const double pressure = std::max(0.0, vacuum_.pressure_pa() *
                                              (1.0 + 0.004 * noise) + 0.002 * noise);
    p.sensors.push_back({"loadlock_pressure", pressure, "Pa", fabsim::SensorQuality::Good});
    p.sensors.push_back({"loadlock_occupied", occupied() ? 1.0 : 0.0, "count",
                         fabsim::SensorQuality::Good});
    p.sensors.push_back({"loadlock_cycles", cycles_, "count", fabsim::SensorQuality::Good});
    return p;
}

}  // namespace fabtwin
