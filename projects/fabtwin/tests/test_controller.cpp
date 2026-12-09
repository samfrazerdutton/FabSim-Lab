// Tests for the PI controller.
//
// The pressure loop uses NEGATIVE gains (opening the throttle lowers
// pressure), which is where a naive anti-windup implementation goes wrong. The
// cases below cover both gain signs deliberately.

#include "fabtwin/controller.hpp"

#include "fabsim/test_harness.hpp"

#include <cmath>

using namespace fabtwin;

namespace {

// A first-order plant: dy/dt = (k*u - y)/tau. Stands in for a heater or a
// throttle so the controller can be tested in closed loop rather than only on
// its arithmetic.
class FirstOrderPlant {
public:
    FirstOrderPlant(double gain, double tau, double y0) : gain_(gain), tau_(tau), y_(y0) {}
    void step(double u, double dt) { y_ += dt * (gain_ * u - y_) / tau_; }
    double value() const { return y_; }

private:
    double gain_;
    double tau_;
    double y_;
};

}  // namespace

FABSIM_TEST(proportional_only_reduces_the_error) {
    PiConfig c;
    c.kp = 0.5;
    c.ki = 0.0;
    c.out_min = -10.0;
    c.out_max = 10.0;
    PiController pi(c);
    // One update with a positive error gives a positive command.
    CHECK_NEAR(pi.update(10.0, 4.0, 0.1), 0.5 * 6.0, 1e-12);
    CHECK_NEAR(pi.last_error(), 6.0, 1e-12);
    // Zero error, zero command, and with ki=0 no memory.
    CHECK_NEAR(pi.update(10.0, 10.0, 0.1), 0.0, 1e-12);
}

FABSIM_TEST(integral_accumulates_and_removes_steady_state_error) {
    PiConfig c;
    c.kp = 0.0;
    c.ki = 1.0;
    c.out_min = -100.0;
    c.out_max = 100.0;
    PiController pi(c);
    // Three 1-second steps at error 2 integrate to 6.
    pi.update(2.0, 0.0, 1.0);
    pi.update(2.0, 0.0, 1.0);
    const double out = pi.update(2.0, 0.0, 1.0);
    CHECK_NEAR(out, 6.0, 1e-12);
    CHECK_NEAR(pi.integral(), 6.0, 1e-12);
}

FABSIM_TEST(output_is_clamped_and_saturation_is_reported) {
    PiConfig c;
    c.kp = 100.0;
    c.ki = 0.0;
    c.out_min = 0.0;
    c.out_max = 1.0;
    PiController pi(c);
    CHECK_NEAR(pi.update(10.0, 0.0, 0.1), 1.0, 1e-12);
    CHECK(pi.saturated());
    CHECK_NEAR(pi.update(0.0, 10.0, 0.1), 0.0, 1e-12);
    CHECK(pi.saturated());
    CHECK_NEAR(pi.update(1.0, 0.995, 0.1), 0.5, 1e-12);
    CHECK(!pi.saturated());
}

FABSIM_TEST(anti_windup_holds_the_integral_with_positive_gains) {
    PiConfig c;
    c.kp = 1.0;
    c.ki = 1.0;
    c.out_min = 0.0;
    c.out_max = 1.0;
    PiController pi(c);
    // Drive hard into the upper limit for a long time.
    for (int i = 0; i < 1000; ++i)
        pi.update(100.0, 0.0, 0.1);
    CHECK(pi.saturated());
    const double wound = pi.integral();
    // The integral must not have grown without bound: with conditional
    // integration it stops accumulating once the command is pinned.
    CHECK_LT(wound, 10.0);
    // Clearing the error must release the output promptly rather than after a
    // long unwinding.
    const double out = pi.update(100.0, 100.0, 0.1);
    CHECK_LE(out, 1.0);
    CHECK_LT(pi.integral(), 10.0);
}

FABSIM_TEST(anti_windup_holds_the_integral_with_negative_gains) {
    // This is the pressure loop: negative gains, because opening the throttle
    // valve lowers the pressure. An anti-windup test keyed to the sign of the
    // error would be backwards here and would wind up exactly when it must not.
    PiConfig c;
    c.kp = -0.35;
    c.ki = -0.9;
    c.out_min = 0.0;
    c.out_max = 1.0;
    PiController pi(c);

    // Pressure far above setpoint: error is large and negative, and with
    // negative gains that commands the valve wide open, pinning it at 1.0.
    for (int i = 0; i < 2000; ++i) {
        const double out = pi.update(2.67, 50.0, 0.05);
        CHECK_NEAR(out, 1.0, 1e-12);
    }
    CHECK(pi.saturated());
    // Integral magnitude must stay bounded.
    CHECK_LT(std::fabs(pi.integral()), 20.0);

    // Now the fault clears and pressure comes back on target. The command must
    // come off the limit quickly, not stay pinned while a wound-up integral
    // unwinds.
    int steps_to_release = 0;
    for (int i = 0; i < 2000; ++i) {
        const double out = pi.update(2.67, 2.67, 0.05);
        ++steps_to_release;
        if (out < 0.999) break;
    }
    CHECK_LT(steps_to_release, 100);
}

