// FabSim-Lab shared: a minimal test harness.
//
// Rationale: the C++ side of this repository has a hard no-third-party-
// dependency rule (docs/DESIGN_DECISIONS/0002), which rules out GoogleTest and
// Catch2. What the project actually needs from a test framework is: named
// cases, assertions that report file and line, a count of failures, and a
// non-zero exit code so CTest can see a failure. That is about 80 lines.
//
// Usage:
//
//     #include "fabsim/test_harness.hpp"
//     FABSIM_TEST(pressure_falls_monotonically) {
//         CHECK_LT(p1, p0);
//     }
//     FABSIM_TEST_MAIN()
//
// Every CHECK_* records a failure and continues, so one run reports every
// broken assertion. REQUIRE_* aborts the current case (but not the binary).

#ifndef FABSIM_TEST_HARNESS_HPP
#define FABSIM_TEST_HARNESS_HPP

#include <cmath>
#include <cstdio>
#include <exception>
#include <functional>
#include <string>
#include <type_traits>
#include <vector>

namespace fabsim::test {

struct Case {
    const char* name;
    std::function<void()> fn;
};

// Thrown by REQUIRE_* to abandon the current case without killing the binary.
struct CaseAborted {};

inline std::vector<Case>& registry() {
    static std::vector<Case> cases;
    return cases;
}

inline int& failure_count() {
    static int n = 0;
    return n;
}

inline std::string& current_case() {
    static std::string name;
    return name;
}

inline void report_failure(const char* file, int line, const std::string& message) {
    ++failure_count();
    std::fprintf(stderr, "  FAIL %s\n       at %s:%d\n       %s\n", current_case().c_str(), file,
                 line, message.c_str());
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        registry().push_back({name, std::move(fn)});
    }
};

inline int run_all(const char* binary_name) {
    int cases_run = 0;
    int cases_failed = 0;
    std::fprintf(stderr, "[%s] running %zu case(s)\n", binary_name, registry().size());
    for (const auto& c : registry()) {
        current_case() = c.name;
        int before = failure_count();
        ++cases_run;
        try {
            c.fn();
        } catch (const CaseAborted&) {
            // already reported
        } catch (const std::exception& e) {
            report_failure("<case body>", 0, std::string("uncaught exception: ") + e.what());
        } catch (...) {
            report_failure("<case body>", 0, "uncaught non-std exception");
        }
        if (failure_count() > before) {
            ++cases_failed;
        } else {
            std::fprintf(stderr, "  ok   %s\n", c.name);
        }
    }
    std::fprintf(stderr, "[%s] %d case(s), %d failed, %d assertion failure(s)\n", binary_name,
                 cases_run, cases_failed, failure_count());
    return failure_count() == 0 ? 0 : 1;
}

inline bool approx_equal(double a, double b, double rel_tol, double abs_tol) {
    if (std::isnan(a) || std::isnan(b)) return false;
    double diff = std::fabs(a - b);
    if (diff <= abs_tol) return true;
    double scale = std::fmax(std::fabs(a), std::fabs(b));
    return diff <= rel_tol * scale;
}

}  // namespace fabsim::test

#define FABSIM_TEST(name)                                                          \
    static void fabsim_test_##name();                                              \
    static ::fabsim::test::Registrar fabsim_reg_##name(#name, fabsim_test_##name); \
    static void fabsim_test_##name()

#define FABSIM_TEST_MAIN()                       \
    int main(int, char** argv) {                 \
        return ::fabsim::test::run_all(argv[0]); \
    }

#define FABSIM_FAIL_(msg) ::fabsim::test::report_failure(__FILE__, __LINE__, (msg))

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) FABSIM_FAIL_(std::string("CHECK(") + #cond + ") is false"); \
    } while (0)

