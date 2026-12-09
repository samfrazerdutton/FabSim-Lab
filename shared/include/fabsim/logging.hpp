// FabSim-Lab shared: structured logging.
//
// Logs here are operational diagnostics -- "the vacuum model clamped to its
// floor pressure", "the CUDA path fell back to CPU". They are NOT the telemetry
// stream: anything a consumer is meant to analyse goes through the event bus
// with a schema. Keeping those two apart is the reason this file exists rather
// than everything being printf.
//
// Output format is one line per record, either human-readable
//
//     2026-12-08T17:33:00.123456Z  INFO  fabtwin.chamber  pumped down  chamber=ETCH-01
//     pressure_pa=0.67
//
// or JSON (set FABSIM_LOG_FORMAT=json), which is what CI collects. Fields are
// typed key/value pairs so a JSON log is machine-parseable without regexes.
//
// Thread safety: a single global mutex serializes writes, so interleaved lines
// from concurrent chamber threads stay intact.

#ifndef FABSIM_LOGGING_HPP
#define FABSIM_LOGGING_HPP

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace fabsim {

enum class LogLevel { Trace = 0, Debug = 1, Info = 2, Warn = 3, Error = 4, Off = 5 };

const char* to_string(LogLevel l);
// Parses "trace".."off", case-insensitive. Returns Info for an unknown string
// and logs a warning, because a typo in a log level must not abort a run.
LogLevel log_level_from_string(const std::string& s);

// Process-wide minimum level. Initialised from the FABSIM_LOG_LEVEL
// environment variable on first use, defaulting to Info.
void set_log_level(LogLevel l);
LogLevel log_level();

enum class LogFormat { Text, Json };
void set_log_format(LogFormat f);

// Redirect log output to a file. Passing an empty path restores stderr.
// Throws std::runtime_error if the file cannot be opened.
void set_log_file(const std::string& path);

// A typed field. Constructing through the helpers below keeps numbers out of
// string formatting, so a JSON log carries real numbers.
struct LogField {
    enum class Kind { String, Int, Double, Bool };
    std::string key;
    Kind kind = Kind::String;
    std::string s;
    std::int64_t i = 0;
    double d = 0.0;
    bool b = false;
};

inline LogField field(std::string key, std::string value) {
    LogField f;
    f.key = std::move(key);
    f.kind = LogField::Kind::String;
    f.s = std::move(value);
    return f;
}
inline LogField field(std::string key, const char* value) {
    return field(std::move(key), std::string(value ? value : ""));
}
inline LogField field(std::string key, std::int64_t value) {
    LogField f;
    f.key = std::move(key);
    f.kind = LogField::Kind::Int;
    f.i = value;
    return f;
}
inline LogField field(std::string key, int value) {
    return field(std::move(key), static_cast<std::int64_t>(value));
}
inline LogField field(std::string key, std::size_t value) {
    return field(std::move(key), static_cast<std::int64_t>(value));
}
inline LogField field(std::string key, double value) {
    LogField f;
    f.key = std::move(key);
    f.kind = LogField::Kind::Double;
    f.d = value;
    return f;
}
inline LogField field(std::string key, bool value) {
    LogField f;
    f.key = std::move(key);
    f.kind = LogField::Kind::Bool;
    f.b = value;
    return f;
}

void log_record(LogLevel level, const char* component, const std::string& message,
                const std::vector<LogField>& fields);

// Count of records emitted at Warn and Error. A test or a run summary can
// assert this is zero rather than scraping the log text.
std::int64_t log_count(LogLevel level);
void reset_log_counts();

}  // namespace fabsim

// Variadic macros so the field pack is only built when the level is enabled.
#define FABSIM_LOG(level, component, message, ...)                                \
    do {                                                                          \
        if ((level) >= ::fabsim::log_level())                                     \
            ::fabsim::log_record((level), (component), (message), {__VA_ARGS__}); \
    } while (0)

// __VA_OPT__ rather than the GNU ",##__VA_ARGS__" extension: the latter is a
// compiler extension that clang rejects under -Werror
// (-Wgnu-zero-variadic-macro-arguments), and these macros are called both with
// and without trailing fields. __VA_OPT__ is standard C++20 and does the job
// portably.
#define LOG_TRACE(component, message, ...) \
    FABSIM_LOG(::fabsim::LogLevel::Trace, component, message __VA_OPT__(, ) __VA_ARGS__)
#define LOG_DEBUG(component, message, ...) \
    FABSIM_LOG(::fabsim::LogLevel::Debug, component, message __VA_OPT__(, ) __VA_ARGS__)
#define LOG_INFO(component, message, ...) \
    FABSIM_LOG(::fabsim::LogLevel::Info, component, message __VA_OPT__(, ) __VA_ARGS__)
#define LOG_WARN(component, message, ...) \
    FABSIM_LOG(::fabsim::LogLevel::Warn, component, message __VA_OPT__(, ) __VA_ARGS__)
#define LOG_ERROR(component, message, ...) \
    FABSIM_LOG(::fabsim::LogLevel::Error, component, message __VA_OPT__(, ) __VA_ARGS__)

#endif  // FABSIM_LOGGING_HPP
