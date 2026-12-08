// FabSim-Lab shared: configuration loading.
//
// Every runnable component in FabSim-Lab is driven by a JSON config file so
// that a run is reproducible from a file a reviewer can read, and so no
// behaviour is buried in a command-line default. Config lookup is by dotted
// path ("chambers.etch_01.base_pressure_pa") and is strict: a missing required
// key is an error naming the path, never a silent zero.
//
// Command-line overrides exist for sweeps and benchmarks:
//     ./fabtwin_sim --config config/single_chamber.json --set run.seed=42
// An override is parsed as JSON if it parses, otherwise treated as a string,
// so --set a.b=42 sets a number and --set a.b=ETCH-01 sets a string.

#ifndef FABSIM_CONFIG_HPP
#define FABSIM_CONFIG_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "fabsim/json.hpp"

namespace fabsim {

class ConfigError : public std::runtime_error {
public:
    explicit ConfigError(const std::string& what) : std::runtime_error(what) {}
};

class Config {
public:
    Config() : root_(Json::object()) {}
    explicit Config(Json root) : root_(std::move(root)) {
        if (!root_.is_object()) throw ConfigError("config: root must be a JSON object");
    }

    static Config from_file(const std::string& path);
    static Config from_string(const std::string& text, const std::string& origin = "<string>");

    const std::string& origin() const { return origin_; }
    const Json& root() const { return root_; }

    bool has(const std::string& path) const;
    // Sub-tree at a dotted path. Throws if absent or not an object.
    Config section(const std::string& path) const;
    // Every key of the object at a dotted path, in file order.
    std::vector<std::string> keys(const std::string& path = "") const;

    // Required getters. Each throws ConfigError naming the dotted path and the
    // config's origin, so an error message is actionable without a debugger.
    double require_number(const std::string& path) const;
    std::int64_t require_int(const std::string& path) const;
    std::string require_string(const std::string& path) const;
    bool require_bool(const std::string& path) const;
    const Json& require_value(const std::string& path) const;

    // Optional getters with a default.
    double number(const std::string& path, double fallback) const;
    std::int64_t integer(const std::string& path, std::int64_t fallback) const;
    std::string string(const std::string& path, const std::string& fallback) const;
    bool boolean(const std::string& path, bool fallback) const;

    // Numeric getter with an inclusive range check, which is how the physics
    // models guard against a config that would drive them outside the range
    // their simplifying assumptions hold in.
    double require_number_in(const std::string& path, double lo, double hi) const;

    std::vector<double> require_number_array(const std::string& path) const;

    // Applies "dotted.path=json_or_string". Creates intermediate objects.
    void apply_override(const std::string& assignment);
    void set(const std::string& path, Json value);

    // Parses --config / --set from argv. Returns the loaded config. Unknown
    // arguments are left in `rest` for the caller to interpret.
    static Config from_args(int argc, char** argv, std::vector<std::string>& rest,
                            const std::string& default_config_path = "");

    std::string dump(int indent = 2) const { return root_.dump(indent); }

private:
    const Json* find_path(const std::string& path) const;
    [[noreturn]] void missing(const std::string& path) const;

    Json root_;
    std::string origin_ = "<empty>";
};

}  // namespace fabsim

#endif  // FABSIM_CONFIG_HPP
