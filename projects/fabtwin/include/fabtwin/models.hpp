// FabTwin: the continuous-time physical models.
//
// SCOPE AND HONESTY STATEMENT
//
// These are simplified lumped-parameter models of the *kind* of equipment used
// in semiconductor processing. They are built from textbook relations (the
// vacuum throughput equation, lumped-capacitance heat transfer, first-order
// actuator lag) with coefficients chosen so the simulation produces outputs in
// a physically plausible range.
//
// They are NOT calibrated against any real tool, and they do not reproduce any
// vendor's equipment or any proprietary process recipe. The etch-rate relation
// in particular is phenomenological: its exponents and prefactor are
// illustrative values, not measured ones. Nothing here should be used to
// predict the behaviour of real hardware.
//
// What the models ARE good for, and what this project uses them for: producing
// internally consistent, causally coupled, reproducible telemetry in which an
// injected fault has a physically sensible signature that a downstream
// detector has to actually find. A fault injected into the heater shows up in
// chuck temperature first, wafer temperature second and etch depth third,
// with the right time constants between them -- because the models are coupled
// rather than each sensor being an independent noise generator.
//
// Each model documents its governing equation, its assumptions, and the range
// over which those assumptions are intended to hold. See
// docs/SEMICONDUCTOR_PROCESS_OVERVIEW.md for the process context and
// projects/fabtwin/docs/MODELS.md for the derivations.

#ifndef FABTWIN_MODELS_HPP
#define FABTWIN_MODELS_HPP

#include <cstddef>
#include <string>
#include <vector>

namespace fabtwin {

// ---------------------------------------------------------------------------
// Unit conversions. SI internally; the telemetry schema also permits mTorr and
// degC for the sensors a human operator would read in those units.
// ---------------------------------------------------------------------------

// Standard cubic centimetre per minute to throughput in Pa m^3/s.
// 1 sccm = 1 cm^3/min at 101325 Pa, so Q = 101325 * 1e-6 / 60.
inline constexpr double kPaM3PerSecPerSccm = 101325.0 * 1e-6 / 60.0;  // 1.68875e-3

inline constexpr double kPaPerTorr = 133.322368;
inline double pa_to_mtorr(double pa) {
    return pa / kPaPerTorr * 1000.0;
}
inline double mtorr_to_pa(double mtorr) {
    return mtorr * 0.001 * kPaPerTorr;
}
inline double k_to_degc(double k) {
    return k - 273.15;
}
inline double degc_to_k(double c) {
    return c + 273.15;
}

inline constexpr double kStefanBoltzmann = 5.670374419e-8;  // W m^-2 K^-4
inline constexpr double kGasConstant = 8.31446261815324;    // J mol^-1 K^-1
inline constexpr double kAtmospherePa = 101325.0;

// ---------------------------------------------------------------------------
// Vacuum system
//
// Governing equation -- the vacuum throughput (pump-down) equation:
//
//     V dP/dt = Q_in + Q_leak - S_eff(P) * P
//
// where V is chamber volume (m^3), Q terms are gas throughput (Pa m^3/s), and
// S_eff is the effective volumetric pumping speed at the chamber (m^3/s). The
// steady state is P = (Q_in + Q_leak) / S_eff, which is the relation a process
// engineer actually uses to pick a throttle position for a target pressure.
//
// S_eff is built from two series elements, which is the correct arithmetic for
// vacuum conductances in series:
//
//     1 / S_eff = 1 / S_pump + 1 / C_valve
//
// Assumptions and their limits:
//   * Single well-mixed volume. No spatial pressure gradient, so this says
//     nothing about showerhead-to-exhaust distribution.
//   * Isothermal gas at the chamber wall temperature. Pump-down is in reality
//     slightly non-isothermal.
//   * Two pumping regimes, switched at a crossover pressure: a roughing pump
//     above it and a turbomolecular pump below. A real system also has a
//     transitional (viscous-to-molecular) regime that this does not model.
//   * The turbo stage approaches an ultimate pressure P_base, modelled as
//     S(P) = S_max * (1 - P_base / P). This is the standard way an ultimate
//     pressure is folded into a constant-speed pump curve.
// ---------------------------------------------------------------------------

struct VacuumConfig {
    double chamber_volume_m3 = 0.05;          // ~50 litre process chamber
    double turbo_speed_m3_s = 1.2;            // 1200 l/s turbomolecular pump
    double rough_speed_m3_s = 0.012;          // 12 l/s dry roughing pump
    double crossover_pa = 10.0;               // above this, rough; below, turbo
    double base_pressure_pa = 1.0e-4;         // ultimate pressure of the turbo
    double valve_max_conductance_m3_s = 2.0;  // throttle valve, fully open
    double valve_min_fraction = 0.002;        // a closed valve still leaks a little
    double leak_rate_pa_m3_s = 2.0e-6;        // baseline real leak plus outgassing
};

class VacuumModel {
public:
    explicit VacuumModel(const VacuumConfig& cfg);

