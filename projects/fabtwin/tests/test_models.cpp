// Tests for the FabTwin physical models.
//
// These check the models against the relations they claim to implement, not
// against remembered output. A vacuum model is tested by asserting that its
// steady state equals Q/S from the throughput equation; a thermal model by
// asserting its step response reaches 63.2% of the final value after one
// computed time constant. That way a test failure means the physics is wrong,
// not that a number moved.

#include "fabtwin/models.hpp"

#include "fabsim/test_harness.hpp"

#include <cmath>
#include <stdexcept>
#include <vector>

using namespace fabtwin;

// ---------------------------------------------------------------------------
// Unit conversions
// ---------------------------------------------------------------------------

FABSIM_TEST(unit_conversions_round_trip) {
    CHECK_REL(pa_to_mtorr(kPaPerTorr), 1000.0, 1e-12);
    CHECK_REL(mtorr_to_pa(1000.0), kPaPerTorr, 1e-12);
    CHECK_NEAR(mtorr_to_pa(pa_to_mtorr(2.67)), 2.67, 1e-12);
    CHECK_NEAR(k_to_degc(273.15), 0.0, 1e-12);
    CHECK_NEAR(degc_to_k(65.0), 338.15, 1e-12);
    CHECK_NEAR(k_to_degc(346.15), 73.0, 1e-12);
    // 1 sccm at STP is 1.68875e-3 Pa m^3/s.
    CHECK_REL(kPaM3PerSecPerSccm, 1.68875e-3, 1e-6);
}

// ---------------------------------------------------------------------------
// VacuumModel
// ---------------------------------------------------------------------------

FABSIM_TEST(vacuum_rejects_invalid_configuration) {
    VacuumConfig c;
    c.chamber_volume_m3 = 0.0;
    CHECK_THROWS_AS(VacuumModel(c), std::invalid_argument);
    c = VacuumConfig{};
    c.turbo_speed_m3_s = -1.0;
    CHECK_THROWS_AS(VacuumModel(c), std::invalid_argument);
    c = VacuumConfig{};
    c.crossover_pa = c.base_pressure_pa;  // not above base
    CHECK_THROWS_AS(VacuumModel(c), std::invalid_argument);
}

FABSIM_TEST(vacuum_series_conductance_is_the_harmonic_sum) {
    // 1/S_eff = 1/S_pump + 1/C_valve is the defining relation; check it
    // against an independent evaluation at a pressure in the turbo regime.
    VacuumConfig c;
    c.turbo_speed_m3_s = 1.2;
    c.valve_max_conductance_m3_s = 2.0;
    c.valve_min_fraction = 0.0;
    VacuumModel v(c);
    v.set_pressure_pa(2.67);

    const double s_pump = c.turbo_speed_m3_s * (1.0 - c.base_pressure_pa / 2.67);
    const double expected_open = 1.0 / (1.0 / s_pump + 1.0 / 2.0);
    CHECK_REL(v.effective_pump_speed_m3_s(1.0), expected_open, 1e-12);

    const double c_half = 2.0 * 0.5;
    const double expected_half = 1.0 / (1.0 / s_pump + 1.0 / c_half);
    CHECK_REL(v.effective_pump_speed_m3_s(0.5), expected_half, 1e-12);

    // Throttling must reduce the speed, and the series result must always be
    // below either element alone.
    CHECK_LT(v.effective_pump_speed_m3_s(0.5), v.effective_pump_speed_m3_s(1.0));
    CHECK_LT(v.effective_pump_speed_m3_s(1.0), s_pump);
}

FABSIM_TEST(vacuum_valve_position_is_clamped) {
    VacuumModel v(VacuumConfig{});
    v.set_pressure_pa(2.67);
    CHECK_NEAR(v.effective_pump_speed_m3_s(-5.0), v.effective_pump_speed_m3_s(0.0), 1e-15);
    CHECK_NEAR(v.effective_pump_speed_m3_s(5.0), v.effective_pump_speed_m3_s(1.0), 1e-15);
}

FABSIM_TEST(vacuum_steady_state_matches_the_throughput_equation) {
    // The whole point of the model: P_ss = (Q_in + Q_leak) / S_eff(P_ss).
    VacuumConfig c;
    VacuumModel v(c);
    const double flow = 200.0;        // sccm
    const double valve = 0.45;
    const double p_ss = v.steady_state_pressure_pa(flow, valve);

    v.set_pressure_pa(p_ss);
    const double q = flow * kPaM3PerSecPerSccm + c.leak_rate_pa_m3_s;
    const double s_eff = v.effective_pump_speed_m3_s(valve);
    CHECK_REL(p_ss, q / s_eff, 1e-9);

    // Integrating from a different pressure must converge to the same value.
    v.set_pressure_pa(50.0);
    for (int i = 0; i < 20000; ++i) v.step(0.05, flow, valve);
    CHECK_REL(v.pressure_pa(), p_ss, 1e-6);
}

