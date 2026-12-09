#include "fabsim/logging.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>

#include "fabsim/events.hpp"  // utc_timestamp_now
#include "fabsim/json.hpp"    // json_escape, json_number_to_string

namespace fabsim {
namespace {

struct LogState {
    std::mutex mu;
    LogLevel level = LogLevel::Info;
    LogFormat format = LogFormat::Text;
    std::ofstream file;
    std::atomic<std::int64_t> warn_count{0};
    std::atomic<std::int64_t> error_count{0};
};

LogState& state() {
    static LogState s;
    static bool initialised = false;
    if (!initialised) {
        initialised = true;
        if (const char* lv = std::getenv("FABSIM_LOG_LEVEL")) {
            s.level = log_level_from_string(lv);
        }
        if (const char* fmt = std::getenv("FABSIM_LOG_FORMAT")) {
            s.format = (std::string(fmt) == "json") ? LogFormat::Json : LogFormat::Text;
        }
    }
    return s;
}

std::string lower(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

void append_value_text(std::string& out, const LogField& f) {
    switch (f.kind) {
        case LogField::Kind::String: out += f.s; break;
        case LogField::Kind::Int: out += std::to_string(f.i); break;
        case LogField::Kind::Double: out += json_number_to_string(f.d); break;
        case LogField::Kind::Bool: out += f.b ? "true" : "false"; break;
    }
}

void append_value_json(std::string& out, const LogField& f) {
    switch (f.kind) {
        case LogField::Kind::String: out += json_escape(f.s); break;
        case LogField::Kind::Int: out += std::to_string(f.i); break;
        case LogField::Kind::Double: out += json_number_to_string(f.d); break;
        case LogField::Kind::Bool: out += f.b ? "true" : "false"; break;
    }
}

}  // namespace

const char* to_string(LogLevel l) {
    switch (l) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info: return "INFO";
        case LogLevel::Warn: return "WARN";
        case LogLevel::Error: return "ERROR";
        case LogLevel::Off: return "OFF";
    }
    return "?";
}

LogLevel log_level_from_string(const std::string& s) {
    const std::string v = lower(s);
    if (v == "trace") return LogLevel::Trace;
    if (v == "debug") return LogLevel::Debug;
    if (v == "info") return LogLevel::Info;
    if (v == "warn" || v == "warning") return LogLevel::Warn;
    if (v == "error") return LogLevel::Error;
    if (v == "off" || v == "none") return LogLevel::Off;
    std::fprintf(stderr, "fabsim/logging: unknown log level '%s', using info\n", s.c_str());
    return LogLevel::Info;
}

void set_log_level(LogLevel l) {
    auto& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.level = l;
}

LogLevel log_level() {
    auto& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    return s.level;
}

void set_log_format(LogFormat f) {
    auto& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    s.format = f;
}

void set_log_file(const std::string& path) {
    auto& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.file.is_open()) s.file.close();
    if (path.empty()) return;
    s.file.open(path, std::ios::out | std::ios::app);
    if (!s.file) throw std::runtime_error("fabsim/logging: cannot open log file '" + path + "'");
}

void log_record(LogLevel level, const char* component, const std::string& message,
                const std::vector<LogField>& fields) {
    auto& s = state();
    if (level == LogLevel::Warn) s.warn_count.fetch_add(1);
    if (level == LogLevel::Error) s.error_count.fetch_add(1);

    const std::string ts = utc_timestamp_now();
    std::string line;
    line.reserve(128 + message.size());

    std::lock_guard<std::mutex> lock(s.mu);
    if (level < s.level) return;

    if (s.format == LogFormat::Json) {
        line += "{\"ts\":";
        line += json_escape(ts);
        line += ",\"level\":";
        line += json_escape(to_string(level));
        line += ",\"component\":";
        line += json_escape(component != nullptr ? component : "");
        line += ",\"message\":";
        line += json_escape(message);
        for (const auto& f : fields) {
            line += ',';
            line += json_escape(f.key);
            line += ':';
            append_value_json(line, f);
        }
        line += '}';
    } else {
        line += ts;
        line += "  ";
        line += to_string(level);
        // Pad the level to a fixed width so the columns line up.
        for (std::size_t pad = std::string(to_string(level)).size(); pad < 5; ++pad)
            line += ' ';
        line += "  ";
        line += component != nullptr ? component : "";
        line += "  ";
        line += message;
        for (const auto& f : fields) {
            line += "  ";
            line += f.key;
            line += '=';
            append_value_text(line, f);
        }
    }

    if (s.file.is_open()) {
        s.file << line << '\n';
        s.file.flush();
    } else {
        std::fputs(line.c_str(), stderr);
        std::fputc('\n', stderr);
    }
}

std::int64_t log_count(LogLevel level) {
    auto& s = state();
    if (level == LogLevel::Warn) return s.warn_count.load();
    if (level == LogLevel::Error) return s.error_count.load();
    return 0;
}

void reset_log_counts() {
    auto& s = state();
    s.warn_count.store(0);
    s.error_count.store(0);
}

}  // namespace fabsim
