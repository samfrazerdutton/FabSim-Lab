// FabTwin: a proportional-integral controller with anti-windup.
//
// The simulated tool closes two loops of its own: throttle-valve position to
// hold chamber pressure, and heater power to hold chuck temperature. Modelling
// these as real controllers rather than snapping the process variable to its
// setpoint is what makes the telemetry interesting -- a leak fault shows up as
// the valve walking toward its limit while pressure still looks fine, and only
// once the valve saturates does the pressure itself move. A detector watching
// only pressure finds the fault late; one watching the actuator finds it early.
// That asymmetry is real, and it only exists if the loop is simulated.
//
// Derivative action is deliberately absent. Both loops are dominated by a
// first-order lag with a long time constant relative to the step, where D
// mainly amplifies sensor noise; the industrial default for these loops is PI.

#ifndef FABTWIN_CONTROLLER_HPP
#define FABTWIN_CONTROLLER_HPP

#include <algorithm>
#include <cmath>

namespace fabtwin {

struct PiConfig {
    double kp = 1.0;
    double ki = 0.1;
    double out_min = 0.0;
    double out_max = 1.0;
    // Fraction of the error band within which the loop is considered settled.
    double settle_tolerance = 0.02;
};

class PiController {
public:
    PiController() = default;
    explicit PiController(const PiConfig& cfg) : cfg_(cfg) {}

    // Returns the clamped actuator command. Integral accumulation uses
    // conditional integration (clamping anti-windup): the integral only
    // accumulates when doing so would not push an already-saturated output
    // further into saturation. Without this, a long saturation -- exactly what
    // a leak fault causes -- leaves a wound-up integral that overshoots badly
    // when the fault clears, which would look like a second fault.
    //
    // The condition is written in terms of the output rather than the sign of
    // the error, because the pressure loop has NEGATIVE gains: opening the
    // throttle valve lowers pressure, so a positive error calls for a smaller
    // command. An anti-windup test keyed to the sign of the error would be
    // backwards for that loop and would wind up exactly when it must not.
    double update(double setpoint, double measurement, double dt_s) {
        const double error = setpoint - measurement;
        const double candidate = integral_ + error * dt_s;
        const double raw_held = cfg_.kp * error + cfg_.ki * integral_;
        const double raw_candidate = cfg_.kp * error + cfg_.ki * candidate;
        const bool worsens_saturation =
            (raw_candidate > cfg_.out_max && raw_candidate > raw_held) ||
            (raw_candidate < cfg_.out_min && raw_candidate < raw_held);
        if (!worsens_saturation) integral_ = candidate;

        const double raw = cfg_.kp * error + cfg_.ki * integral_;
        output_ = std::clamp(raw, cfg_.out_min, cfg_.out_max);
        saturated_ = (raw != output_);
        last_error_ = error;
        last_setpoint_ = setpoint;
        return output_;
    }

    // True when the controller has driven the process variable inside the
    // configured tolerance band. Relative for a non-zero setpoint, absolute
    // otherwise.
    bool settled() const {
        if (std::fabs(last_setpoint_) > 0.0) {
            return std::fabs(last_error_) <= cfg_.settle_tolerance * std::fabs(last_setpoint_);
        }
        return std::fabs(last_error_) <= cfg_.settle_tolerance;
    }

    double output() const { return output_; }
    double integral() const { return integral_; }
    double last_error() const { return last_error_; }
    // True when the actuator command is against a limit. A saturated actuator
    // is a leading indicator: the loop has no authority left.
    bool saturated() const { return saturated_; }

    // Resets integral state. Call between wafers so one wafer cannot inherit
    // another wound-up integral.
    void reset(double initial_output = 0.0) {
        integral_ = 0.0;
        output_ = std::clamp(initial_output, cfg_.out_min, cfg_.out_max);
        last_error_ = 0.0;
        last_setpoint_ = 0.0;
        saturated_ = false;
    }

    // Presets the integral so the controller starts from a known command
    // instead of ramping up from zero, which avoids a spurious transient at
    // the start of every recipe step.
    void preload(double desired_output) {
        if (cfg_.ki != 0.0)
            integral_ = std::clamp(desired_output, cfg_.out_min, cfg_.out_max) / cfg_.ki;
        output_ = std::clamp(desired_output, cfg_.out_min, cfg_.out_max);
    }

    const PiConfig& config() const { return cfg_; }

private:
    PiConfig cfg_;
    double integral_ = 0.0;
    double output_ = 0.0;
    double last_error_ = 0.0;
    double last_setpoint_ = 0.0;
    bool saturated_ = false;
};

}  // namespace fabtwin

#endif  // FABTWIN_CONTROLLER_HPP
