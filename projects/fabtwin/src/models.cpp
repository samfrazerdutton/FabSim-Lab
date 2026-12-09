#include "fabtwin/models.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace fabtwin {
namespace {

double clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

[[noreturn]] void bad_arg(const std::string& msg) {
    throw std::invalid_argument("fabtwin/models: " + msg);
}

}  // namespace

// ---------------------------------------------------------------------------
// VacuumModel
// ---------------------------------------------------------------------------

VacuumModel::VacuumModel(const VacuumConfig& cfg) : cfg_(cfg), pressure_pa_(kAtmospherePa) {
    if (cfg_.chamber_volume_m3 <= 0.0) bad_arg("chamber_volume_m3 must be positive");
    if (cfg_.turbo_speed_m3_s <= 0.0 || cfg_.rough_speed_m3_s <= 0.0) {
        bad_arg("pump speeds must be positive");
    }
    if (cfg_.base_pressure_pa <= 0.0) bad_arg("base_pressure_pa must be positive");
    if (cfg_.crossover_pa <= cfg_.base_pressure_pa) {
        bad_arg("crossover_pa must be above base_pressure_pa");
    }
    if (cfg_.valve_max_conductance_m3_s <= 0.0) bad_arg("valve_max_conductance_m3_s must be positive");
}

void VacuumModel::set_pressure_pa(double p) {
    if (!(p > 0.0)) bad_arg("pressure must be positive");
    pressure_pa_ = p;
}

double VacuumModel::pump_speed_at(double pressure_pa) const {
    if (pressure_pa > cfg_.crossover_pa) {
        // Roughing regime. Speed is roughly constant with pressure here.
        return cfg_.rough_speed_m3_s;
    }
    // Turbomolecular regime, folding in the ultimate pressure so that the
    // pump stops producing net throughput as P approaches P_base.
    if (pressure_pa <= cfg_.base_pressure_pa) return 0.0;
    return cfg_.turbo_speed_m3_s * (1.0 - cfg_.base_pressure_pa / pressure_pa);
}

double VacuumModel::effective_pump_speed_m3_s(double valve_position) const {
    const double pos = clamp(valve_position, 0.0, 1.0);
    const double s_pump = pump_speed_at(pressure_pa_);
    if (s_pump <= 0.0) return 0.0;
    // A fully closed throttle still passes a small conductance; a real valve
    // does, and a hard zero would make the ODE degenerate.
    const double fraction = cfg_.valve_min_fraction + (1.0 - cfg_.valve_min_fraction) * pos;
    const double c_valve = cfg_.valve_max_conductance_m3_s * fraction;
    // Series conductances: 1/S_eff = 1/S_pump + 1/C_valve.
    return 1.0 / (1.0 / s_pump + 1.0 / c_valve);
}

void VacuumModel::step(double dt_s, double gas_flow_sccm, double valve_position) {
    if (dt_s <= 0.0) bad_arg("dt_s must be positive");
    if (gas_flow_sccm < 0.0) bad_arg("gas_flow_sccm must not be negative");

    const double q_in = gas_flow_sccm * kPaM3PerSecPerSccm;
    const double q_leak = cfg_.leak_rate_pa_m3_s + extra_leak_pa_m3_s_;
    const double s_eff = effective_pump_speed_m3_s(valve_position);

    if (s_eff <= 0.0) {
        // No net pumping: the chamber fills from the leak alone.
        pressure_pa_ += (q_in + q_leak) * dt_s / cfg_.chamber_volume_m3;
        return;
    }

    // Exponential (analytic) step. Holding Q and S_eff constant across dt, the
    // ODE V dP/dt = Q - S P has the exact solution below. This is used instead
    // of explicit Euler because V/S_eff can be well under the 50 ms simulation
    // step (0.05/1.2 = 42 ms wide open, and less with a large valve), where
    // Euler would ring or diverge.
    const double p_ss = (q_in + q_leak) / s_eff;
    const double decay = std::exp(-dt_s * s_eff / cfg_.chamber_volume_m3);
    pressure_pa_ = p_ss + (pressure_pa_ - p_ss) * decay;

    // The turbo cannot go below its ultimate pressure.
    if (pressure_pa_ < cfg_.base_pressure_pa) pressure_pa_ = cfg_.base_pressure_pa;
}