    // Advances the pressure by dt seconds. gas_flow_sccm is the total inflow
    // from the gas delivery system; valve_position is 0..1.
    //
    // Integration: the ODE is stiff when the valve is wide open (time constant
    // V/S_eff can be ~25 ms) relative to the 50 ms simulation step, so this
    // uses an exponential (analytic) step rather than explicit Euler. Holding
    // Q and S constant across the step, the exact solution is
    //
    //     P(t+dt) = P_ss + (P(t) - P_ss) * exp(-dt * S_eff / V)
    //
    // which is unconditionally stable and exact for a constant-coefficient
    // step. Explicit Euler at dt=50 ms would oscillate or diverge here, and
    // getting that wrong would show up as a nonsense pressure trace.
    void step(double dt_s, double gas_flow_sccm, double valve_position);

    // Opens the chamber to atmosphere (venting). Pressure rises toward one
    // atmosphere with the configured vent conductance.
    void vent_step(double dt_s, double vent_conductance_m3_s = 0.01);

    double pressure_pa() const { return pressure_pa_; }
    void set_pressure_pa(double p);

    // Effective pumping speed at the current pressure and valve position.
    double effective_pump_speed_m3_s(double valve_position) const;
    // Steady-state pressure for a given inflow and valve position. Solved by
    // bisection because S_eff depends on P.
    double steady_state_pressure_pa(double gas_flow_sccm, double valve_position) const;

    // Additional leak throughput injected by a fault, on top of the baseline.
    void set_extra_leak_pa_m3_s(double q) { extra_leak_pa_m3_s_ = q; }
    double extra_leak_pa_m3_s() const { return extra_leak_pa_m3_s_; }

    const VacuumConfig& config() const { return cfg_; }

private:
    double pump_speed_at(double pressure_pa) const;

    VacuumConfig cfg_;
    double pressure_pa_;
    double extra_leak_pa_m3_s_ = 0.0;
};

// ---------------------------------------------------------------------------
// Thermal system: two lumped nodes, the chuck (electrostatic chuck plus its
// cooled base) and the wafer.
//
//   C_chuck  dT_c/dt = P_heater - h_cool (T_c - T_coolant) - K_he (T_c - T_w)
//   C_wafer  dT_w/dt = K_he (T_c - T_w) + P_plasma - e sigma A (T_w^4 - T_wall^4)
//
// K_he is the backside helium conduction coupling (W/K). It is the dominant
// path by design in a real tool and is strongly pressure dependent, which is
// modelled: with no helium the wafer decouples from the chuck and heats much
// faster under plasma load.
//
// Default parameters are derived from physical quantities rather than picked:
// a 300 mm, 775 um silicon wafer has area 0.0707 m^2, mass 0.128 kg and heat
// capacity 89 J/K (c_p = 700 J/kg/K); an aluminium chuck of a few kilograms
// gives ~4500 J/K. The resulting time constants are ~1.3 s for the wafer and
// ~60 s for the chuck, which is the right separation of scales.
//
// Assumptions and their limits:
//   * Uniform temperature within each node. This model therefore cannot say
//     anything about centre-to-edge thermal non-uniformity; the radial
//     non-uniformity in the etch model is imposed separately and is not
//     derived from this.
//   * Constant heat capacities and a linear coolant coefficient.
//   * Radiation only from wafer to wall, grey-body, view factor 1.
// ---------------------------------------------------------------------------

struct ThermalConfig {
    double chuck_heat_capacity_j_k = 4500.0;
    double wafer_heat_capacity_j_k = 89.0;
    double coolant_coupling_w_k = 75.0;     // chuck to coolant, gives tau ~60 s
    double coolant_temperature_k = 293.15;  // 20 degC
    double wall_temperature_k = 333.15;     // 60 degC heated wall
    double he_coupling_max_w_k = 70.7;      // 1000 W/m^2/K over 0.0707 m^2
    double he_coupling_min_w_k = 0.8;       // radiative-only coupling, no helium
    double he_half_pressure_pa = 400.0;     // backside pressure for half coupling
    double wafer_area_m2 = 0.070686;        // pi * 0.15^2
    double wafer_emissivity = 0.7;
    double plasma_coupling_fraction = 0.30;  // share of RF power reaching the wafer
    // The chuck temperature actuator has authority in BOTH directions, which
    // is what an electrostatic chuck with a recirculating chiller actually
    // has. Modelling heating only leaves the loop unable to reject the plasma
    // heat load: with a 75 W/K coolant coupling, holding 338 K against a 293 K
    // coolant needs 3375 W of steady heating, so a heater-only actuator sized
    // at 3000 W saturates permanently and the chuck simply settles wherever
    // the heat balance puts it. The loop then has no authority at all, which
    // is both wrong and uninteresting -- a saturated actuator cannot show the
    // leading-indicator behaviour that makes actuator telemetry useful.
    double heater_max_w = 5000.0;
    double cooler_max_w = 1500.0;
};

class ThermalModel {
public:
    explicit ThermalModel(const ThermalConfig& cfg);

