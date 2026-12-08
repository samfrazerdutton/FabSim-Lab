#include "fabsim/json.hpp"
#include "fabsim/test_harness.hpp"

#include <cmath>
#include <limits>

using fabsim::Json;
using fabsim::JsonError;

FABSIM_TEST(parses_scalars) {
    CHECK(Json::parse("null").is_null());
    CHECK_EQ(Json::parse("true").as_bool(), true);
    CHECK_EQ(Json::parse("false").as_bool(), false);
    CHECK_EQ(Json::parse("42").as_int(), 42);
    CHECK_EQ(Json::parse("-7").as_int(), -7);
    CHECK_NEAR(Json::parse("1.5").as_double(), 1.5, 0.0);
    CHECK_EQ(Json::parse("\"hi\"").as_string(), std::string("hi"));
}

FABSIM_TEST(integers_stay_integers) {
    // The schemas distinguish integer from number, so 7 must not become 7.0.
    const Json v = Json::parse("7");
    CHECK(v.is_int());
    CHECK(!v.is_double());
    CHECK_EQ(v.dump(), std::string("7"));
    // ...and an exponent or a decimal point makes it a double.
    CHECK(Json::parse("7.0").is_double());
    CHECK(Json::parse("7e0").is_double());
}

FABSIM_TEST(object_key_order_is_preserved) {
    // Stable output ordering is what makes two runs byte-diffable.
    const Json v = Json::parse("{\"z\":1,\"a\":2,\"m\":3}");
    CHECK_EQ(v.dump(), std::string("{\"z\":1,\"a\":2,\"m\":3}"));
    const auto& obj = v.as_object();
    REQUIRE(obj.size() == 3);
    CHECK_EQ(obj[0].first, std::string("z"));
    CHECK_EQ(obj[1].first, std::string("a"));
    CHECK_EQ(obj[2].first, std::string("m"));
}

FABSIM_TEST(nested_structures_round_trip) {
    const std::string text =
        "{\"a\":[1,2,{\"b\":null}],\"c\":{\"d\":[true,false]},\"e\":\"x\"}";
    const Json v = Json::parse(text);
    CHECK_EQ(v.dump(), text);
    CHECK_EQ(Json::parse(v.dump()), v);
}

FABSIM_TEST(doubles_round_trip_exactly) {
    const double values[] = {0.1,
                             1.0 / 3.0,
                             1e-300,
                             1e300,
                             123456789.123456789,
                             -0.0000001234567890123,
                             std::numeric_limits<double>::min(),
                             std::numeric_limits<double>::max()};
    for (double d : values) {
        const std::string s = Json(d).dump();
        const double back = Json::parse(s).as_double();
        CHECK_MSG(back == d, "round-trip of " + s + " changed the value");
    }
}

FABSIM_TEST(rejects_non_finite_numbers) {
    // A simulation emitting NaN pressure is a bug; serialization must not
    // quietly turn it into null.
    CHECK_THROWS_AS(Json(std::nan("")).dump(), JsonError);
    CHECK_THROWS_AS(Json(std::numeric_limits<double>::infinity()).dump(), JsonError);
}

FABSIM_TEST(escapes_and_unescapes_strings) {
    const std::string raw = std::string("quote\" back") + char(92) + " newline\n tab\t ctrl\x01";
    const Json v(raw);
    const std::string dumped = v.dump();
    CHECK_EQ(Json::parse(dumped).as_string(), raw);
}

FABSIM_TEST(decodes_unicode_escapes) {
    // Basic plane and a surrogate pair.
    CHECK_EQ(Json::parse("\"\\u0041\"").as_string(), std::string("A"));
    const std::string emoji = Json::parse("\"\\ud83d\\ude00\"").as_string();
    CHECK_EQ(emoji.size(), std::size_t(4));  // U+1F600 is 4 UTF-8 bytes
}