FABSIM_TEST(vacuum_steady_state_is_monotone_in_flow_and_valve) {
    VacuumModel v(VacuumConfig{});
    v.set_pressure_pa(2.67);
    const double p_low_flow = v.steady_state_pressure_pa(100.0, 0.5);
    const double p_high_flow = v.steady_state_pressure_pa(400.0, 0.5);
    CHECK_LT(p_low_flow, p_high_flow);

    const double p_open = v.steady_state_pressure_pa(200.0, 1.0);
    const double p_throttled = v.steady_state_pressure_pa(200.0, 0.2);
    CHECK_LT(p_open, p_throttled);
}

FABSIM_TEST(vacuum_pumpdown_is_monotone_and_reaches_its_hold_pressure) {
    VacuumModel v(VacuumConfig{});
    CHECK_REL(v.pressure_pa(), kAtmospherePa, 1e-12);

    // The floor of a pump-down is not the ultimate pressure of the pump: it is
    // the pressure at which the pump exactly balances the leak and outgassing
    // load, Q_leak = S_eff(P) * P. Below roughly twice that, the trace is in
    // its asymptotic tail and the fixed-point iteration implied by evaluating
    // S_eff at the current pressure wobbles at the 1e-9 relative level, so
    // strict monotonicity is only asserted above that band.
    const double hold = v.steady_state_pressure_pa(0.0, 1.0);
    CHECK_GT(hold, v.config().base_pressure_pa);

    double previous = v.pressure_pa();
    double t = 0.0;
    bool reached_transfer = false;
    for (int i = 0; i < 40000; ++i) {  // 2000 simulated seconds
        v.step(0.05, 0.0, 1.0);
        t += 0.05;
        if (previous > 2.0 * hold) {
            CHECK_LE(v.pressure_pa(), previous + 1e-12);
        }
        previous = v.pressure_pa();
        if (v.pressure_pa() <= 0.05 && !reached_transfer) {
            reached_transfer = true;
            // Pump-down to the transfer threshold should take tens of seconds
            // with a 12 l/s rough pump on a 50 litre chamber, not milliseconds
            // or hours. This catches a units error in either direction.
            CHECK_GT(t, 10.0);
            CHECK_LT(t, 600.0);
        }
    }
    CHECK(reached_transfer);
    CHECK_GE(v.pressure_pa(), v.config().base_pressure_pa);
    CHECK_REL(v.pressure_pa(), hold, 1e-3);
}

FABSIM_TEST(vacuum_never_goes_below_its_ultimate_pressure) {
    VacuumModel v(VacuumConfig{});
    v.set_pressure_pa(1.0e-3);
    for (int i = 0; i < 100000; ++i) v.step(0.05, 0.0, 1.0);
    CHECK_GE(v.pressure_pa(), v.config().base_pressure_pa);
}

FABSIM_TEST(vacuum_exponential_step_is_stable_at_a_coarse_step) {
    // The reason the model uses an analytic step rather than explicit Euler:
    // with the valve wide open the time constant V/S is about 42 ms, so Euler
    // at dt=0.05 s would ring and at dt=1 s would diverge outright. Here the
    // step is 1 s -- roughly 24 time constants -- and the trace must still be
    // bounded, positive and convergent.
    //
    // Monotonicity is NOT asserted in the asymptotic tail: once the pump
    // speed has collapsed toward zero near the hold pressure, a coarse step
    // resolves the leak-versus-pumping balance only to within Q_leak*dt/V,
    // which at dt=1 s is 4e-5 Pa. That is a documented consequence of a
    // coarse step on a stiff system, not an instability -- and it is why
    // ToolConfig warns when run.dt_s exceeds the fastest modelled constant.
    VacuumModel v(VacuumConfig{});
    const double hold = v.steady_state_pressure_pa(0.0, 1.0);
    v.set_pressure_pa(10.0);
    const double leak_step = v.config().leak_rate_pa_m3_s * 1.0 / v.config().chamber_volume_m3;

    double previous = v.pressure_pa();
    for (int i = 0; i < 500; ++i) {
        v.step(1.0, 0.0, 1.0);
        const double p = v.pressure_pa();
        CHECK(std::isfinite(p));
        CHECK_GT(p, 0.0);
        CHECK_LT(p, 11.0);                       // never grows away from the start
        CHECK_LE(p, previous + leak_step * 1.01);  // no divergent oscillation
        previous = p;
    }
    // ...and it has converged to the hold pressure, to within the coarse-step
    // resolution limit.
    CHECK_NEAR(v.pressure_pa(), hold, leak_step);
}