    // dt_s              simulation step
    // thermal_power_w   commanded chuck thermal power, clamped to
    //                   [-cooler_max_w, heater_max_w]. Positive is heating,
    //                   negative is active cooling by the chiller.
    // rf_power_w        RF power delivered to the plasma
    // he_pressure_pa    backside helium pressure, 0 when helium is off
    void step(double dt_s, double thermal_power_w, double rf_power_w, double he_pressure_pa);

    double chuck_temperature_k() const { return chuck_k_; }
    double wafer_temperature_k() const { return wafer_k_; }
    void set_temperatures_k(double chuck_k, double wafer_k);

    // Backside helium conduction coupling at a given pressure. Saturating
    // (Langmuir-like) form: K = K_min + (K_max - K_min) * p / (p + p_half).
    double he_coupling_w_k(double he_pressure_pa) const;

    // Heater degradation fault: multiplies the delivered power when HEATING.
    // 1.0 is healthy; 0.85 means the heater delivers 15% less than commanded.
    // Cooling is unaffected, because a failing resistive heating element does
    // not impair the chiller.
    void set_heater_efficiency(double eff);
    double heater_efficiency() const { return heater_efficiency_; }

    const ThermalConfig& config() const { return cfg_; }

private:
    ThermalConfig cfg_;
    double chuck_k_;
    double wafer_k_;
    double heater_efficiency_ = 1.0;
};

// ---------------------------------------------------------------------------
// Mass flow controller: first-order lag with a slew-rate limit.
//
//     dQ/dt = clamp((Q_set - Q) / tau, -slew, +slew)
//
// A real MFC is a closed-loop thermal or pressure-based sensor plus a valve,
// and its step response is dominated by exactly these two effects, so this is
// a fair reduced model of the behaviour that matters to the chamber: the
// chamber does not see the commanded flow instantly.
//
// The calibration-drift fault multiplies delivered flow relative to indicated
// flow, which is the realistic failure: the *reported* value stays at
// setpoint while the chamber receives something else. That makes the fault
// invisible in the flow sensor and visible only in pressure, which is the
// interesting case for a detector.
// ---------------------------------------------------------------------------

struct MfcConfig {
    double max_flow_sccm = 500.0;
    double time_constant_s = 0.15;
    double slew_sccm_per_s = 2000.0;
    double zero_offset_sccm = 0.0;
};

class MfcModel {
public:
    MfcModel() = default;
    explicit MfcModel(const MfcConfig& cfg) : cfg_(cfg) {}

    void step(double dt_s);
    void set_setpoint_sccm(double sccm);

    double setpoint_sccm() const { return setpoint_sccm_; }
    // What the MFC reports to the control system.
    double indicated_flow_sccm() const { return flow_sccm_ + cfg_.zero_offset_sccm; }
    // What the chamber actually receives. Differs from the indication under a
    // calibration-drift fault.
    double delivered_flow_sccm() const { return flow_sccm_ * calibration_factor_; }

    void set_calibration_factor(double f);
    double calibration_factor() const { return calibration_factor_; }

