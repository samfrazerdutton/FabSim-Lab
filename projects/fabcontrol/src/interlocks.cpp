#include "fabcontrol/interlocks.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace fabcontrol {
namespace {

std::string number(double v, int decimals = 3) {
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

}  // namespace

InterlockConfig InterlockConfig::from_config(const fabsim::Config& cfg) {
    InterlockConfig c;
    c.min_start_pressure_pa = cfg.number("min_start_pressure_pa", c.min_start_pressure_pa);
    c.max_start_pressure_pa = cfg.number("max_start_pressure_pa", c.max_start_pressure_pa);
    c.min_start_chuck_k = cfg.number("min_start_chuck_k", c.min_start_chuck_k);
    c.max_start_chuck_k = cfg.number("max_start_chuck_k", c.max_start_chuck_k);
    c.max_chuck_setpoint_error_k =
        cfg.number("max_chuck_setpoint_error_k", c.max_chuck_setpoint_error_k);

    if (!(c.min_start_pressure_pa < c.max_start_pressure_pa)) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): min_start_pressure_pa must be below max_start_pressure_pa");
    }
    if (!(c.min_start_chuck_k < c.max_start_chuck_k)) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): min_start_chuck_k must be below max_start_chuck_k");
    }
    if (!(c.max_chuck_setpoint_error_k > 0.0)) {
        throw fabsim::ConfigError("config (" + cfg.origin() +
                                  "): max_chuck_setpoint_error_k must be positive");
    }
    return c;
}

InterlockStatus evaluate_interlocks(const EquipmentObservation& obs, const InterlockConfig& cfg) {
    InterlockStatus status;

    status.set(Interlock::InitializationComplete, obs.initialization_complete);

    status.set(Interlock::PressureWithinWindow, obs.pressure_pa >= cfg.min_start_pressure_pa &&
                                                    obs.pressure_pa <= cfg.max_start_pressure_pa);

    // Two conditions, both required: an absolute window, and proximity to the
    // setpoint. The absolute window catches gross failure; the setpoint error
    // is what catches a slow thermal drift while the temperature is still
    // nominally reasonable.
    const bool chuck_absolute = obs.chuck_temperature_k >= cfg.min_start_chuck_k &&
                                obs.chuck_temperature_k <= cfg.max_start_chuck_k;
    const bool chuck_on_setpoint =
        std::fabs(obs.chuck_temperature_k - obs.chuck_setpoint_k) <= cfg.max_chuck_setpoint_error_k;
    status.set(Interlock::TemperatureWithinWindow, chuck_absolute && chuck_on_setpoint);

    status.set(Interlock::NoActiveLimitViolation, !obs.any_limit_violated);
    status.set(Interlock::WaferPresent, obs.wafer_present);
    status.set(Interlock::DoorClosed, obs.door_closed);
    status.set(Interlock::EmergencyStopClear, !obs.emergency_stop_latched);

    return status;
}

EquipmentObservation observe(const fabtwin::Chamber& chamber, const ControllerKnowledge& known) {
    EquipmentObservation obs;
    obs.initialization_complete = known.initialization_complete;
    obs.pressure_pa = chamber.true_pressure_pa();
    obs.chuck_temperature_k = chamber.true_chuck_temperature_k();
    obs.chuck_setpoint_k = chamber.config().idle_chuck_setpoint_k;
    obs.any_limit_violated = !chamber.active_limit_violations().empty() ||
                             chamber.phase() == fabtwin::ChamberPhase::Faulted;
    // A wafer the chamber is already processing counts too, so the interlock
    // stays satisfied for the duration of a recipe even if the controller's
    // own bookkeeping is cleared.
    obs.wafer_present = known.wafer_present || !chamber.current_wafer_id().empty();
    obs.door_closed = known.door_closed;
    obs.emergency_stop_latched = known.emergency_stop_latched;
    return obs;
}

std::vector<std::string> explain_interlocks(const EquipmentObservation& obs,
                                            const InterlockConfig& cfg) {
    const InterlockStatus status = evaluate_interlocks(obs, cfg);
    std::vector<std::string> out;
    out.reserve(kInterlockCount);

    auto mark = [&](Interlock i) {
        return std::string(status.satisfied(i) ? "OK   " : "FAIL ") + to_string(i);
    };

    out.push_back(mark(Interlock::InitializationComplete) +
                  ": initialized=" + (obs.initialization_complete ? "true" : "false"));

    out.push_back(mark(Interlock::PressureWithinWindow) + ": " + number(obs.pressure_pa) +
                  " Pa, window [" + number(cfg.min_start_pressure_pa) + ", " +
                  number(cfg.max_start_pressure_pa) + "] Pa");

    out.push_back(mark(Interlock::TemperatureWithinWindow) + ": " +
                  number(obs.chuck_temperature_k, 2) + " K, window [" +
                  number(cfg.min_start_chuck_k, 2) + ", " + number(cfg.max_start_chuck_k, 2) +
                  "] K, setpoint " + number(obs.chuck_setpoint_k, 2) + " K, error " +
                  number(obs.chuck_temperature_k - obs.chuck_setpoint_k, 2) + " K, allowed " +
                  number(cfg.max_chuck_setpoint_error_k, 2) + " K");

    out.push_back(mark(Interlock::NoActiveLimitViolation) +
                  ": limit_violated=" + (obs.any_limit_violated ? "true" : "false"));
    out.push_back(mark(Interlock::WaferPresent) +
                  ": wafer_present=" + (obs.wafer_present ? "true" : "false"));
    out.push_back(mark(Interlock::DoorClosed) +
                  ": door_closed=" + (obs.door_closed ? "true" : "false"));
    out.push_back(mark(Interlock::EmergencyStopClear) +
                  ": estop_latched=" + (obs.emergency_stop_latched ? "true" : "false"));
    return out;
}

}  // namespace fabcontrol