void VacuumModel::vent_step(double dt_s, double vent_conductance_m3_s) {
    if (dt_s <= 0.0) bad_arg("dt_s must be positive");
    if (vent_conductance_m3_s <= 0.0) bad_arg("vent_conductance_m3_s must be positive");
    // Venting to atmosphere: first-order approach to kAtmospherePa with time
    // constant V/C. The real process is choked-flow limited at the start; this
    // over-simplifies the first instants and is correct in the tail.
    const double tau = cfg_.chamber_volume_m3 / vent_conductance_m3_s;
    const double decay = std::exp(-dt_s / tau);
    pressure_pa_ = kAtmospherePa + (pressure_pa_ - kAtmospherePa) * decay;
}

double VacuumModel::steady_state_pressure_pa(double gas_flow_sccm, double valve_position) const {
    if (gas_flow_sccm < 0.0) bad_arg("gas_flow_sccm must not be negative");
    const double q = gas_flow_sccm * kPaM3PerSecPerSccm + cfg_.leak_rate_pa_m3_s +
                     extra_leak_pa_m3_s_;
    const double pos = clamp(valve_position, 0.0, 1.0);
    const double fraction = cfg_.valve_min_fraction + (1.0 - cfg_.valve_min_fraction) * pos;
    const double c_valve = cfg_.valve_max_conductance_m3_s * fraction;

    // Solve f(P) = Q - S_eff(P) P = 0 by bisection. S_eff rises with P in the
    // turbo regime and is constant in the roughing regime, so S_eff(P)*P is
    // monotonically increasing and the root is unique.
    auto residual = [&](double p) {
        double s_pump;
        if (p > cfg_.crossover_pa) {
            s_pump = cfg_.rough_speed_m3_s;
        } else if (p <= cfg_.base_pressure_pa) {
            s_pump = 0.0;
        } else {
            s_pump = cfg_.turbo_speed_m3_s * (1.0 - cfg_.base_pressure_pa / p);
        }
        const double s_eff = (s_pump <= 0.0) ? 0.0 : 1.0 / (1.0 / s_pump + 1.0 / c_valve);
        return q - s_eff * p;
    };

    double lo = cfg_.base_pressure_pa;
    double hi = kAtmospherePa;
    if (residual(lo) <= 0.0) return lo;
    if (residual(hi) > 0.0) return hi;  // the pump cannot hold against this inflow
    for (int i = 0; i < 200; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (residual(mid) > 0.0) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return 0.5 * (lo + hi);
}

// ---------------------------------------------------------------------------
// ThermalModel
// ---------------------------------------------------------------------------

ThermalModel::ThermalModel(const ThermalConfig& cfg)
    : cfg_(cfg), chuck_k_(cfg.coolant_temperature_k), wafer_k_(cfg.coolant_temperature_k) {
    if (cfg_.chuck_heat_capacity_j_k <= 0.0 || cfg_.wafer_heat_capacity_j_k <= 0.0) {
        bad_arg("heat capacities must be positive");
    }
    if (cfg_.he_half_pressure_pa <= 0.0) bad_arg("he_half_pressure_pa must be positive");
    if (cfg_.he_coupling_max_w_k < cfg_.he_coupling_min_w_k) {
        bad_arg("he_coupling_max_w_k must be at least he_coupling_min_w_k");
    }
}

void ThermalModel::set_temperatures_k(double chuck_k, double wafer_k) {
    if (!(chuck_k > 0.0) || !(wafer_k > 0.0)) bad_arg("temperatures must be positive (kelvin)");
    chuck_k_ = chuck_k;
    wafer_k_ = wafer_k;
}

void ThermalModel::set_heater_efficiency(double eff) {
    heater_efficiency_ = clamp(eff, 0.0, 1.5);
}

double ThermalModel::he_coupling_w_k(double he_pressure_pa) const {
    const double p = std::max(0.0, he_pressure_pa);
    const double span = cfg_.he_coupling_max_w_k - cfg_.he_coupling_min_w_k;
    return cfg_.he_coupling_min_w_k + span * p / (p + cfg_.he_half_pressure_pa);
}

void ThermalModel::step(double dt_s, double thermal_power_w, double rf_power_w,
                        double he_pressure_pa) {
    if (dt_s <= 0.0) bad_arg("dt_s must be positive");

    const double commanded = clamp(thermal_power_w, -cfg_.cooler_max_w, cfg_.heater_max_w);
    // A degraded heating element reduces delivered heat; it does not impair
    // the chiller, so the efficiency factor applies only to positive power.
    const double heater = commanded > 0.0 ? commanded * heater_efficiency_ : commanded;
    const double plasma = std::max(0.0, rf_power_w) * cfg_.plasma_coupling_fraction;
    const double k_he = he_coupling_w_k(he_pressure_pa);

    // Sub-step so that an explicit integration is stable even for the fast
    // wafer node. The stability limit of explicit Euler on the wafer node is
    // dt < C_wafer / K_he, which is ~1.26 s at full helium coupling; the
    // simulation step is 50 ms, so a single step is already stable. Sub-
    // stepping anyway keeps the model correct if a caller uses a coarser step
    // (time acceleration does exactly that), rather than silently going
    // unstable.
    const double tau_min = std::min(cfg_.wafer_heat_capacity_j_k / std::max(k_he, 1e-9),
                                    cfg_.chuck_heat_capacity_j_k /
                                        std::max(cfg_.coolant_coupling_w_k + k_he, 1e-9));
    const int substeps = std::max(1, static_cast<int>(std::ceil(dt_s / (0.2 * tau_min))));
    const double h = dt_s / substeps;

    for (int i = 0; i < substeps; ++i) {
        const double radiative = cfg_.wafer_emissivity * kStefanBoltzmann * cfg_.wafer_area_m2 *
                                 (std::pow(wafer_k_, 4.0) - std::pow(cfg_.wall_temperature_k, 4.0));
        const double q_he = k_he * (chuck_k_ - wafer_k_);
        const double d_chuck = (heater - cfg_.coolant_coupling_w_k *
                                             (chuck_k_ - cfg_.coolant_temperature_k) -
                                q_he) / cfg_.chuck_heat_capacity_j_k;
        const double d_wafer = (q_he + plasma - radiative) / cfg_.wafer_heat_capacity_j_k;
        chuck_k_ += h * d_chuck;
        wafer_k_ += h * d_wafer;
    }
}

// ---------------------------------------------------------------------------
// MfcModel
// ---------------------------------------------------------------------------

void MfcModel::set_setpoint_sccm(double sccm) {
    setpoint_sccm_ = clamp(sccm, 0.0, cfg_.max_flow_sccm);
}

void MfcModel::set_calibration_factor(double f) { calibration_factor_ = clamp(f, 0.0, 2.0); }

void MfcModel::step(double dt_s) {
    if (dt_s <= 0.0) bad_arg("dt_s must be positive");
    const double error = setpoint_sccm_ - flow_sccm_;
    double rate = error / cfg_.time_constant_s;
    rate = clamp(rate, -cfg_.slew_sccm_per_s, cfg_.slew_sccm_per_s);
    // Do not overshoot the setpoint within a single step.
    const double delta = rate * dt_s;
    if (std::fabs(delta) >= std::fabs(error)) {
        flow_sccm_ = setpoint_sccm_;
    } else {
        flow_sccm_ += delta;
    }
    flow_sccm_ = clamp(flow_sccm_, 0.0, cfg_.max_flow_sccm);
}

// ---------------------------------------------------------------------------
// RfModel
// ---------------------------------------------------------------------------

void RfModel::set_setpoint_w(double watts) {
    const double next = clamp(watts, 0.0, cfg_.max_power_w);
    // A setpoint change detunes the match, which then tunes back in.
    if (std::fabs(next - setpoint_w_) > 1.0) {
        reflection_ = cfg_.untuned_reflection;
    }
    setpoint_w_ = next;
}

void RfModel::set_residual_reflection(double r) {
    cfg_.residual_reflection = clamp(r, 0.0, 0.95);
}

void RfModel::step(double dt_s) {
    if (dt_s <= 0.0) bad_arg("dt_s must be positive");
    // Forward power: first-order lag toward the setpoint.
    const double a = 1.0 - std::exp(-dt_s / cfg_.power_time_constant_s);
    forward_w_ += (setpoint_w_ - forward_w_) * a;
    // Reflection decays toward the residual as the match tunes.
    const double b = 1.0 - std::exp(-dt_s / cfg_.match_time_constant_s);
    reflection_ += (cfg_.residual_reflection - reflection_) * b;
    if (setpoint_w_ <= 0.0) {
        // Plasma off: no forward power means reflection is meaningless.
        reflection_ = cfg_.residual_reflection;
    }
}

bool RfModel::is_settled() const {
    if (setpoint_w_ <= 0.0) return forward_w_ < 1.0;
    const bool power_ok = std::fabs(forward_w_ - setpoint_w_) <= 0.02 * setpoint_w_;
    const bool match_ok = reflection_ <= cfg_.residual_reflection * 1.5 + 0.005;
    return power_ok && match_ok;
}

// ---------------------------------------------------------------------------
// RateModel
// ---------------------------------------------------------------------------

double RateModel::center_rate_nm_min(double wafer_temperature_k, double rf_delivered_w,
                                     double flow_sccm, double pressure_pa) const {
    // The power law has no meaning at zero RF power or zero flow, so return a
    // hard zero rather than extrapolating into it.
    if (rf_delivered_w <= 0.0 || flow_sccm <= 0.0 || pressure_pa <= 0.0) return 0.0;
    if (wafer_temperature_k <= 0.0) bad_arg("wafer temperature must be positive (kelvin)");

    const double rf_term = std::pow(rf_delivered_w / cfg_.ref_rf_power_w, cfg_.rf_exponent);
    const double flow_term = std::pow(flow_sccm / cfg_.ref_flow_sccm, cfg_.flow_exponent);
    const double pressure_term =
        std::pow(pressure_pa / cfg_.ref_pressure_pa, cfg_.pressure_exponent);
    const double arrhenius =
        std::exp(-(cfg_.activation_energy_j_mol / kGasConstant) *
                 (1.0 / wafer_temperature_k - 1.0 / cfg_.ref_temperature_k));
    return cfg_.reference_rate_nm_min * rf_term * flow_term * pressure_term * arrhenius;
}

double RateModel::zone_normalized_radius(std::size_t zone) const {
    if (zone >= cfg_.radial_zones) bad_arg("radial zone index out of range");
    // Equal-area annuli: the i-th of n annuli spans r/R in
    // [sqrt(i/n), sqrt((i+1)/n)]. Its area-weighted mean radius is used so a
    // zone average is not biased toward its inner edge.
    const double n = static_cast<double>(cfg_.radial_zones);
    const double i = static_cast<double>(zone);
    const double r_in = std::sqrt(i / n);
    const double r_out = std::sqrt((i + 1.0) / n);
    // Area-weighted mean of r over the annulus: (2/3)(r_out^3 - r_in^3)/(r_out^2 - r_in^2).
    return (2.0 / 3.0) * (r_out * r_out * r_out - r_in * r_in * r_in) /
           (r_out * r_out - r_in * r_in);
}

double RateModel::radial_factor(double normalized_radius, double pressure_pa) const {
    const double u = clamp(normalized_radius, 0.0, 1.0);
    const double u2 = u * u;
    // Pressure deviation from the recipe reference drives extra centre-to-edge
    // tilt. IMPOSED, not derived -- see the header note.
    const double dev = (pressure_pa - cfg_.ref_pressure_pa) / cfg_.ref_pressure_pa;
    const double tilt = cfg_.radial_pressure_sensitivity * dev;
    return 1.0 + (cfg_.radial_quadratic + tilt) * u2 + cfg_.radial_quartic * u2 * u2;
}

RateProfile RateModel::profile(double wafer_temperature_k, double rf_delivered_w,
                               double flow_sccm, double pressure_pa) const {
    RateProfile out;
    const double center = center_rate_nm_min(wafer_temperature_k, rf_delivered_w, flow_sccm,
                                             pressure_pa);
    out.zone_rate_nm_min.resize(cfg_.radial_zones);
    if (center <= 0.0) {
        out.mean_rate_nm_min = 0.0;
        out.nonuniformity_pct = 0.0;
        return out;
    }
    double sum = 0.0;
    for (std::size_t z = 0; z < cfg_.radial_zones; ++z) {
        const double r = zone_normalized_radius(z);
        const double rate = center * radial_factor(r, pressure_pa);
        out.zone_rate_nm_min[z] = rate;
        sum += rate;
    }
    // Equal-area zones, so an unweighted mean over zones is already the
    // area-weighted mean over the wafer.
    const double n = static_cast<double>(cfg_.radial_zones);
    out.mean_rate_nm_min = sum / n;
    double var = 0.0;
    for (double rate : out.zone_rate_nm_min) {
        const double d = rate - out.mean_rate_nm_min;
        var += d * d;
    }
    var /= n;
    out.nonuniformity_pct = (out.mean_rate_nm_min > 0.0)
                                ? 100.0 * std::sqrt(var) / out.mean_rate_nm_min
                                : 0.0;
    return out;
}

// ---------------------------------------------------------------------------
// RateIntegrator
// ---------------------------------------------------------------------------

RateIntegrator::RateIntegrator(std::size_t zones) : zone_nm_(zones, 0.0) {
    if (zones == 0) bad_arg("RateIntegrator needs at least one zone");
}

void RateIntegrator::accumulate(const RateProfile& p, double dt_s) {
    if (dt_s < 0.0) bad_arg("dt_s must not be negative");
    if (p.zone_rate_nm_min.size() != zone_nm_.size()) {
        bad_arg("rate profile zone count does not match the integrator");
    }
    const double minutes = dt_s / 60.0;
    for (std::size_t z = 0; z < zone_nm_.size(); ++z) {
        zone_nm_[z] += p.zone_rate_nm_min[z] * minutes;
    }
    elapsed_s_ += dt_s;
}

void RateIntegrator::reset() {
    std::fill(zone_nm_.begin(), zone_nm_.end(), 0.0);
    elapsed_s_ = 0.0;
}

double RateIntegrator::mean_thickness_nm() const {
    double sum = 0.0;
    for (double v : zone_nm_) sum += v;
    return sum / static_cast<double>(zone_nm_.size());
}

double RateIntegrator::nonuniformity_pct() const {
    const double mean = mean_thickness_nm();
    if (mean <= 0.0) return 0.0;
    double var = 0.0;
    for (double v : zone_nm_) {
        const double d = v - mean;
        var += d * d;
    }
    var /= static_cast<double>(zone_nm_.size());
    return 100.0 * std::sqrt(var) / mean;
}

// ---------------------------------------------------------------------------
// PumpHealthModel
// ---------------------------------------------------------------------------

void PumpHealthModel::set_wear_state(double wear) { wear_ = clamp(wear, 0.0, 1.0); }

double PumpHealthModel::vibration_rms_m_s2(double pump_load) const {
    const double load = clamp(pump_load, 0.0, 1.0);
    return cfg_.baseline_rms_m_s2 + cfg_.load_sensitivity * load +
           cfg_.wear_gain_m_s2 * std::pow(wear_, cfg_.wear_exponent);
}

double PumpHealthModel::rotor_speed_rpm(double pump_load) const {
    const double load = clamp(pump_load, 0.0, 1.0);
    const double droop = cfg_.rpm_load_droop * load + cfg_.rpm_wear_droop * wear_;
    return cfg_.nominal_rotor_rpm * (1.0 - droop);
}

double PumpHealthModel::motor_current_a(double pump_load) const {
    const double load = clamp(pump_load, 0.0, 1.0);
    return cfg_.motor_base_current_a + cfg_.motor_load_current_a * load +
           cfg_.motor_wear_current_a * wear_;
}

}  // namespace fabtwin