FABSIM_TEST(vacuum_leak_raises_the_hold_pressure) {
    VacuumModel healthy(VacuumConfig{});
    VacuumModel leaky(VacuumConfig{});
    leaky.set_extra_leak_pa_m3_s(1.0e-3);
    CHECK_REL(leaky.extra_leak_pa_m3_s(), 1.0e-3, 1e-12);

    healthy.set_pressure_pa(1.0);
    leaky.set_pressure_pa(1.0);
    for (int i = 0; i < 4000; ++i) {
        healthy.step(0.05, 0.0, 1.0);
        leaky.step(0.05, 0.0, 1.0);
    }
    CHECK_GT(leaky.pressure_pa(), healthy.pressure_pa());
    // ...and the leaky hold pressure matches Q_leak / S_eff.
    const double s_eff = leaky.effective_pump_speed_m3_s(1.0);
    const double q = leaky.config().leak_rate_pa_m3_s + 1.0e-3;
    CHECK_REL(leaky.pressure_pa(), q / s_eff, 1e-3);
}

FABSIM_TEST(vacuum_venting_approaches_atmosphere) {
    VacuumModel v(VacuumConfig{});
    v.set_pressure_pa(0.1);
    double previous = v.pressure_pa();
    for (int i = 0; i < 20000; ++i) {
        v.vent_step(0.05);
        CHECK_GE(v.pressure_pa(), previous - 1e-9);
        previous = v.pressure_pa();
    }
    CHECK_REL(v.pressure_pa(), kAtmospherePa, 1e-6);
}

