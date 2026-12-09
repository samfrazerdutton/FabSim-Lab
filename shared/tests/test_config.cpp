#include "fabsim/config.hpp"
#include "fabsim/test_harness.hpp"

#include <cstdio>
#include <string>
#include <vector>

using fabsim::Config;
using fabsim::ConfigError;
using fabsim::Json;

namespace {

const char* kSample = R"CFG({
  "run": { "seed": 4242, "duration_s": 600.0, "accelerate": true, "label": "demo" },
  "facility": { "id": "FAB-A" },
  "chambers": {
    "ETCH-01": { "base_pressure_pa": 0.4, "setpoint_k": 338.15, "zones": [1.0, 0.98, 0.95] },
    "ETCH-02": { "base_pressure_pa": 0.5, "setpoint_k": 340.15, "zones": [1.0, 0.99, 0.97] }
  }
})CFG";

Config sample() {
    return Config::from_string(kSample, "<sample>");
}

}  // namespace

FABSIM_TEST(reads_dotted_paths) {
    const Config c = sample();
    CHECK_EQ(c.require_int("run.seed"), std::int64_t(4242));
    CHECK_NEAR(c.require_number("run.duration_s"), 600.0, 0.0);
    CHECK_EQ(c.require_bool("run.accelerate"), true);
    CHECK_EQ(c.require_string("run.label"), std::string("demo"));
    CHECK_NEAR(c.require_number("chambers.ETCH-02.setpoint_k"), 340.15, 0.0);
}

FABSIM_TEST(has_distinguishes_present_from_absent) {
    const Config c = sample();
    CHECK(c.has("run.seed"));
    CHECK(c.has("chambers.ETCH-01"));
    CHECK(!c.has("run.nonexistent"));
    CHECK(!c.has("nonexistent.deep.path"));
    // Walking through a non-object must report absent, not throw.
    CHECK(!c.has("run.seed.deeper"));
}

FABSIM_TEST(missing_required_key_names_the_path_and_origin) {
    const Config c = sample();
    std::string msg;
    try {
        (void)c.require_number("chambers.ETCH-03.base_pressure_pa");
    } catch (const ConfigError& e) {
        msg = e.what();
    }
    CHECK(msg.find("chambers.ETCH-03.base_pressure_pa") != std::string::npos);
    CHECK(msg.find("<sample>") != std::string::npos);
}

FABSIM_TEST(type_mismatch_is_an_error_not_a_coercion) {
    const Config c = sample();
    CHECK_THROWS_AS(c.require_string("run.seed"), ConfigError);
    CHECK_THROWS_AS(c.require_bool("run.seed"), ConfigError);
    CHECK_THROWS_AS(c.require_int("run.duration_s"), ConfigError);  // 600.0 is not an integer
    CHECK_THROWS_AS(c.require_number("run.label"), ConfigError);
    // ...but an integer is an acceptable number.
    CHECK_NEAR(c.require_number("run.seed"), 4242.0, 0.0);
}

FABSIM_TEST(optional_getters_fall_back_only_when_absent) {
    const Config c = sample();
    CHECK_EQ(c.integer("run.seed", 7), std::int64_t(4242));
    CHECK_EQ(c.integer("run.absent", 7), std::int64_t(7));
    CHECK_EQ(c.string("run.absent", "fallback"), std::string("fallback"));
    CHECK_EQ(c.boolean("run.absent", false), false);
    CHECK_NEAR(c.number("run.absent", 1.5), 1.5, 0.0);
    // A present key of the wrong type is still an error: a typo in a config
    // must not silently become a default.
    CHECK_THROWS_AS(c.integer("run.label", 0), ConfigError);
}

FABSIM_TEST(range_checked_numbers_reject_out_of_range_values) {
    const Config c = sample();
    CHECK_NEAR(c.require_number_in("chambers.ETCH-01.base_pressure_pa", 0.1, 10.0), 0.4, 0.0);
    std::string msg;
    try {
        (void)c.require_number_in("chambers.ETCH-01.base_pressure_pa", 1.0, 10.0);
    } catch (const ConfigError& e) {
        msg = e.what();
    }
    CHECK(msg.find("outside the supported range") != std::string::npos);
    CHECK(msg.find("base_pressure_pa") != std::string::npos);
}

FABSIM_TEST(number_arrays_are_validated_elementwise) {
    const Config c = sample();
    const std::vector<double> zones = c.require_number_array("chambers.ETCH-01.zones");
    REQUIRE(zones.size() == 3);
    CHECK_NEAR(zones[0], 1.0, 0.0);
    CHECK_NEAR(zones[2], 0.95, 0.0);
    CHECK_THROWS_AS(c.require_number_array("run.label"), ConfigError);

    Config mixed = Config::from_string("{\"a\":[1,\"two\",3]}");
    std::string msg;
    try {
        (void)mixed.require_number_array("a");
    } catch (const ConfigError& e) {
        msg = e.what();
    }
    CHECK(msg.find("a[1]") != std::string::npos);
}

