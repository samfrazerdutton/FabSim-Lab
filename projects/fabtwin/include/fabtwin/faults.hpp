// FabTwin: fault injection.
//
// A fault here is a scheduled, labelled perturbation of a *model parameter* --
// never of a sensor reading in isolation, and never of a downstream metric
// directly. That distinction is the whole point. If a "temperature drift
// fault" simply added a ramp to the temperature telemetry, then detecting it
// would prove nothing: the detector would be finding the ramp the injector
// wrote. Instead, the heater-degradation fault reduces the heater efficiency
// inside ThermalModel, and the chuck temperature falls because the heat
// balance says it must, the wafer temperature follows one time constant later,
// the Arrhenius term in the rate model drops, and etch depth comes in low.
// A detector then has to find a real, physically propagated signature.
//
// Every fault carries a ground-truth label and an activation time. Those are
// written into the run manifest, NOT into the telemetry stream, so an
// evaluation can score detection latency without the detector having been able
// to see the answer. (A labelled maintenance alert may carry
// ground_truth_fault, but only in an explicitly labelled evaluation run --
// see shared/schemas/v1/maintenance_alert.schema.json.)

#ifndef FABTWIN_FAULTS_HPP
#define FABTWIN_FAULTS_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "fabsim/config.hpp"
#include "fabsim/json.hpp"

namespace fabtwin {

enum class FaultKind {
    // Heater element loses efficiency: chuck runs cool for a given command.
    HeaterDegradation,
    // A real leak or rising outgassing load: base pressure creeps up and
    // pump-down takes longer.
    ChamberLeak,
    // Mass flow controller delivers less than it indicates. Invisible in the
    // flow sensor, visible in pressure.
    MfcCalibrationDrift,
    // Pump bearing wear: vibration RMS rises slowly.
    PumpBearingWear,
    // RF matching network cannot tune as well: delivered power falls short of
    // forward power.
    MatchNetworkDegradation,
    // Throttle valve hunts around its setpoint: pressure oscillates.
    ThrottleOscillation,
    // A named sensor develops a bias and extra noise while the underlying
    // physical quantity is unchanged. The hard case for a detector, because
    // the signal is wrong but the process is fine.
    SensorDegradation,
    // Wafer handling robot slows down: throughput falls, move times stretch.
    RobotSlowdown,
};

const char* to_string(FaultKind k);
// Throws std::invalid_argument on an unknown name.
FaultKind fault_kind_from_string(const std::string& s);

// How a fault's severity develops from its activation time.
enum class FaultProfile {
    Step,      // 0 -> 1 instantly at start_s
    Ramp,      // linear 0 -> 1 over ramp_s, then held
    Recurring, // square wave: active for duty_s out of every period_s
};

const char* to_string(FaultProfile p);
FaultProfile fault_profile_from_string(const std::string& s);

struct FaultSpec {
    std::string label;        // ground-truth name, e.g. "etch01_heater_decay"
    FaultKind kind = FaultKind::HeaterDegradation;
    FaultProfile profile = FaultProfile::Ramp;
    std::string equipment_id;  // which module it applies to
    std::string target;        // for SensorDegradation: the sensor name
    double start_s = 0.0;
    double ramp_s = 60.0;
    double period_s = 0.0;  // Recurring only
    double duty_s = 0.0;    // Recurring only
    // Interpretation depends on the kind and is documented per kind in
    // projects/fabtwin/docs/FAULTS.md. For HeaterDegradation it is the
    // fractional efficiency loss at full severity; for ChamberLeak it is the
    // added leak throughput in Pa m^3/s; and so on.
    double magnitude = 0.15;

    fabsim::Json to_json() const;
};

// Severity of a fault at a point in simulated time, in [0, 1]. Multiply by
// FaultSpec::magnitude to get the applied perturbation.
double fault_severity(const FaultSpec& spec, double sim_time_s);

class FaultInjector {
public:
    FaultInjector() = default;

    // Parses a "faults" array from a config. Each entry needs kind,
    // equipment_id and label; everything else has a default. Throws
    // fabsim::ConfigError with the offending index on a malformed entry.
    static FaultInjector from_config(const fabsim::Config& cfg, const std::string& path = "faults");

    void add(FaultSpec spec);
    const std::vector<FaultSpec>& specs() const { return specs_; }
    bool empty() const { return specs_.empty(); }

    // Total applied perturbation for one kind on one equipment at a time:
    // the sum over matching faults of severity * magnitude. Summing rather
    // than taking a maximum means two overlapping leaks compound, which is the
    // physically right behaviour for an additive quantity.
    double applied(FaultKind kind, const std::string& equipment_id, double sim_time_s) const;
    // Same, restricted to faults whose target matches (used by
    // SensorDegradation, where the target names the sensor).
    double applied_to_target(FaultKind kind, const std::string& equipment_id,
                             const std::string& target, double sim_time_s) const;

    // Labels of every fault with non-zero severity right now. Used by the run
    // manifest and by the evaluation harness, never emitted into telemetry.
    std::vector<std::string> active_labels(double sim_time_s) const;

    // Ground-truth manifest: every fault, its label, and when it activates.
    fabsim::Json manifest() const;

private:
    std::vector<FaultSpec> specs_;
};

}  // namespace fabtwin

#endif  // FABTWIN_FAULTS_HPP