    const MfcConfig& config() const { return cfg_; }

private:
    MfcConfig cfg_;
    double setpoint_sccm_ = 0.0;
    double flow_sccm_ = 0.0;
    double calibration_factor_ = 1.0;
};

// ---------------------------------------------------------------------------
// RF generator and matching network.
//
// Forward power follows the setpoint with a first-order lag. Reflected power
// models the matching network tuning in: after a setpoint change the
// reflection coefficient starts at an untuned value and decays exponentially
// to a small residual. Delivered power is forward minus reflected, which is
// what couples into the plasma and therefore into the thermal and etch models.
//
// This is a behavioural model of the *power delivery*, not an electrical model
// of the match network. It does not model impedance, harmonics, or plasma
// ignition transients beyond a settling time.
// ---------------------------------------------------------------------------

struct RfConfig {
    double max_power_w = 3000.0;
    double power_time_constant_s = 0.05;
    double match_time_constant_s = 0.40;
    double untuned_reflection = 0.35;   // reflection coefficient right after a change
    double residual_reflection = 0.01;  // tuned steady state
};

class RfModel {
public:
    RfModel() = default;
    explicit RfModel(const RfConfig& cfg) : cfg_(cfg) {}

    void step(double dt_s);
    void set_setpoint_w(double watts);

    double forward_power_w() const { return forward_w_; }
    double reflected_power_w() const { return forward_w_ * reflection_; }
    double delivered_power_w() const { return forward_w_ * (1.0 - reflection_); }
    double reflection_coefficient() const { return reflection_; }
    bool is_settled() const;

    // Match-network degradation fault: raises the reflection the match can
    // settle to, so delivered power falls short of forward power.
    void set_residual_reflection(double r);

    const RfConfig& config() const { return cfg_; }

private:
    RfConfig cfg_;
    double setpoint_w_ = 0.0;
    double forward_w_ = 0.0;
    double reflection_ = 0.0;
};

// ---------------------------------------------------------------------------
// Etch / deposition rate.
//
// PHENOMENOLOGICAL. The functional form is the one commonly used to summarize
// a plasma process response -- a power law in ion flux (RF power) and
// reactant supply (flow), an inverse power law in pressure, and an Arrhenius
// surface-temperature term:
//
//   R(T, P_rf, F, p) = R_ref
//                      * (P_rf / P_rf_ref)^alpha
//                      * (F / F_ref)^beta
//                      * (p / p_ref)^gamma
//                      * exp(-(Ea/R) (1/T - 1/T_ref))
//
// The exponents and R_ref here are ILLUSTRATIVE VALUES CHOSEN TO PRODUCE
// PLAUSIBLE OUTPUT MAGNITUDES. They are not fitted to measured data from any
// process. Treat the absolute numbers as arbitrary and only the *structure* --
// which input moves the rate, in which direction, with what sensitivity -- as
// meaningful.
//
// Radial profile: the rate across the wafer is given an imposed quadratic plus
// quartic radial shape whose centre-to-edge asymmetry grows as pressure moves
// away from the recipe target. This is an imposed shape, NOT a transport
// calculation; it exists so that a pressure excursion degrades measured
// uniformity the way it would on a real tool, giving WaferVision and FabPredict
// something causally connected to find.
// ---------------------------------------------------------------------------

struct RateConfig {
    double reference_rate_nm_min = 500.0;
    double ref_rf_power_w = 1500.0;
    double ref_flow_sccm = 200.0;
    double ref_pressure_pa = 2.67;  // ~20 mTorr
    // The reference temperature is the steady-state WAFER temperature the
    // reference recipe produces, not the chuck setpoint. Those differ by
    // about 8 K: the wafer sits above the chuck because plasma deposits
    // roughly 0.3 * P_rf into it and the backside helium conducts only so
    // fast. Defining the reference at the chuck setpoint instead (338.15 K)
    // makes the Arrhenius term evaluate at 1.16 rather than 1.0 at nominal
    // conditions, which biases every simulated result about 14% high -- a
    // mistake this project made and that the chamber tests caught.
    double ref_temperature_k = 346.15;       // 73 degC at the wafer surface
    double rf_exponent = 0.80;               // alpha
    double flow_exponent = 0.30;             // beta
    double pressure_exponent = -0.20;        // gamma
    double activation_energy_j_mol = 1.8e4;  // modest surface-reaction barrier
    // Imposed radial shape coefficients, at the reference pressure.
    double radial_quadratic = -0.012;
    double radial_quartic = 0.004;
    // Extra centre-to-edge asymmetry per fractional pressure deviation.
    double radial_pressure_sensitivity = 0.55;
    std::size_t radial_zones = 9;
};

// Result of integrating the rate model across one recipe step.
struct RateProfile {
    double mean_rate_nm_min = 0.0;
    // Rate in each equal-area radial zone, centre first.
    std::vector<double> zone_rate_nm_min;
    // 1-sigma non-uniformity across zones, as a percentage of the mean.
    double nonuniformity_pct = 0.0;
};

class RateModel {
public:
    RateModel() = default;
    explicit RateModel(const RateConfig& cfg) : cfg_(cfg) {}