FABSIM_TEST(vacuum_rejects_invalid_step_arguments) {
    VacuumModel v(VacuumConfig{});
    CHECK_THROWS_AS(v.step(0.0, 100.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(v.step(-1.0, 100.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(v.step(0.05, -1.0, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(v.vent_step(0.05, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(v.set_pressure_pa(0.0), std::invalid_argument);
}

// ---------------------------------------------------------------------------
// ThermalModel
// ---------------------------------------------------------------------------

FABSIM_TEST(thermal_helium_coupling_saturates) {
    ThermalModel t(ThermalConfig{});
    const ThermalConfig& c = t.config();
    // No helium: only the radiative floor.
    CHECK_NEAR(t.he_coupling_w_k(0.0), c.he_coupling_min_w_k, 1e-12);
    // At the half pressure, halfway between min and max.
    const double half = c.he_coupling_min_w_k +
                        0.5 * (c.he_coupling_max_w_k - c.he_coupling_min_w_k);
    CHECK_REL(t.he_coupling_w_k(c.he_half_pressure_pa), half, 1e-12);
    // Monotone and bounded.
    CHECK_LT(t.he_coupling_w_k(100.0), t.he_coupling_w_k(1000.0));
    CHECK_LT(t.he_coupling_w_k(1.0e6), c.he_coupling_max_w_k);
    // A negative pressure is treated as no helium rather than extrapolated.
    CHECK_NEAR(t.he_coupling_w_k(-10.0), c.he_coupling_min_w_k, 1e-12);
}

FABSIM_TEST(thermal_chuck_reaches_the_predicted_steady_state) {
    // Heater on, no plasma, no wafer coupling to speak of: at equilibrium
    // P_heater = h_cool (T_chuck - T_coolant), so T = T_coolant + P/h.
    ThermalConfig c;
    ThermalModel t(c);
    const double power = 1500.0;
    for (int i = 0; i < 200000; ++i) t.step(0.05, power, 0.0, 0.0);

    // The wafer node also draws heat, but it reaches equilibrium with the
    // chuck, so at steady state the whole heater power leaves through the
    // coolant and the radiative path.
    const double chuck = t.chuck_temperature_k();
    const double wafer = t.wafer_temperature_k();
    const double radiative = c.wafer_emissivity * kStefanBoltzmann * c.wafer_area_m2 *
                             (std::pow(wafer, 4.0) - std::pow(c.wall_temperature_k, 4.0));
    CHECK_LE(power, c.heater_max_w);  // the test point must be inside the actuator range
    const double coolant_flux = c.coolant_coupling_w_k * (chuck - c.coolant_temperature_k);
    CHECK_REL(coolant_flux + radiative, power, 1e-3);
    CHECK_GT(chuck, c.coolant_temperature_k);
}

FABSIM_TEST(thermal_step_response_matches_its_time_constant) {
    // Chuck time constant is C / (h_cool + K_he). Check the classic 63.2%
    // crossing, which is a property of a first-order system and not of this
    // particular code.
    ThermalConfig c;
    c.he_coupling_min_w_k = 0.0;
    c.he_coupling_max_w_k = 0.0;  // decouple the wafer so the chuck is pure first-order
    c.wafer_emissivity = 0.0;
    ThermalModel t(c);
    const double power = 1500.0;
    const double final_k = c.coolant_temperature_k + power / c.coolant_coupling_w_k;
    const double tau = c.chuck_heat_capacity_j_k / c.coolant_coupling_w_k;
    const double start = t.chuck_temperature_k();

    double elapsed = 0.0;
    while (elapsed < tau) {
        t.step(0.05, power, 0.0, 0.0);
        elapsed += 0.05;
    }
    const double expected = start + 0.632 * (final_k - start);
    CHECK_REL(t.chuck_temperature_k(), expected, 0.01);
}

FABSIM_TEST(thermal_wafer_heats_under_plasma_and_tracks_the_chuck) {
    ThermalConfig c;
    ThermalModel t(c);
    // With helium on, the wafer is tightly coupled and sits just above the
    // chuck under plasma load.
    for (int i = 0; i < 60000; ++i) t.step(0.05, 1500.0, 1500.0, 1333.0);
    const double chuck = t.chuck_temperature_k();
    const double wafer = t.wafer_temperature_k();
    CHECK_GT(wafer, chuck);
    CHECK_LT(wafer - chuck, 40.0);

    // With helium off, the wafer decouples and runs much hotter for the same
    // plasma power. This is the physically important behaviour: losing
    // backside helium is a real and serious failure.
    ThermalModel t2(c);
    for (int i = 0; i < 60000; ++i) t2.step(0.05, 1500.0, 1500.0, 0.0);
    CHECK_GT(t2.wafer_temperature_k() - t2.chuck_temperature_k(), wafer - chuck);
}

FABSIM_TEST(thermal_heater_degradation_lowers_the_steady_state) {
    ThermalConfig c;
    ThermalModel healthy(c);
    ThermalModel degraded(c);
    degraded.set_heater_efficiency(0.75);
    CHECK_NEAR(degraded.heater_efficiency(), 0.75, 1e-12);

    for (int i = 0; i < 120000; ++i) {
        healthy.step(0.05, 1500.0, 0.0, 1333.0);
        degraded.step(0.05, 1500.0, 0.0, 1333.0);
    }
    CHECK_LT(degraded.chuck_temperature_k(), healthy.chuck_temperature_k());
    // And it is the heat balance that moved it, not an offset: delivered power
    // is 75% of commanded, so the rise above coolant should be about 75% too.
    const double healthy_rise = healthy.chuck_temperature_k() - c.coolant_temperature_k;
    const double degraded_rise = degraded.chuck_temperature_k() - c.coolant_temperature_k;
    CHECK_REL(degraded_rise / healthy_rise, 0.75, 0.05);
}

FABSIM_TEST(thermal_power_is_clamped_to_its_limits_in_both_directions) {
    ThermalConfig c;
    ThermalModel at_limit(c);
    ThermalModel over_limit(c);
    for (int i = 0; i < 20000; ++i) {
        at_limit.step(0.05, c.heater_max_w, 0.0, 0.0);
        over_limit.step(0.05, c.heater_max_w * 10.0, 0.0, 0.0);
    }
    CHECK_NEAR(over_limit.chuck_temperature_k(), at_limit.chuck_temperature_k(), 1e-9);

    // Cooling is clamped the same way.
    ThermalModel at_cool_limit(c);
    ThermalModel over_cool_limit(c);
    for (int i = 0; i < 20000; ++i) {
        at_cool_limit.step(0.05, -c.cooler_max_w, 0.0, 0.0);
        over_cool_limit.step(0.05, -c.cooler_max_w * 10.0, 0.0, 0.0);
    }
    CHECK_NEAR(over_cool_limit.chuck_temperature_k(), at_cool_limit.chuck_temperature_k(), 1e-9);
}

FABSIM_TEST(negative_thermal_power_actively_cools_below_the_coolant) {
    // The chiller has real authority: with it running, the chuck sits below
    // the coolant temperature. A heater-only actuator could not do this, and
    // without it the temperature loop cannot reject the plasma heat load.
    ThermalConfig c;
    ThermalModel cooling(c);
    ThermalModel off(c);
    for (int i = 0; i < 200000; ++i) {
        cooling.step(0.05, -800.0, 0.0, 0.0);
        off.step(0.05, 0.0, 0.0, 0.0);
    }
    CHECK_LT(cooling.chuck_temperature_k(), off.chuck_temperature_k());
    CHECK_LT(cooling.chuck_temperature_k(), c.coolant_temperature_k);
    // At equilibrium the removed power equals the coolant flux plus the
    // radiative gain, so the depression is close to P/h.
    CHECK_REL(c.coolant_temperature_k - cooling.chuck_temperature_k(),
              800.0 / c.coolant_coupling_w_k, 0.05);
}

FABSIM_TEST(heater_degradation_does_not_impair_the_chiller) {
    // A failing resistive element reduces heating authority only.
    ThermalConfig c;
    ThermalModel healthy(c);
    ThermalModel degraded(c);
    degraded.set_heater_efficiency(0.5);
    for (int i = 0; i < 200000; ++i) {
        healthy.step(0.05, -800.0, 0.0, 0.0);
        degraded.step(0.05, -800.0, 0.0, 0.0);
    }
    CHECK_NEAR(degraded.chuck_temperature_k(), healthy.chuck_temperature_k(), 1e-9);
}

FABSIM_TEST(thermal_is_stable_at_a_coarse_step) {
    // Time acceleration can hand the model a coarse dt. The sub-stepping must
    // keep it stable rather than diverging.
    ThermalConfig c;
    ThermalModel t(c);
    for (int i = 0; i < 500; ++i) t.step(2.0, 1500.0, 1500.0, 1333.0);
    CHECK(std::isfinite(t.chuck_temperature_k()));
    CHECK(std::isfinite(t.wafer_temperature_k()));
    CHECK_GT(t.chuck_temperature_k(), 200.0);
    CHECK_LT(t.chuck_temperature_k(), 1000.0);
    CHECK_LT(t.wafer_temperature_k(), 1000.0);
}

FABSIM_TEST(thermal_rejects_invalid_arguments) {
    ThermalConfig c;
    c.chuck_heat_capacity_j_k = 0.0;
    CHECK_THROWS_AS(ThermalModel(c), std::invalid_argument);
    ThermalModel t(ThermalConfig{});
    CHECK_THROWS_AS(t.step(0.0, 100.0, 0.0, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(t.set_temperatures_k(-1.0, 300.0), std::invalid_argument);
}

// ---------------------------------------------------------------------------
// MfcModel
// ---------------------------------------------------------------------------

FABSIM_TEST(mfc_follows_its_setpoint_with_a_first_order_lag) {
    MfcConfig c;
    c.time_constant_s = 0.15;
    c.slew_sccm_per_s = 1.0e9;  // remove the slew limit so the lag dominates
    MfcModel m(c);
    m.set_setpoint_sccm(200.0);

    double elapsed = 0.0;
    while (elapsed < c.time_constant_s) {
        m.step(0.001);
        elapsed += 0.001;
    }
    // One time constant: 63.2% of the step.
    CHECK_REL(m.indicated_flow_sccm(), 0.632 * 200.0, 0.02);
    for (int i = 0; i < 10000; ++i) m.step(0.001);
    CHECK_REL(m.indicated_flow_sccm(), 200.0, 1e-6);
}

FABSIM_TEST(mfc_respects_its_slew_limit) {
    MfcConfig c;
    c.time_constant_s = 1.0e-6;  // effectively instant, so slew is the limit
    c.slew_sccm_per_s = 100.0;
    MfcModel m(c);
    m.set_setpoint_sccm(500.0);
    m.step(1.0);
    CHECK_NEAR(m.indicated_flow_sccm(), 100.0, 1e-9);
    m.step(1.0);
    CHECK_NEAR(m.indicated_flow_sccm(), 200.0, 1e-9);
}

FABSIM_TEST(mfc_setpoint_is_clamped_to_the_range) {
    MfcConfig c;
    c.max_flow_sccm = 500.0;
    MfcModel m(c);
    m.set_setpoint_sccm(10000.0);
    CHECK_NEAR(m.setpoint_sccm(), 500.0, 1e-12);
    m.set_setpoint_sccm(-50.0);
    CHECK_NEAR(m.setpoint_sccm(), 0.0, 1e-12);
}

FABSIM_TEST(mfc_calibration_drift_is_invisible_in_the_indication) {
    // The realistic failure mode: the MFC reports setpoint while delivering
    // something else. A detector watching the flow signal cannot see it; only
    // pressure moves.
    MfcModel m(MfcConfig{});
    m.set_setpoint_sccm(200.0);
    for (int i = 0; i < 1000; ++i) m.step(0.05);
    const double indicated_healthy = m.indicated_flow_sccm();

    m.set_calibration_factor(0.9);
    for (int i = 0; i < 1000; ++i) m.step(0.05);
    CHECK_NEAR(m.indicated_flow_sccm(), indicated_healthy, 1e-9);
    CHECK_REL(m.delivered_flow_sccm(), 0.9 * indicated_healthy, 1e-9);
}

FABSIM_TEST(mfc_zero_offset_shifts_only_the_indication) {
    MfcConfig c;
    c.zero_offset_sccm = 3.0;
    MfcModel m(c);
    m.set_setpoint_sccm(0.0);
    for (int i = 0; i < 100; ++i) m.step(0.05);
    CHECK_NEAR(m.indicated_flow_sccm(), 3.0, 1e-12);
    CHECK_NEAR(m.delivered_flow_sccm(), 0.0, 1e-12);
}

// ---------------------------------------------------------------------------
// RfModel
// ---------------------------------------------------------------------------

FABSIM_TEST(rf_power_settles_and_the_match_tunes_in) {
    RfConfig c;
    RfModel r(c);
    r.set_setpoint_w(1500.0);
    // Immediately after a setpoint change the match is detuned.
    CHECK_REL(r.reflection_coefficient(), c.untuned_reflection, 1e-12);
    CHECK(!r.is_settled());

    for (int i = 0; i < 2000; ++i) r.step(0.01);
    CHECK_REL(r.forward_power_w(), 1500.0, 1e-6);
    CHECK_REL(r.reflection_coefficient(), c.residual_reflection, 1e-3);
    CHECK(r.is_settled());
    CHECK_REL(r.delivered_power_w(), 1500.0 * (1.0 - c.residual_reflection), 1e-3);
    CHECK_REL(r.reflected_power_w(), 1500.0 * c.residual_reflection, 1e-3);
}

FABSIM_TEST(rf_match_degradation_reduces_delivered_power) {
    RfModel healthy(RfConfig{});
    RfModel degraded(RfConfig{});
    degraded.set_residual_reflection(0.18);
    healthy.set_setpoint_w(1500.0);
    degraded.set_setpoint_w(1500.0);
    for (int i = 0; i < 2000; ++i) {
        healthy.step(0.01);
        degraded.step(0.01);
    }
    CHECK_REL(degraded.forward_power_w(), healthy.forward_power_w(), 1e-6);
    CHECK_LT(degraded.delivered_power_w(), healthy.delivered_power_w());
    CHECK_GT(degraded.reflected_power_w(), healthy.reflected_power_w());
    // Forward power is unchanged, so only the reflected signal and the
    // delivered power reveal it.
    CHECK_REL(degraded.delivered_power_w(), 1500.0 * (1.0 - 0.18), 1e-3);
}

FABSIM_TEST(rf_power_off_is_clean) {
    RfModel r(RfConfig{});
    r.set_setpoint_w(1500.0);
    for (int i = 0; i < 2000; ++i) r.step(0.01);
    r.set_setpoint_w(0.0);
    for (int i = 0; i < 2000; ++i) r.step(0.01);
    CHECK_LT(r.forward_power_w(), 1.0);
    CHECK_NEAR(r.delivered_power_w(), 0.0, 1.0);
    CHECK(r.is_settled());
}

FABSIM_TEST(rf_setpoint_is_clamped) {
    RfConfig c;
    c.max_power_w = 3000.0;
    RfModel r(c);
    r.set_setpoint_w(99999.0);
    for (int i = 0; i < 5000; ++i) r.step(0.01);
    CHECK_REL(r.forward_power_w(), 3000.0, 1e-6);
}

// ---------------------------------------------------------------------------
// RateModel
// ---------------------------------------------------------------------------

FABSIM_TEST(rate_at_the_reference_point_is_the_reference_rate) {
    RateConfig c;
    RateModel m(c);
    const double r = m.center_rate_nm_min(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                          c.ref_pressure_pa);
    CHECK_REL(r, c.reference_rate_nm_min, 1e-12);
}

FABSIM_TEST(rate_responds_in_the_documented_direction) {
    RateConfig c;
    RateModel m(c);
    const double base = m.center_rate_nm_min(c.ref_temperature_k, c.ref_rf_power_w,
                                             c.ref_flow_sccm, c.ref_pressure_pa);
    // Positive RF exponent: more power, faster.
    CHECK_GT(m.center_rate_nm_min(c.ref_temperature_k, c.ref_rf_power_w * 1.5, c.ref_flow_sccm,
                                  c.ref_pressure_pa), base);
    // Positive flow exponent.
    CHECK_GT(m.center_rate_nm_min(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm * 1.5,
                                  c.ref_pressure_pa), base);
    // Negative pressure exponent: higher pressure, slower.
    CHECK_LT(m.center_rate_nm_min(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                  c.ref_pressure_pa * 1.5), base);
    // Arrhenius: hotter, faster.
    CHECK_GT(m.center_rate_nm_min(c.ref_temperature_k + 20.0, c.ref_rf_power_w, c.ref_flow_sccm,
                                  c.ref_pressure_pa), base);
    CHECK_LT(m.center_rate_nm_min(c.ref_temperature_k - 20.0, c.ref_rf_power_w, c.ref_flow_sccm,
                                  c.ref_pressure_pa), base);
}

FABSIM_TEST(rate_rf_exponent_is_the_configured_power_law) {
    // Doubling RF power must multiply the rate by 2^alpha exactly.
    RateConfig c;
    RateModel m(c);
    const double r1 = m.center_rate_nm_min(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                           c.ref_pressure_pa);
    const double r2 = m.center_rate_nm_min(c.ref_temperature_k, c.ref_rf_power_w * 2.0,
                                           c.ref_flow_sccm, c.ref_pressure_pa);
    CHECK_REL(r2 / r1, std::pow(2.0, c.rf_exponent), 1e-12);
}

FABSIM_TEST(rate_is_zero_with_no_plasma_or_no_gas) {
    RateConfig c;
    RateModel m(c);
    CHECK_NEAR(m.center_rate_nm_min(c.ref_temperature_k, 0.0, c.ref_flow_sccm, c.ref_pressure_pa),
               0.0, 0.0);
    CHECK_NEAR(m.center_rate_nm_min(c.ref_temperature_k, c.ref_rf_power_w, 0.0, c.ref_pressure_pa),
               0.0, 0.0);
    CHECK_NEAR(m.center_rate_nm_min(c.ref_temperature_k, -100.0, c.ref_flow_sccm,
                                    c.ref_pressure_pa), 0.0, 0.0);
    CHECK_THROWS_AS(m.center_rate_nm_min(-1.0, c.ref_rf_power_w, c.ref_flow_sccm,
                                         c.ref_pressure_pa), std::invalid_argument);
}

FABSIM_TEST(radial_zones_are_equal_area_and_ordered) {
    RateConfig c;
    c.radial_zones = 9;
    RateModel m(c);
    CHECK_EQ(m.radial_zones(), std::size_t(9));

    double previous = -1.0;
    for (std::size_t z = 0; z < 9; ++z) {
        const double r = m.zone_normalized_radius(z);
        CHECK_GT(r, previous);  // strictly increasing outward
        CHECK_GE(r, 0.0);
        CHECK_LE(r, 1.0);
        // Each zone centre must lie inside its own equal-area annulus.
        const double r_in = std::sqrt(static_cast<double>(z) / 9.0);
        const double r_out = std::sqrt(static_cast<double>(z + 1) / 9.0);
        CHECK_GE(r, r_in);
        CHECK_LE(r, r_out);
        previous = r;
    }
    CHECK_THROWS_AS(m.zone_normalized_radius(9), std::invalid_argument);
}

FABSIM_TEST(radial_profile_is_uniform_enough_at_the_reference_pressure) {
    RateConfig c;
    RateModel m(c);
    const RateProfile p = m.profile(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                    c.ref_pressure_pa);
    CHECK_EQ(p.zone_rate_nm_min.size(), c.radial_zones);
    CHECK_GT(p.mean_rate_nm_min, 0.0);
    // At the recipe pressure the imposed profile is near flat: a healthy tool
    // meets its 2.5% uniformity spec.
    CHECK_LT(p.nonuniformity_pct, 2.5);
    // Equal-area zones, so the zone mean is the area-weighted wafer mean.
    double sum = 0.0;
    for (double r : p.zone_rate_nm_min) sum += r;
    CHECK_REL(p.mean_rate_nm_min, sum / static_cast<double>(c.radial_zones), 1e-12);
}

FABSIM_TEST(pressure_excursion_degrades_uniformity) {
    // The causal link WaferVision and FabPredict both rely on: a pressure
    // excursion makes the radial profile worse, not just the mean rate lower.
    RateConfig c;
    RateModel m(c);
    const double on_target = m.profile(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                       c.ref_pressure_pa).nonuniformity_pct;
    const double high = m.profile(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                  c.ref_pressure_pa * 1.6).nonuniformity_pct;
    const double low = m.profile(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                 c.ref_pressure_pa * 0.5).nonuniformity_pct;
    CHECK_GT(high, on_target);
    CHECK_GT(low, on_target);
}

FABSIM_TEST(rate_profile_is_all_zero_with_the_plasma_off) {
    RateConfig c;
    RateModel m(c);
    const RateProfile p = m.profile(c.ref_temperature_k, 0.0, c.ref_flow_sccm, c.ref_pressure_pa);
    CHECK_NEAR(p.mean_rate_nm_min, 0.0, 0.0);
    CHECK_NEAR(p.nonuniformity_pct, 0.0, 0.0);
    CHECK_EQ(p.zone_rate_nm_min.size(), c.radial_zones);
}

// ---------------------------------------------------------------------------
// RateIntegrator
// ---------------------------------------------------------------------------

FABSIM_TEST(integrator_accumulates_rate_times_time) {
    RateConfig c;
    RateModel m(c);
    RateIntegrator acc(c.radial_zones);
    const RateProfile p = m.profile(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                    c.ref_pressure_pa);
    // 60 seconds at a constant profile is exactly one minute of removal, so
    // the accumulated mean thickness equals the profile mean rate. Note this
    // is the AREA-WEIGHTED mean across zones, which sits slightly below the
    // centre rate because the imposed radial profile is domed.
    for (int i = 0; i < 1200; ++i) acc.accumulate(p, 0.05);
    CHECK_REL(acc.elapsed_s(), 60.0, 1e-9);
    CHECK_REL(acc.mean_thickness_nm(), p.mean_rate_nm_min, 1e-9);
    CHECK_LT(p.mean_rate_nm_min, c.reference_rate_nm_min);
    CHECK_REL(p.mean_rate_nm_min, c.reference_rate_nm_min, 0.02);
    // Non-uniformity of accumulated thickness equals that of a constant rate.
    CHECK_REL(acc.nonuniformity_pct(), p.nonuniformity_pct, 1e-9);
}

FABSIM_TEST(integrator_reflects_the_whole_step_not_just_its_end) {
    // Half the step at the reference pressure and half at a drifted pressure
    // must give a result between the two, which is why the integrator keeps
    // per-zone totals instead of reading the final operating point.
    RateConfig c;
    RateModel m(c);
    const RateProfile good = m.profile(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                       c.ref_pressure_pa);
    const RateProfile drifted = m.profile(c.ref_temperature_k, c.ref_rf_power_w, c.ref_flow_sccm,
                                          c.ref_pressure_pa * 1.8);
    RateIntegrator acc(c.radial_zones);
    for (int i = 0; i < 600; ++i) acc.accumulate(good, 0.05);
    for (int i = 0; i < 600; ++i) acc.accumulate(drifted, 0.05);

    // 30 s of each, so one minute total: the mean of the two rates.
    const double expected = 0.5 * (good.mean_rate_nm_min + drifted.mean_rate_nm_min);
    CHECK_REL(acc.mean_thickness_nm(), expected, 1e-9);
    CHECK_GT(acc.nonuniformity_pct(), good.nonuniformity_pct);
    CHECK_LT(acc.nonuniformity_pct(), drifted.nonuniformity_pct);
}

FABSIM_TEST(integrator_resets_and_validates) {
    RateIntegrator acc(9);
    RateProfile p;
    p.zone_rate_nm_min.assign(9, 500.0);
    p.mean_rate_nm_min = 500.0;
    acc.accumulate(p, 60.0);
    CHECK_REL(acc.mean_thickness_nm(), 500.0, 1e-12);
    acc.reset();
    CHECK_NEAR(acc.mean_thickness_nm(), 0.0, 0.0);
    CHECK_NEAR(acc.elapsed_s(), 0.0, 0.0);
    CHECK_NEAR(acc.nonuniformity_pct(), 0.0, 0.0);

    RateProfile wrong;
    wrong.zone_rate_nm_min.assign(5, 1.0);
    CHECK_THROWS_AS(acc.accumulate(wrong, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(acc.accumulate(p, -1.0), std::invalid_argument);
    CHECK_THROWS_AS(RateIntegrator(0), std::invalid_argument);
}

// ---------------------------------------------------------------------------
// PumpHealthModel
// ---------------------------------------------------------------------------

FABSIM_TEST(pump_wear_moves_three_signals_together) {
    // One underlying cause must move vibration, rotor speed and motor current
    // in a correlated way. That is what makes a multivariate detector able to
    // do better than three independent thresholds.
    PumpHealthConfig c;
    PumpHealthModel healthy(c);
    PumpHealthModel worn(c);
    worn.set_wear_state(0.8);

    const double load = 0.4;
    CHECK_GT(worn.vibration_rms_m_s2(load), healthy.vibration_rms_m_s2(load));
    CHECK_LT(worn.rotor_speed_rpm(load), healthy.rotor_speed_rpm(load));
    CHECK_GT(worn.motor_current_a(load), healthy.motor_current_a(load));
}

FABSIM_TEST(pump_load_raises_vibration_and_current) {
    PumpHealthModel p(PumpHealthConfig{});
    CHECK_GT(p.vibration_rms_m_s2(1.0), p.vibration_rms_m_s2(0.0));
    CHECK_GT(p.motor_current_a(1.0), p.motor_current_a(0.0));
    CHECK_LT(p.rotor_speed_rpm(1.0), p.rotor_speed_rpm(0.0));
}

FABSIM_TEST(pump_wear_effect_is_superlinear) {
    // Bearing degradation accelerates. Half the wear should produce much less
    // than half the extra vibration.
    PumpHealthConfig c;
    PumpHealthModel p(c);
    p.set_wear_state(0.5);
    const double half = p.vibration_rms_m_s2(0.0) - c.baseline_rms_m_s2;
    p.set_wear_state(1.0);
    const double full = p.vibration_rms_m_s2(0.0) - c.baseline_rms_m_s2;
    CHECK_LT(half, 0.5 * full);
    CHECK_REL(full, c.wear_gain_m_s2, 1e-12);
}

FABSIM_TEST(pump_wear_and_load_are_clamped) {
    PumpHealthModel p(PumpHealthConfig{});
    p.set_wear_state(5.0);
    CHECK_NEAR(p.wear_state(), 1.0, 1e-12);
    p.set_wear_state(-1.0);
    CHECK_NEAR(p.wear_state(), 0.0, 1e-12);
    CHECK_NEAR(p.vibration_rms_m_s2(2.0), p.vibration_rms_m_s2(1.0), 1e-12);
    CHECK_NEAR(p.vibration_rms_m_s2(-2.0), p.vibration_rms_m_s2(0.0), 1e-12);
}

FABSIM_TEST_MAIN()
