// FabTwin: wafer transport -- the vacuum transfer robot and the load locks.
//
// A cluster tool moves wafers from an atmospheric carrier (FOUP) into vacuum
// through a load lock, then between the central transfer chamber and the
// process modules with a single vacuum robot. Two things about that topology
// drive everything interesting in the simulation:
//
//   * The robot is a SERIALIZED resource. One wafer moves at a time, so
//     scheduling matters and chamber utilization is not simply
//     process_time / cycle_time. This is why the tool has a scheduler rather
//     than each chamber running independently.
//   * The load lock is usually the throughput bottleneck, because it has to
//     pump down and vent for every wafer. Two load locks let one pump while
//     the other vents, which is why real tools have two and why the count is
//     configurable here.
//
// Timing figures are representative of the class of equipment, not of any
// specific tool.

#ifndef FABTWIN_ROBOT_HPP
#define FABTWIN_ROBOT_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "fabsim/config.hpp"
#include "fabsim/events.hpp"
#include "fabsim/rng.hpp"
#include "fabtwin/models.hpp"

namespace fabtwin {

struct RobotConfig {
    std::string equipment_id = "ROBOT-01";
    // Time to pick a wafer, move, and place it, excluding any station-specific
    // alignment. A real move is a trapezoidal-velocity profile; this models its
    // total duration, which is what scheduling cares about.
    double base_move_s = 3.2;
    // Added per move for the wafer-alignment pass.
    double align_s = 1.1;
    // 1-sigma move-time variation, as a fraction of the move time.
    double move_time_jitter_rel = 0.02;
    // Arm extension in mm, reported as telemetry while moving.
    double arm_extension_mm = 420.0;
    double max_motor_current_a = 4.5;
};

// What the robot is doing. The tool scheduler reads this to decide whether it
// can dispatch another move.
enum class RobotState { Idle, Moving };
const char* to_string(RobotState s);

class Robot {
public:
    Robot(const RobotConfig& cfg, const fabsim::Rng& rng);

    const std::string& equipment_id() const { return cfg_.equipment_id; }
    RobotState state() const { return state_; }
    bool idle() const { return state_ == RobotState::Idle; }

    // Starts a move. `slowdown` is the RobotSlowdown fault magnitude: a
    // fractional increase in move time (0.25 means moves take 25% longer).
    // Throws std::logic_error if the robot is already moving, because silently
    // dropping a transfer would corrupt wafer accounting.
    void begin_move(const std::string& from, const std::string& to, double slowdown);

    // Advances the move. Returns true on the step the move completes.
    bool step(double dt_s);

    double remaining_s() const { return remaining_s_; }
    double last_move_duration_s() const { return last_duration_s_; }
    const std::string& from() const { return from_; }
    const std::string& to() const { return to_; }

    std::int64_t moves_completed() const { return moves_; }
    double busy_time_s() const { return busy_s_; }
    double elapsed_time_s() const { return elapsed_s_; }
    double utilization() const;

    fabsim::TelemetryPayload telemetry(double sim_time_s);

    const RobotConfig& config() const { return cfg_; }

private:
    RobotConfig cfg_;
    fabsim::Rng rng_;
    RobotState state_ = RobotState::Idle;
    std::string from_;
    std::string to_;
    double remaining_s_ = 0.0;
    double last_duration_s_ = 0.0;
    double progress_s_ = 0.0;
    double busy_s_ = 0.0;
    double elapsed_s_ = 0.0;
    std::int64_t moves_ = 0;

    // Sensor noise streams, kept here rather than in a Sensor table because
    // the robot publishes only four signals.
    double noisy(double value, double sigma);
};

struct LoadlockConfig {
    std::string equipment_id = "LL-01";
    // A load lock is a small volume specifically so it can be cycled quickly.
    double volume_m3 = 0.004;
    double rough_speed_m3_s = 0.010;
    double vent_conductance_m3_s = 0.004;
    // Pressure at which the lock may open to the transfer chamber.
    double vacuum_threshold_pa = 0.5;
    // Pressure at which the lock may open to atmosphere.
    double atmosphere_threshold_pa = 95000.0;
    // Mechanical time to open or close a slit valve or door.
    double door_cycle_s = 1.2;
};

// A load lock cycles: at atmosphere, accept a wafer, pump down, hand it to the
// vacuum robot, then take a finished wafer back, vent, and release it.
enum class LoadlockState {
    AtAtmosphere,     // ready to accept a wafer from the carrier
    PumpingDown,      // wafer inside, pumping
    AtVacuum,         // ready for the vacuum robot
    Venting,          // wafer inside, venting
    Cycling,          // a door or slit valve is moving
};
const char* to_string(LoadlockState s);

class Loadlock {
public:
    Loadlock(const LoadlockConfig& cfg, const fabsim::Rng& rng);

    const std::string& equipment_id() const { return cfg_.equipment_id; }
    LoadlockState state() const { return state_; }
    double pressure_pa() const { return vacuum_.pressure_pa(); }
    bool occupied() const { return !occupant_.empty(); }
    const std::string& occupant() const { return occupant_; }

    // --- transitions, driven by the tool scheduler -----------------------
    // Places a wafer in a lock that is at atmosphere and starts pump-down.
    void load_wafer(const std::string& wafer_id);
    // Removes a wafer the robot has picked up from a lock at vacuum.
    void release_to_vacuum();
    // Accepts a processed wafer from the robot and starts venting.
    void accept_from_vacuum(const std::string& wafer_id);
    // Removes a wafer from a lock that is back at atmosphere.
    void release_to_atmosphere();

    void step(double dt_s, double extra_leak_pa_m3_s);

    double cycles_completed() const { return cycles_; }
    fabsim::TelemetryPayload telemetry(double sim_time_s);

    const LoadlockConfig& config() const { return cfg_; }

private:
    LoadlockConfig cfg_;
    fabsim::Rng rng_;
    VacuumModel vacuum_;
    LoadlockState state_ = LoadlockState::AtAtmosphere;
    LoadlockState after_cycle_ = LoadlockState::AtAtmosphere;
    std::string occupant_;
    double door_remaining_s_ = 0.0;
    double cycles_ = 0.0;
};

}  // namespace fabtwin

#endif  // FABTWIN_ROBOT_HPP
