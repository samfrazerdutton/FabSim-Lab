// FabTwin: the sensor layer.
//
// Every value that leaves the simulation as telemetry passes through a Sensor.
// The physical models compute a true value; the sensor turns it into something
// a control system would actually read, by adding the four effects that matter
// for anomaly detection:
//
//   1. Noise      -- a fixed and a proportional component, because a pressure
//                    gauge has a noise floor and a percent-of-reading term.
//   2. Bias       -- a fixed calibration offset.
//   3. Resolution -- quantization to the instrument least significant digit.
//                    Without this, a detector can resolve drifts far smaller
//                    than any real sensor could report, which makes an
//                    anomaly-detection result meaningless.
//   4. Staleness  -- a sensor sampled slower than the simulation step holds its
//                    previous value and is reported with quality "stale".
//
// Noise comes from a stream derived per sensor (fabsim::Rng::derive), so adding
// a sensor does not perturb the numbers an existing sensor sees. That is what
// keeps regression baselines stable as the simulation grows.
//
// A SensorDegradation fault raises the noise and adds a drifting bias while
// the true value is untouched -- the case where the instrument is wrong and the
// process is fine. Such a sensor reports quality "degraded", but note that a
// real tool does not know its sensor has drifted; the quality flag is a
// simulation-side ground truth that the dashboard surfaces and that a detector
// must NOT be given. Consumers in this repository read value and unit only.

#ifndef FABTWIN_SENSOR_HPP
#define FABTWIN_SENSOR_HPP

#include <cmath>
#include <string>

#include "fabsim/events.hpp"
#include "fabsim/rng.hpp"

namespace fabtwin {

struct SensorConfig {
    std::string name;
    std::string unit;                  // must be in the telemetry schema unit enum
    double noise_abs = 0.0;            // 1-sigma absolute noise, in `unit`
    double noise_rel = 0.0;            // 1-sigma noise as a fraction of the reading
    double bias = 0.0;                 // fixed calibration offset
    double resolution = 0.0;           // 0 disables quantization
    double sample_interval_s = 0.0;    // 0 means "every simulation step"
    bool clamp_non_negative = true;    // a pressure or flow gauge cannot read below zero
};

class Sensor {
public:
    Sensor(const SensorConfig& cfg, const fabsim::Rng& parent, const std::string& stream_label)
        : cfg_(cfg), rng_(parent.derive(stream_label)) {}

    const std::string& name() const { return cfg_.name; }
    const std::string& unit() const { return cfg_.unit; }
    const SensorConfig& config() const { return cfg_; }

    // Extra noise multiplier and bias contributed by a degradation fault.
    // noise_multiplier is 1.0 when healthy.
    void set_degradation(double noise_multiplier, double extra_bias) {
        degradation_noise_ = noise_multiplier < 1.0 ? 1.0 : noise_multiplier;
        degradation_bias_ = extra_bias;
        degraded_ = (degradation_noise_ > 1.0 + 1e-12) || (std::fabs(extra_bias) > 0.0);
    }

    // Samples the sensor at sim_time_s given the true physical value. If the
    // sensor is not due to update, the previously reported value is returned
    // unchanged and quality becomes Stale.
    fabsim::SensorReading sample(double sim_time_s, double true_value) {
        const bool due = !has_reading_ || cfg_.sample_interval_s <= 0.0 ||
                         (sim_time_s - last_sample_s_) >= cfg_.sample_interval_s - 1e-12;
        if (due) {
            double v = true_value + cfg_.bias + degradation_bias_;
            const double sigma =
                (cfg_.noise_abs + cfg_.noise_rel * std::fabs(true_value)) * degradation_noise_;
            if (sigma > 0.0) v += rng_.normal(0.0, sigma);
            if (cfg_.clamp_non_negative && v < 0.0) v = 0.0;
            if (cfg_.resolution > 0.0) {
                v = std::round(v / cfg_.resolution) * cfg_.resolution;
            }
            last_value_ = v;
            last_sample_s_ = sim_time_s;
            has_reading_ = true;
            last_quality_ = degraded_ ? fabsim::SensorQuality::Degraded
                                      : fabsim::SensorQuality::Good;
        } else {
            last_quality_ = fabsim::SensorQuality::Stale;
        }
        return fabsim::SensorReading{cfg_.name, last_value_, cfg_.unit, last_quality_};
    }

    // Last reported value without advancing or resampling.
    double last_value() const { return last_value_; }
    bool has_reading() const { return has_reading_; }

    void reset() {
        has_reading_ = false;
        last_value_ = 0.0;
        last_sample_s_ = 0.0;
        last_quality_ = fabsim::SensorQuality::Good;
    }

private:
    SensorConfig cfg_;
    fabsim::Rng rng_;
    double last_value_ = 0.0;
    double last_sample_s_ = 0.0;
    bool has_reading_ = false;
    bool degraded_ = false;
    double degradation_noise_ = 1.0;
    double degradation_bias_ = 0.0;
    fabsim::SensorQuality last_quality_ = fabsim::SensorQuality::Good;
};

}  // namespace fabtwin

#endif  // FABTWIN_SENSOR_HPP
