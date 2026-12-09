#include "fabsim/config.hpp"

#include <cstring>
#include <sstream>

namespace fabsim {
namespace {

std::vector<std::string> split_path(const std::string& path) {
    std::vector<std::string> parts;
    if (path.empty()) return parts;
    std::size_t start = 0;
    for (;;) {
        std::size_t dot = path.find('.', start);
        if (dot == std::string::npos) {
            parts.push_back(path.substr(start));
            break;
        }
        parts.push_back(path.substr(start, dot - start));
        start = dot + 1;
    }
    for (const auto& p : parts) {
        if (p.empty()) throw ConfigError("config: path '" + path + "' has an empty segment");
    }
    return parts;
}

}  // namespace

Config Config::from_file(const std::string& path) {
    Json root;
    try {
        root = Json::parse_file(path);
    } catch (const JsonError& e) {
        throw ConfigError(std::string("config: ") + e.what());
    }
    if (!root.is_object())
        throw ConfigError("config: '" + path + "' must contain a JSON object at the top level");
    Config c(std::move(root));
    c.origin_ = path;
    return c;
}

Config Config::from_string(const std::string& text, const std::string& origin) {
    Json root;
    try {
        root = Json::parse(text);
    } catch (const JsonError& e) {
        throw ConfigError(std::string("config (") + origin + "): " + e.what());
    }
    if (!root.is_object())
        throw ConfigError("config (" + origin + "): top level must be an object");
    Config c(std::move(root));
    c.origin_ = origin;
    return c;
}

const Json* Config::find_path(const std::string& path) const {
    const Json* node = &root_;
    for (const auto& part : split_path(path)) {
        if (!node->is_object()) return nullptr;
        node = node->find(part);
        if (!node) return nullptr;
    }
    return node;
}

void Config::missing(const std::string& path) const {
    throw ConfigError("config (" + origin_ + "): required key '" + path + "' is missing");
}

bool Config::has(const std::string& path) const {
    return find_path(path) != nullptr;
}

Config Config::section(const std::string& path) const {
    const Json* node = find_path(path);
    if (!node) missing(path);
    if (!node->is_object()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' is not an object");
    }
    Config c(*node);
    c.origin_ = origin_ + ":" + path;
    return c;
}

std::vector<std::string> Config::keys(const std::string& path) const {
    const Json* node = path.empty() ? &root_ : find_path(path);
    if (!node) missing(path);
    if (!node->is_object()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' is not an object");
    }
    std::vector<std::string> out;
    out.reserve(node->as_object().size());
    for (const auto& kv : node->as_object())
        out.push_back(kv.first);
    return out;
}

const Json& Config::require_value(const std::string& path) const {
    const Json* node = find_path(path);
    if (!node) missing(path);
    return *node;
}

double Config::require_number(const std::string& path) const {
    const Json& v = require_value(path);
    if (!v.is_number()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be a number");
    }
    return v.as_double();
}

std::int64_t Config::require_int(const std::string& path) const {
    const Json& v = require_value(path);
    if (!v.is_int()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be an integer");
    }
    return v.as_int();
}

std::string Config::require_string(const std::string& path) const {
    const Json& v = require_value(path);
    if (!v.is_string()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be a string");
    }
    return v.as_string();
}

bool Config::require_bool(const std::string& path) const {
    const Json& v = require_value(path);
    if (!v.is_bool()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be a boolean");
    }
    return v.as_bool();
}

double Config::number(const std::string& path, double fallback) const {
    const Json* v = find_path(path);
    if (!v) return fallback;
    if (!v->is_number()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be a number");
    }
    return v->as_double();
}

std::int64_t Config::integer(const std::string& path, std::int64_t fallback) const {
    const Json* v = find_path(path);
    if (!v) return fallback;
    if (!v->is_int()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be an integer");
    }
    return v->as_int();
}

std::string Config::string(const std::string& path, const std::string& fallback) const {
    const Json* v = find_path(path);
    if (!v) return fallback;
    if (!v->is_string()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be a string");
    }
    return v->as_string();
}

bool Config::boolean(const std::string& path, bool fallback) const {
    const Json* v = find_path(path);
    if (!v) return fallback;
    if (!v->is_bool()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be a boolean");
    }
    return v->as_bool();
}

double Config::require_number_in(const std::string& path, double lo, double hi) const {
    const double v = require_number(path);
    if (!(v >= lo && v <= hi)) {
        std::ostringstream ss;
        ss << "config (" << origin_ << "): '" << path << "' = " << v
           << " is outside the supported range [" << lo << ", " << hi
           << "]. The model's simplifying assumptions are documented only inside that range.";
        throw ConfigError(ss.str());
    }
    return v;
}

std::vector<double> Config::require_number_array(const std::string& path) const {
    const Json& v = require_value(path);
    if (!v.is_array()) {
        throw ConfigError("config (" + origin_ + "): '" + path + "' must be an array of numbers");
    }
    std::vector<double> out;
    out.reserve(v.size());
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (!v[i].is_number()) {
            throw ConfigError("config (" + origin_ + "): '" + path + "[" + std::to_string(i) +
                              "]' must be a number");
        }
        out.push_back(v[i].as_double());
    }
    return out;
}

void Config::set(const std::string& path, Json value) {
    const auto parts = split_path(path);
    if (parts.empty()) throw ConfigError("config: set() needs a non-empty path");
    Json* node = &root_;
    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
        Json& child = (*node)[parts[i]];
        if (child.is_null()) child = Json::object();
        if (!child.is_object()) {
            throw ConfigError("config: cannot set '" + path + "': '" + parts[i] +
                              "' is not an object");
        }
        node = &child;
    }
    (*node)[parts.back()] = std::move(value);
}

void Config::apply_override(const std::string& assignment) {
    const std::size_t eq = assignment.find('=');
    if (eq == std::string::npos || eq == 0) {
        throw ConfigError("config: --set expects dotted.path=value, got '" + assignment + "'");
    }
    const std::string path = assignment.substr(0, eq);
    const std::string raw = assignment.substr(eq + 1);
    Json value;
    try {
        // A bare token that parses as JSON becomes a number, bool or null;
        // anything else is taken literally as a string.
        value = Json::parse(raw);
    } catch (const JsonError&) {
        value = Json(raw);
    }
    set(path, std::move(value));
}

Config Config::from_args(int argc, char** argv, std::vector<std::string>& rest,
                         const std::string& default_config_path) {
    std::string config_path = default_config_path;
    std::vector<std::string> overrides;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--config") {
            if (i + 1 >= argc) throw ConfigError("config: --config needs a path");
            config_path = argv[++i];
        } else if (arg.rfind("--config=", 0) == 0) {
            config_path = arg.substr(std::strlen("--config="));
        } else if (arg == "--set") {
            if (i + 1 >= argc) throw ConfigError("config: --set needs dotted.path=value");
            overrides.emplace_back(argv[++i]);
        } else if (arg.rfind("--set=", 0) == 0) {
            overrides.push_back(arg.substr(std::strlen("--set=")));
        } else {
            rest.push_back(arg);
        }
    }
    Config c = config_path.empty() ? Config() : Config::from_file(config_path);
    if (config_path.empty()) c.origin_ = "<defaults>";
    for (const auto& o : overrides)
        c.apply_override(o);
    return c;
}

}  // namespace fabsim