    // Instantaneous rate at the wafer centre, nm/min. Returns 0 when the
    // plasma is off (delivered RF power at or below zero) rather than
    // extrapolating the power law to zero power, where it is meaningless.
    double center_rate_nm_min(double wafer_temperature_k, double rf_delivered_w, double flow_sccm,
                              double pressure_pa) const;

    // Full radial profile at an operating point.
    RateProfile profile(double wafer_temperature_k, double rf_delivered_w, double flow_sccm,
                        double pressure_pa) const;

    // Normalized radius of the centre of equal-area zone i, for a wafer
    // divided into radial_zones() annuli of equal area.
    double zone_normalized_radius(std::size_t zone) const;
    std::size_t radial_zones() const { return cfg_.radial_zones; }

    const RateConfig& config() const { return cfg_; }

private:
    double radial_factor(double normalized_radius, double pressure_pa) const;

    RateConfig cfg_;
};

// Accumulates etched depth or deposited thickness over a recipe step by
// integrating the zone rates. Keeps per-zone totals so the final uniformity
// reflects the whole step rather than the operating point at its end -- which
// matters when a fault drifts the process mid-step.
class RateIntegrator {
public:
    explicit RateIntegrator(std::size_t zones);

    void accumulate(const RateProfile& p, double dt_s);
    void reset();

    double mean_thickness_nm() const;
    // 1-sigma non-uniformity of accumulated thickness, percent of the mean.
    double nonuniformity_pct() const;
    const std::vector<double>& zone_thickness_nm() const { return zone_nm_; }
    double elapsed_s() const { return elapsed_s_; }

private:
    std::vector<double> zone_nm_;
    double elapsed_s_ = 0.0;
};

// ---------------------------------------------------------------------------
// Rotating-machinery health: vibration, rotor speed and motor current.
// ---------------------------------------------------------------------------

struct PumpHealthConfig {
    double baseline_rms_m_s2 = 0.35;
    double wear_gain_m_s2 = 4.0;    // RMS added at full wear
    double wear_exponent = 2.0;     // wear grows superlinearly in its effect
    double load_sensitivity = 0.4;  // extra RMS at full pumping load

    double nominal_rotor_rpm = 27000.0;  // turbomolecular pump rotor speed
    double rpm_load_droop = 0.015;       // fractional speed loss at full load
    double rpm_wear_droop = 0.04;        // fractional speed loss at full wear

    double motor_base_current_a = 0.8;
    double motor_load_current_a = 0.5;  // added at full load
    double motor_wear_current_a = 1.1;  // added at full wear (friction)
};

// Behavioural health model for the rotating vacuum stage.
//
// Not a structural or electromechanical model. It synthesizes the three signals
// a predictive-maintenance system would actually watch on a turbomolecular
// pump -- vibration RMS, rotor speed and motor current -- as functions of a
// wear state in [0, 1] and the instantaneous pumping load. The forms are
// chosen for the right qualitative behaviour: bearing wear raises broadband
// vibration superlinearly and raises motor current through friction, while
// pulling rotor speed slightly down.
//
// It exists so FabPredict has signals whose slow drift is a genuine leading
// indicator rather than noise, and so that one underlying cause (wear) moves
// three correlated signals -- which is what a multivariate detector should be
// able to exploit and a single-signal threshold should not.
class PumpHealthModel {
public:
    PumpHealthModel() = default;
    explicit PumpHealthModel(const PumpHealthConfig& cfg) : cfg_(cfg) {}

    // pump_load is 0..1, the fraction of maximum throughput the pump is moving.
    double vibration_rms_m_s2(double pump_load) const;
    double rotor_speed_rpm(double pump_load) const;
    double motor_current_a(double pump_load) const;

    void set_wear_state(double wear);  // clamped to [0, 1]
    double wear_state() const { return wear_; }

    const PumpHealthConfig& config() const { return cfg_; }

private:
    PumpHealthConfig cfg_;
    double wear_ = 0.0;
};

}  // namespace fabtwin

#endif  // FABTWIN_MODELS_HPP