FABSIM_TEST(sections_and_keys_preserve_file_order) {
    const Config c = sample();
    const std::vector<std::string> chambers = c.keys("chambers");
    REQUIRE(chambers.size() == 2);
    CHECK_EQ(chambers[0], std::string("ETCH-01"));
    CHECK_EQ(chambers[1], std::string("ETCH-02"));

    const Config etch = c.section("chambers.ETCH-01");
    CHECK_NEAR(etch.require_number("base_pressure_pa"), 0.4, 0.0);
    // The section's origin carries the path, so its errors stay diagnosable.
    CHECK(etch.origin().find("chambers.ETCH-01") != std::string::npos);

    CHECK_THROWS_AS(c.section("run.seed"), ConfigError);  // not an object
    CHECK_THROWS_AS(c.section("nope"), ConfigError);      // absent
    CHECK_EQ(c.keys().size(), std::size_t(3));            // run, facility, chambers
}

FABSIM_TEST(overrides_are_typed_by_json_parse) {
    Config c = sample();
    c.apply_override("run.seed=99");
    CHECK_EQ(c.require_int("run.seed"), std::int64_t(99));

    c.apply_override("run.duration_s=1.5");
    CHECK_NEAR(c.require_number("run.duration_s"), 1.5, 0.0);

    c.apply_override("run.accelerate=false");
    CHECK_EQ(c.require_bool("run.accelerate"), false);

    // A bare token that is not JSON is taken as a string, which is what makes
    // --set facility.id=FAB-B work without quoting.
    c.apply_override("facility.id=FAB-B");
    CHECK_EQ(c.require_string("facility.id"), std::string("FAB-B"));

    // Overrides create intermediate objects.
    c.apply_override("new.deep.key=3");
    CHECK_EQ(c.require_int("new.deep.key"), std::int64_t(3));

    // A JSON array or object override works too.
    c.apply_override("chambers.ETCH-01.zones=[1.0,0.5]");
    CHECK_EQ(c.require_number_array("chambers.ETCH-01.zones").size(), std::size_t(2));
}

FABSIM_TEST(malformed_overrides_are_rejected) {
    Config c = sample();
    CHECK_THROWS_AS(c.apply_override("run.seed"), ConfigError);     // no '='
    CHECK_THROWS_AS(c.apply_override("=5"), ConfigError);           // empty path
    CHECK_THROWS_AS(c.apply_override("run..seed=5"), ConfigError);  // empty segment
    // Overwriting a scalar's interior is a config error, not a silent replace.
    CHECK_THROWS_AS(c.apply_override("run.seed.deeper=5"), ConfigError);
}

FABSIM_TEST(rejects_a_non_object_top_level) {
    CHECK_THROWS_AS(Config::from_string("[1,2,3]"), ConfigError);
    CHECK_THROWS_AS(Config::from_string("42"), ConfigError);
    CHECK_THROWS_AS(Config::from_string("{not json}"), ConfigError);
}

FABSIM_TEST(file_loading_reports_a_missing_file) {
    CHECK_THROWS_AS(Config::from_file("fabsim_no_such_config_54321.json"), ConfigError);
}

FABSIM_TEST(file_loading_round_trips) {
    const std::string path = "fabsim_test_config.json";
    {
        std::FILE* f = std::fopen(path.c_str(), "wb");
        REQUIRE(f != nullptr);
        std::fputs(kSample, f);
        std::fclose(f);
    }
    const Config c = Config::from_file(path);
    CHECK_EQ(c.origin(), path);
    CHECK_EQ(c.require_int("run.seed"), std::int64_t(4242));
    std::remove(path.c_str());
}

FABSIM_TEST(argv_parsing_handles_config_and_set) {
    const std::string path = "fabsim_test_config_args.json";
    {
        std::FILE* f = std::fopen(path.c_str(), "wb");
        REQUIRE(f != nullptr);
        std::fputs(kSample, f);
        std::fclose(f);
    }
    char arg0[] = "fabtwin_sim";
    char a1[] = "--config";
    std::vector<char> a2(path.begin(), path.end());
    a2.push_back('\0');
    char a3[] = "--set";
    char a4[] = "run.seed=1";
    char a5[] = "--set=run.label=swept";
    char a6[] = "--verbose";
    char* argv[] = {arg0, a1, a2.data(), a3, a4, a5, a6};

    std::vector<std::string> rest;
    const Config c = Config::from_args(7, argv, rest);
    CHECK_EQ(c.require_int("run.seed"), std::int64_t(1));
    CHECK_EQ(c.require_string("run.label"), std::string("swept"));
    REQUIRE(rest.size() == 1);
    CHECK_EQ(rest[0], std::string("--verbose"));
    std::remove(path.c_str());
}

FABSIM_TEST(argv_parsing_without_a_config_yields_defaults_only) {
    char arg0[] = "fabtwin_sim";
    char a1[] = "--set";
    char a2[] = "run.seed=5";
    char* argv[] = {arg0, a1, a2};
    std::vector<std::string> rest;
    const Config c = Config::from_args(3, argv, rest);
    CHECK_EQ(c.require_int("run.seed"), std::int64_t(5));
    CHECK(!c.has("facility.id"));
    CHECK_EQ(c.origin(), std::string("<defaults>"));
}

FABSIM_TEST(argv_parsing_rejects_a_dangling_flag) {
    char arg0[] = "fabtwin_sim";
    char a1[] = "--config";
    char* argv[] = {arg0, a1};
    std::vector<std::string> rest;
    CHECK_THROWS_AS(Config::from_args(2, argv, rest), ConfigError);
}

FABSIM_TEST(dump_is_reparseable) {
    const Config c = sample();
    const Config back = Config::from_string(c.dump());
    CHECK_EQ(back.require_int("run.seed"), std::int64_t(4242));
    CHECK_EQ(back.root(), c.root());
}

FABSIM_TEST_MAIN()