#define CHECK_MSG(cond, msg)                                                               \
    do {                                                                                   \
        if (!(cond)) FABSIM_FAIL_(std::string("CHECK(") + #cond + ") is false: " + (msg)); \
    } while (0)

#define FABSIM_CHECK_CMP_(a, b, op)                                                    \
    do {                                                                               \
        auto fabsim_a_ = (a);                                                          \
        auto fabsim_b_ = (b);                                                          \
        if (!(fabsim_a_ op fabsim_b_)) {                                               \
            FABSIM_FAIL_(std::string("expected ") + #a + " " #op " " + #b + ", got " + \
                         ::fabsim::test::to_text(fabsim_a_) + " vs " +                 \
                         ::fabsim::test::to_text(fabsim_b_));                          \
        }                                                                              \
    } while (0)

#define CHECK_EQ(a, b) FABSIM_CHECK_CMP_(a, b, ==)
#define CHECK_NE(a, b) FABSIM_CHECK_CMP_(a, b, !=)
#define CHECK_LT(a, b) FABSIM_CHECK_CMP_(a, b, <)
#define CHECK_LE(a, b) FABSIM_CHECK_CMP_(a, b, <=)
#define CHECK_GT(a, b) FABSIM_CHECK_CMP_(a, b, >)
#define CHECK_GE(a, b) FABSIM_CHECK_CMP_(a, b, >=)

// Relative-or-absolute tolerance comparison. Default tolerances suit the
// simulation's double-precision physics; pass explicit ones for tight checks.
#define CHECK_NEAR(a, b, abs_tol)                                                              \
    do {                                                                                       \
        double fabsim_a_ = static_cast<double>(a);                                             \
        double fabsim_b_ = static_cast<double>(b);                                             \
        if (!::fabsim::test::approx_equal(fabsim_a_, fabsim_b_, 0.0, (abs_tol))) {             \
            FABSIM_FAIL_(std::string("expected ") + #a + " within " +                          \
                         ::fabsim::test::to_text(static_cast<double>(abs_tol)) + " of " + #b + \
                         ", got " + ::fabsim::test::to_text(fabsim_a_) + " vs " +              \
                         ::fabsim::test::to_text(fabsim_b_));                                  \
        }                                                                                      \
    } while (0)

#define CHECK_REL(a, b, rel_tol)                                                               \
    do {                                                                                       \
        double fabsim_a_ = static_cast<double>(a);                                             \
        double fabsim_b_ = static_cast<double>(b);                                             \
        if (!::fabsim::test::approx_equal(fabsim_a_, fabsim_b_, (rel_tol), 0.0)) {             \
            FABSIM_FAIL_(std::string("expected ") + #a + " within relative " +                 \
                         ::fabsim::test::to_text(static_cast<double>(rel_tol)) + " of " + #b + \
                         ", got " + ::fabsim::test::to_text(fabsim_a_) + " vs " +              \
                         ::fabsim::test::to_text(fabsim_b_));                                  \
        }                                                                                      \
    } while (0)

#define REQUIRE(cond)                                                     \
    do {                                                                  \
        if (!(cond)) {                                                    \
            FABSIM_FAIL_(std::string("REQUIRE(") + #cond + ") is false"); \
            throw ::fabsim::test::CaseAborted{};                          \
        }                                                                 \
    } while (0)

// Asserts that expr throws ExcType. Anything else (no throw, or a different
// type) is a failure.
#define CHECK_THROWS_AS(expr, ExcType)                                                        \
    do {                                                                                      \
        bool fabsim_threw_ = false;                                                           \
        bool fabsim_wrong_ = false;                                                           \
        try {                                                                                 \
            (void)(expr);                                                                     \
        } catch (const ExcType&) {                                                            \
            fabsim_threw_ = true;                                                             \
        } catch (...) {                                                                       \
            fabsim_wrong_ = true;                                                             \
        }                                                                                     \
        if (fabsim_wrong_)                                                                    \
            FABSIM_FAIL_(std::string(#expr) + " threw an unexpected type, wanted " #ExcType); \
        else if (!fabsim_threw_)                                                              \
            FABSIM_FAIL_(std::string(#expr) + " did not throw " #ExcType);                    \
    } while (0)

namespace fabsim::test {

// Stringification used by the comparison macros. Deliberately small: the only
// types compared in this codebase's tests are arithmetic types and strings.
inline std::string to_text(const std::string& v) {
    return "\"" + v + "\"";
}
inline std::string to_text(const char* v) {
    return std::string("\"") + (v ? v : "(null)") + "\"";
}
inline std::string to_text(bool v) {
    return v ? "true" : "false";
}
template <typename T>
inline std::string to_text(const T& v) {
    if constexpr (std::is_floating_point_v<T>) {
        char buf[40];
        std::snprintf(buf, sizeof buf, "%.17g", static_cast<double>(v));
        return buf;
    } else if constexpr (std::is_enum_v<T>) {
        return std::to_string(static_cast<long long>(v));
    } else if constexpr (std::is_integral_v<T>) {
        return std::to_string(v);
    } else if constexpr (requires { std::string(v.dump()); }) {
        // Covers fabsim::Json, so a failed CHECK_EQ on two documents prints
        // both of them rather than a placeholder.
        return v.dump();
    } else if constexpr (requires { std::string(v); }) {
        return std::string(v);
    } else {
        // A type the harness cannot render. The comparison still works; only
        // the failure message is less specific.
        return "<value>";
    }
}

}  // namespace fabsim::test

#endif  // FABSIM_TEST_HARNESS_HPP