FABSIM_TEST(closed_loop_reaches_the_setpoint_with_positive_gains) {
    // A heater-like plant: command maps to temperature rise with gain 20 and
    // a 5 s time constant.
    FirstOrderPlant plant(20.0, 5.0, 0.0);
    PiConfig c;
    c.kp = 0.5;
    c.ki = 0.3;
    c.out_min = 0.0;
    c.out_max = 100.0;
    c.settle_tolerance = 0.01;
    PiController pi(c);

    const double setpoint = 60.0;
    for (int i = 0; i < 20000; ++i) {
        const double u = pi.update(setpoint, plant.value(), 0.01);
        plant.step(u, 0.01);
    }
    CHECK_REL(plant.value(), setpoint, 0.01);
    CHECK(pi.settled());
}

FABSIM_TEST(closed_loop_reaches_the_setpoint_with_negative_gains) {
    // A throttle-like plant: a larger command produces a smaller process
    // value, so the loop gains must be negative.
    class InversePlant {
    public:
        void step(double u, double dt) {
            const double target = 20.0 / (0.05 + u);  // more open, lower pressure
            y_ += dt * (target - y_) / 0.5;
        }
        double value() const { return y_; }

    private:
        double y_ = 50.0;
    } plant;

    PiConfig c;
    c.kp = -0.02;
    c.ki = -0.05;
    c.out_min = 0.0;
    c.out_max = 1.0;
    c.settle_tolerance = 0.03;
    PiController pi(c);

    const double setpoint = 25.0;
    for (int i = 0; i < 200000; ++i) {
        const double u = pi.update(setpoint, plant.value(), 0.001);
        plant.step(u, 0.001);
    }
    CHECK_REL(plant.value(), setpoint, 0.03);
    CHECK(pi.settled());
}

FABSIM_TEST(settled_uses_a_relative_band_for_a_nonzero_setpoint) {
    PiConfig c;
    c.kp = 0.0;
    c.ki = 0.0;
    c.out_min = -1.0;
    c.out_max = 1.0;
    c.settle_tolerance = 0.02;
    PiController pi(c);
    pi.update(100.0, 99.0, 0.1);  // 1% error
    CHECK(pi.settled());
    pi.update(100.0, 95.0, 0.1);  // 5% error
    CHECK(!pi.settled());
    // Absolute band when the setpoint is zero.
    pi.update(0.0, 0.01, 0.1);
    CHECK(pi.settled());
    pi.update(0.0, 0.5, 0.1);
    CHECK(!pi.settled());
}

FABSIM_TEST(reset_clears_state_and_preload_sets_the_command) {
    PiConfig c;
    c.kp = 1.0;
    c.ki = 2.0;
    c.out_min = 0.0;
    c.out_max = 10.0;
    PiController pi(c);
    for (int i = 0; i < 50; ++i)
        pi.update(5.0, 0.0, 0.1);
    CHECK_GT(pi.integral(), 0.0);

    pi.reset();
    CHECK_NEAR(pi.integral(), 0.0, 1e-12);
    CHECK_NEAR(pi.output(), 0.0, 1e-12);
    CHECK_NEAR(pi.last_error(), 0.0, 1e-12);
    CHECK(!pi.saturated());

    pi.reset(3.0);
    CHECK_NEAR(pi.output(), 3.0, 1e-12);

    // Preload makes the controller start from a known command: with zero
    // error the integral alone must produce it.
    pi.reset();
    pi.preload(4.0);
    CHECK_NEAR(pi.output(), 4.0, 1e-12);
    CHECK_NEAR(pi.update(5.0, 5.0, 0.1), 4.0, 1e-12);
}

FABSIM_TEST(preload_respects_the_output_limits) {
    PiConfig c;
    c.kp = 1.0;
    c.ki = 1.0;
    c.out_min = 0.0;
    c.out_max = 1.0;
    PiController pi(c);
    pi.preload(50.0);
    CHECK_NEAR(pi.output(), 1.0, 1e-12);
    pi.preload(-50.0);
    CHECK_NEAR(pi.output(), 0.0, 1e-12);
}

FABSIM_TEST(preload_with_zero_integral_gain_is_harmless) {
    PiConfig c;
    c.kp = 1.0;
    c.ki = 0.0;
    PiController pi(c);
    pi.preload(0.5);  // must not divide by zero
    CHECK(std::isfinite(pi.integral()));
    CHECK(std::isfinite(pi.output()));
}

FABSIM_TEST_MAIN()