FABSIM_TEST(typed_access_throws_on_mismatch) {
    const Json v("text");
    CHECK_THROWS_AS(v.as_int(), JsonError);
    CHECK_THROWS_AS(v.as_array(), JsonError);
    CHECK_THROWS_AS(v.as_object(), JsonError);
    // as_double accepts an int, widening.
    CHECK_NEAR(Json(5).as_double(), 5.0, 0.0);
}

FABSIM_TEST(missing_key_access_throws_naming_the_key) {
    const Json v = Json::parse("{\"a\":1}");
    CHECK(!v.contains("b"));
    bool named = false;
    try {
        (void)v.at("b");
    } catch (const JsonError& e) {
        named = std::string(e.what()).find("'b'") != std::string::npos;
    }
    CHECK_MSG(named, "the error message should name the missing key");
}

FABSIM_TEST(fallback_readers_respect_types) {
    const Json v = Json::parse("{\"n\":5,\"s\":\"x\",\"b\":true}");
    CHECK_NEAR(v.number_or("n", -1.0), 5.0, 0.0);
    CHECK_NEAR(v.number_or("absent", -1.0), -1.0, 0.0);
    CHECK_EQ(v.string_or("s", "d"), std::string("x"));
    CHECK_EQ(v.string_or("absent", "d"), std::string("d"));
    CHECK_EQ(v.bool_or("b", false), true);
    // A present key of the wrong type is an error, not a fallback.
    CHECK_THROWS_AS(v.number_or("s", 0.0), JsonError);
}

FABSIM_TEST(rejects_malformed_input) {
    const char* bad[] = {
        "",            "{",          "}",            "[1,",         "[1,]",
        "{\"a\":}",    "{a:1}",      "{\"a\" 1}",    "tru",         "nul",
        "1 2",         "\"unterminated", "{\"a\":1,}", "[1 2]",     "--1",
    };
    for (const char* t : bad) {
        bool threw = false;
        try {
            (void)Json::parse(t);
        } catch (const JsonError&) {
            threw = true;
        }
        CHECK_MSG(threw, std::string("should have rejected: ") + t);
    }
}

FABSIM_TEST(rejects_excessive_nesting) {
    // A hostile or corrupt input must not blow the stack.
    std::string deep;
    for (int i = 0; i < 200; ++i) deep += '[';
    for (int i = 0; i < 200; ++i) deep += ']';
    CHECK_THROWS_AS(Json::parse(deep), JsonError);
}

FABSIM_TEST(error_messages_carry_a_byte_offset) {
    bool has_offset = false;
    try {
        (void)Json::parse("{\"a\": tru}");
    } catch (const JsonError& e) {
        has_offset = std::string(e.what()).find("byte") != std::string::npos;
    }
    CHECK(has_offset);
}

FABSIM_TEST(pretty_printing_is_reparseable) {
    const Json v = Json::parse("{\"a\":[1,2],\"b\":{\"c\":true},\"d\":[],\"e\":{}}");
    const std::string pretty = v.dump(2);
    CHECK(pretty.find('\n') != std::string::npos);
    CHECK_EQ(Json::parse(pretty), v);
    // Empty containers stay on one line.
    CHECK(pretty.find("[]") != std::string::npos);
    CHECK(pretty.find("{}") != std::string::npos);
}

FABSIM_TEST(builders_compose_objects) {
    Json j = Json::object();
    j["name"] = "ETCH-01";
    j["pressure_pa"] = 0.665;
    j["online"] = true;
    Json arr = Json::array();
    arr.push_back(1);
    arr.push_back(2);
    j["zones"] = arr;
    CHECK_EQ(j.dump(), std::string("{\"name\":\"ETCH-01\",\"pressure_pa\":0.665,\"online\":true,\"zones\":[1,2]}"));
    // operator[] on an existing key overwrites rather than appending.
    j["name"] = "ETCH-02";
    CHECK_EQ(j.size(), std::size_t(4));
    CHECK_EQ(j.at("name").as_string(), std::string("ETCH-02"));
}

FABSIM_TEST(numeric_equality_crosses_int_and_double) {
    CHECK_EQ(Json(5), Json(5.0));
    CHECK_NE(Json(5), Json("5"));
}

FABSIM_TEST_MAIN()
