// FabSim-Lab shared: a small, dependency-free JSON value type.
//
// Why hand-rolled rather than a third-party library: every event in FabSim-Lab
// crosses a project boundary as JSON, and the whole C++ side is required to
// build on a bare toolchain with no package manager and no network (see
// docs/DESIGN_DECISIONS/0002-no-third-party-cpp-dependencies.md). The feature
// set needed is small and fully covered by shared/tests/test_json.cpp.
//
// Properties that the rest of the platform relies on:
//   * Object key order is insertion order, so serialized output is stable and
//     byte-diffable between runs. This matters for regression tests.
//   * Doubles round-trip: dump() emits the shortest decimal form that parses
//     back to the same bits.
//   * Integers stay integers. A value parsed from "7" dumps as "7", not "7.0",
//     because the schemas distinguish integer from number.

#ifndef FABSIM_JSON_HPP
#define FABSIM_JSON_HPP

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fabsim {

class JsonError : public std::runtime_error {
public:
    explicit JsonError(const std::string& what) : std::runtime_error(what) {}
};

class Json {
public:
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    using Array = std::vector<Json>;
    // Insertion-ordered: a vector of pairs, not a map. Objects in this codebase
    // have at most a few dozen keys, so linear lookup is cheaper than a tree
    // and buys deterministic output ordering.
    using Object = std::vector<std::pair<std::string, Json>>;

    Json() : type_(Type::Null) {}
    Json(std::nullptr_t) : type_(Type::Null) {}
    Json(bool v) : type_(Type::Bool), bool_(v) {}
    Json(int v) : type_(Type::Int), int_(v) {}
    Json(long v) : type_(Type::Int), int_(static_cast<std::int64_t>(v)) {}
    Json(long long v) : type_(Type::Int), int_(static_cast<std::int64_t>(v)) {}
    Json(unsigned v) : type_(Type::Int), int_(static_cast<std::int64_t>(v)) {}
    Json(unsigned long v) : type_(Type::Int), int_(static_cast<std::int64_t>(v)) {}
    Json(unsigned long long v) : type_(Type::Int), int_(static_cast<std::int64_t>(v)) {}
    Json(double v) : type_(Type::Double), double_(v) {}
    Json(const char* v) : type_(Type::String), string_(v ? v : "") {}
    Json(std::string v) : type_(Type::String), string_(std::move(v)) {}
    Json(Array v) : type_(Type::Array), array_(std::move(v)) {}
    Json(Object v) : type_(Type::Object), object_(std::move(v)) {}

    static Json array() { return Json(Array{}); }
    static Json object() { return Json(Object{}); }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_int() const { return type_ == Type::Int; }
    bool is_double() const { return type_ == Type::Double; }
    bool is_number() const { return type_ == Type::Int || type_ == Type::Double; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    // Typed accessors. Each throws JsonError on a type mismatch rather than
    // returning a default, because silently reading 0.0 out of a missing
    // sensor reading is exactly the class of bug this platform must not have.
    bool as_bool() const;
    std::int64_t as_int() const;
    double as_double() const;  // accepts Int too, widening to double
    const std::string& as_string() const;
    const Array& as_array() const;
    Array& as_array();
    const Object& as_object() const;
    Object& as_object();

    // Object access.
    bool contains(const std::string& key) const;
    const Json* find(const std::string& key) const;
    // Reference to the value at key, inserting a null if absent. Throws if
    // this is not an object (and not null, which is promoted to an object).
    Json& operator[](const std::string& key);
    const Json& at(const std::string& key) const;  // throws if absent

    // Array access.
    void push_back(Json v);
    std::size_t size() const;  // array/object element count; 0 for scalars
    const Json& operator[](std::size_t i) const;

    // Convenience readers used throughout the platform: fetch a typed field,
    // falling back to a default when the key is absent, but still throwing if
    // the key is present with the wrong type.
    double number_or(const std::string& key, double fallback) const;
    std::int64_t int_or(const std::string& key, std::int64_t fallback) const;
    std::string string_or(const std::string& key, const std::string& fallback) const;
    bool bool_or(const std::string& key, bool fallback) const;

    // Serialize. indent < 0 produces compact single-line output (what the
    // NDJSON event log uses); indent >= 0 pretty-prints with that many spaces.
    std::string dump(int indent = -1) const;

    static Json parse(const std::string& text);
    // Parses and reports the byte offset of a syntax error in the message.
    static Json parse_file(const std::string& path);

    friend bool operator==(const Json& a, const Json& b);
    friend bool operator!=(const Json& a, const Json& b) { return !(a == b); }

private:
    void dump_to(std::string& out, int indent, int depth) const;

    Type type_;
    bool bool_ = false;
    std::int64_t int_ = 0;
    double double_ = 0.0;
    std::string string_;
    Array array_;
    Object object_;
};

// Escapes a string as a JSON string literal, including the surrounding quotes.
std::string json_escape(const std::string& s);

// Shortest decimal representation of v that parses back to the same double.
// Throws JsonError for NaN and infinity, which JSON cannot represent -- the
// simulation must not emit a non-finite sensor value, so this is a real check,
// not a formality.
std::string json_number_to_string(double v);

}  // namespace fabsim

#endif  // FABSIM_JSON_HPP
