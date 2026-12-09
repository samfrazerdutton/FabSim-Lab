#include "fabtwin/faults.hpp"

#include <cmath>
#include <stdexcept>

namespace fabtwin {
namespace {

[[noreturn]] void bad_arg(const std::string& msg) {
    throw std::invalid_argument("fabtwin/faults: " + msg);
}

}  // namespace

const char* to_string(FaultKind k) {
    switch (k) {
        case FaultKind::HeaterDegradation: return "heater_degradation";
        case FaultKind::ChamberLeak: return "chamber_leak";
        case FaultKind::MfcCalibrationDrift: return "mfc_calibration_drift";
        case FaultKind::PumpBearingWear: return "pump_bearing_wear";
        case FaultKind::MatchNetworkDegradation: return "match_network_degradation";
        case FaultKind::ThrottleOscillation: return "throttle_oscillation";
        case FaultKind::SensorDegradation: return "sensor_degradation";
        case FaultKind::RobotSlowdown: return "robot_slowdown";
    }
    bad_arg("unknown FaultKind value");
}

FaultKind fault_kind_from_string(const std::string& s) {
    if (s == "heater_degradation") return FaultKind::HeaterDegradation;
    if (s == "chamber_leak") return FaultKind::ChamberLeak;
    if (s == "mfc_calibration_drift") return FaultKind::MfcCalibrationDrift;
    if (s == "pump_bearing_wear") return FaultKind::PumpBearingWear;
    if (s == "match_network_degradation") return FaultKind::MatchNetworkDegradation;
    if (s == "throttle_oscillation") return FaultKind::ThrottleOscillation;
    if (s == "sensor_degradation") return FaultKind::SensorDegradation;
    if (s == "robot_slowdown") return FaultKind::RobotSlowdown;
    bad_arg("unknown fault kind '" + s + "'");
}

const char* to_string(FaultProfile p) {
    switch (p) {
        case FaultProfile::Step: return "step";
        case FaultProfile::Ramp: return "ramp";
        case FaultProfile::Recurring: return "recurring";
    }
    bad_arg("unknown FaultProfile value");
}

FaultProfile fault_profile_from_string(const std::string& s) {
    if (s == "step") return FaultProfile::Step;
    if (s == "ramp") return FaultProfile::Ramp;
    if (s == "recurring") return FaultProfile::Recurring;
    bad_arg("unknown fault profile '" + s + "'");
}

double fault_severity(const FaultSpec& spec, double sim_time_s) {
    if (sim_time_s < spec.start_s) return 0.0;
    const double since = sim_time_s - spec.start_s;
    switch (spec.profile) {
        case FaultProfile::Step: return 1.0;
        case FaultProfile::Ramp: {
            if (spec.ramp_s <= 0.0) return 1.0;
            const double f = since / spec.ramp_s;
            return f >= 1.0 ? 1.0 : f;
        }
        case FaultProfile::Recurring: {
            if (spec.period_s <= 0.0 || spec.duty_s <= 0.0) return 0.0;
            const double phase = std::fmod(since, spec.period_s);
            return phase < spec.duty_s ? 1.0 : 0.0;
        }
    }
    return 0.0;
}

fabsim::Json FaultSpec::to_json() const {
    fabsim::Json j = fabsim::Json::object();
    j["label"] = label;
    j["kind"] = to_string(kind);
    j["profile"] = to_string(profile);
    j["equipment_id"] = equipment_id;
    if (!target.empty()) j["target"] = target;
    j["start_s"] = start_s;
    if (profile == FaultProfile::Ramp) j["ramp_s"] = ramp_s;
    if (profile == FaultProfile::Recurring) {
        j["period_s"] = period_s;
        j["duty_s"] = duty_s;
    }
    j["magnitude"] = magnitude;
    return j;
}

void FaultInjector::add(FaultSpec spec) {
    if (spec.label.empty()) bad_arg("a fault needs a label (it is the ground-truth name)");
    if (spec.equipment_id.empty()) bad_arg("fault '" + spec.label + "' needs an equipment_id");
    if (spec.start_s < 0.0) bad_arg("fault '" + spec.label + "' has a negative start_s");
    if (spec.kind == FaultKind::SensorDegradation && spec.target.empty()) {
        bad_arg("fault '" + spec.label +
                "' is a sensor_degradation and needs a target sensor name");
    }
    if (spec.profile == FaultProfile::Recurring && !(spec.period_s > 0.0 && spec.duty_s > 0.0)) {
        bad_arg("recurring fault '" + spec.label + "' needs a positive period_s and duty_s");
    }
    if (spec.profile == FaultProfile::Recurring && spec.duty_s > spec.period_s) {
        bad_arg("recurring fault '" + spec.label + "' has duty_s greater than period_s");
    }
    for (const auto& existing : specs_) {
        if (existing.label == spec.label) {
            bad_arg("duplicate fault label '" + spec.label +
                    "'; labels must be unique so an "
                    "evaluation can attribute a detection to one fault");
        }
    }
    specs_.push_back(std::move(spec));
}

FaultInjector FaultInjector::from_config(const fabsim::Config& cfg, const std::string& path) {
    FaultInjector out;
    if (!cfg.has(path)) return out;
    const fabsim::Json& arr = cfg.require_value(path);
    if (!arr.is_array()) {
        throw fabsim::ConfigError("config (" + cfg.origin() + "): '" + path +
                                  "' must be an array of fault objects");
    }
    for (std::size_t i = 0; i < arr.size(); ++i) {
        const fabsim::Json& e = arr[i];
        const std::string where = path + "[" + std::to_string(i) + "]";
        if (!e.is_object()) {
            throw fabsim::ConfigError("config (" + cfg.origin() + "): '" + where +
                                      "' must be an object");
        }
        try {
            FaultSpec spec;
            spec.label = e.at("label").as_string();
            spec.kind = fault_kind_from_string(e.at("kind").as_string());
            spec.profile = fault_profile_from_string(e.string_or("profile", "ramp"));
            spec.equipment_id = e.at("equipment_id").as_string();
            spec.target = e.string_or("target", "");
            spec.start_s = e.number_or("start_s", 0.0);
            spec.ramp_s = e.number_or("ramp_s", 60.0);
            spec.period_s = e.number_or("period_s", 0.0);
            spec.duty_s = e.number_or("duty_s", 0.0);
            spec.magnitude = e.number_or("magnitude", 0.15);
            out.add(std::move(spec));
        } catch (const std::exception& err) {
            throw fabsim::ConfigError("config (" + cfg.origin() + "): '" + where +
                                      "': " + err.what());
        }
    }
    return out;
}

double FaultInjector::applied(FaultKind kind, const std::string& equipment_id,
                              double sim_time_s) const {
    double total = 0.0;
    for (const auto& s : specs_) {
        if (s.kind != kind || s.equipment_id != equipment_id) continue;
        total += fault_severity(s, sim_time_s) * s.magnitude;
    }
    return total;
}

double FaultInjector::applied_to_target(FaultKind kind, const std::string& equipment_id,
                                        const std::string& target, double sim_time_s) const {
    double total = 0.0;
    for (const auto& s : specs_) {
        if (s.kind != kind || s.equipment_id != equipment_id || s.target != target) continue;
        total += fault_severity(s, sim_time_s) * s.magnitude;
    }
    return total;
}

std::vector<std::string> FaultInjector::active_labels(double sim_time_s) const {
    std::vector<std::string> out;
    for (const auto& s : specs_) {
        if (fault_severity(s, sim_time_s) > 0.0) out.push_back(s.label);
    }
    return out;
}

fabsim::Json FaultInjector::manifest() const {
    fabsim::Json arr = fabsim::Json::array();
    for (const auto& s : specs_)
        arr.push_back(s.to_json());
    return arr;
}

}  // namespace fabtwin
