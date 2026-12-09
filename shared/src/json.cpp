#include "fabsim/json.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace fabsim {
namespace {

const char* type_name(Json::Type t) {
    switch (t) {
        case Json::Type::Null: return "null";
        case Json::Type::Bool: return "bool";
        case Json::Type::Int: return "int";
        case Json::Type::Double: return "double";
        case Json::Type::String: return "string";
        case Json::Type::Array: return "array";
        case Json::Type::Object: return "object";
    }
    return "?";
}

[[noreturn]] void type_error(Json::Type got, const char* want) {
    throw JsonError(std::string("json: expected ") + want + ", have " + type_name(got));
}

class Parser {
public:
    explicit Parser(const std::string& text) : s_(text) {}

    Json parse() {
        skip_ws();
        Json v = parse_value(0);
        skip_ws();
        if (i_ != s_.size()) fail("trailing content after top-level value");
        return v;
    }

private:
    static constexpr int kMaxDepth = 64;

    [[noreturn]] void fail(const std::string& msg) const {
        throw JsonError("json parse error at byte " + std::to_string(i_) + ": " + msg);
    }

    void skip_ws() {
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++i_;
            } else {
                break;
            }
        }
    }

    char peek() const {
        if (i_ >= s_.size()) fail("unexpected end of input");
        return s_[i_];
    }

    void expect(char c) {
        if (i_ >= s_.size() || s_[i_] != c) {
            fail(std::string("expected '") + c + "'");
        }
        ++i_;
    }

    bool literal(const char* lit) {
        std::size_t n = std::strlen(lit);
        if (s_.compare(i_, n, lit) == 0) {
            i_ += n;
            return true;
        }
        return false;
    }

    Json parse_value(int depth) {
        if (depth > kMaxDepth) fail("nesting deeper than 64 levels");
        char c = peek();
        switch (c) {
            case '{': return parse_object(depth);
            case '[': return parse_array(depth);
            case '"': return Json(parse_string());
            case 't':
                if (literal("true")) return Json(true);
                fail("invalid literal");
            case 'f':
                if (literal("false")) return Json(false);
                fail("invalid literal");
            case 'n':
                if (literal("null")) return Json(nullptr);
                fail("invalid literal");
            default: return parse_number();
        }
    }

    Json parse_object(int depth) {
        expect('{');
        Json::Object obj;
        skip_ws();
        if (peek() == '}') {
            ++i_;
            return Json(std::move(obj));
        }
        for (;;) {
            skip_ws();
            if (peek() != '"') fail("object key must be a string");
            std::string key = parse_string();
            skip_ws();
            expect(':');
            skip_ws();
            obj.emplace_back(std::move(key), parse_value(depth + 1));
            skip_ws();
            char c = peek();
            if (c == ',') {
                ++i_;
                continue;
            }
            if (c == '}') {
                ++i_;
                return Json(std::move(obj));
            }
            fail("expected ',' or '}' in object");
        }
    }

    Json parse_array(int depth) {
        expect('[');
        Json::Array arr;
        skip_ws();
        if (peek() == ']') {
            ++i_;
            return Json(std::move(arr));
        }
        for (;;) {
            skip_ws();
            arr.push_back(parse_value(depth + 1));
            skip_ws();
            char c = peek();
            if (c == ',') {
                ++i_;
                continue;
            }
            if (c == ']') {
                ++i_;
                return Json(std::move(arr));
            }
            fail("expected ',' or ']' in array");
        }
    }

    // Appends the UTF-8 encoding of a Unicode code point.
    static void append_utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    unsigned parse_hex4() {
        if (i_ + 4 > s_.size()) fail("truncated unicode escape");
        unsigned v = 0;
        for (std::size_t k = 0; k < 4; ++k) {
            char c = s_[i_ + k];
            v <<= 4;
            if (c >= '0' && c <= '9') {
                v |= static_cast<unsigned>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                v |= static_cast<unsigned>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                v |= static_cast<unsigned>(c - 'A' + 10);
            } else {
                fail("invalid hex digit in unicode escape");
            }
        }
        i_ += 4;
        return v;
    }

    std::string parse_string() {
        expect('"');
        std::string out;
        for (;;) {
            if (i_ >= s_.size()) fail("unterminated string");
            char c = s_[i_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) fail("raw control character in string");
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i_ >= s_.size()) fail("unterminated escape");
            char e = s_[i_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = parse_hex4();
                    // Combine a surrogate pair if one follows.
                    if (cp >= 0xD800 && cp <= 0xDBFF && i_ + 1 < s_.size() && s_[i_] == '\\' &&
                        s_[i_ + 1] == 'u') {
                        std::size_t save = i_;
                        i_ += 2;
                        unsigned lo = parse_hex4();
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else {
                            i_ = save;  // lone high surrogate; emit as-is
                        }
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: fail("unknown escape sequence");
            }
        }
    }

    Json parse_number() {
        std::size_t start = i_;
        if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+')) ++i_;
        bool any_digit = false;
        while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
            ++i_;
            any_digit = true;
        }
        bool is_double = false;
        if (i_ < s_.size() && s_[i_] == '.') {
            is_double = true;
            ++i_;
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
                ++i_;
                any_digit = true;
            }
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            is_double = true;
            ++i_;
            if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+')) ++i_;
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9')
                ++i_;
        }
        if (!any_digit) fail("invalid number");
        std::string tok = s_.substr(start, i_ - start);
        if (!is_double) {
            errno = 0;
            char* end = nullptr;
            long long v = std::strtoll(tok.c_str(), &end, 10);
            if (errno == 0 && end && *end == '\0') return Json(v);
            // Out of int64 range: fall through to the unconditional
            // strtod() parse below, which is what actually keeps it as a
            // double. (is_double was reassigned here in an earlier version;
            // nothing after this point reads it, so the assignment was dead.)
        }
        char* end = nullptr;
        double d = std::strtod(tok.c_str(), &end);
        if (!end || *end != '\0') fail("invalid number");
        return Json(d);
    }

    const std::string& s_;
    mutable std::size_t i_ = 0;
};

}  // namespace

bool Json::as_bool() const {
    if (type_ != Type::Bool) type_error(type_, "bool");
    return bool_;
}

std::int64_t Json::as_int() const {
    if (type_ != Type::Int) type_error(type_, "int");
    return int_;
}

double Json::as_double() const {
    if (type_ == Type::Double) return double_;
    if (type_ == Type::Int) return static_cast<double>(int_);
    type_error(type_, "number");
}

const std::string& Json::as_string() const {
    if (type_ != Type::String) type_error(type_, "string");
    return string_;
}

const Json::Array& Json::as_array() const {
    if (type_ != Type::Array) type_error(type_, "array");
    return array_;
}

Json::Array& Json::as_array() {
    if (type_ != Type::Array) type_error(type_, "array");
    return array_;
}

const Json::Object& Json::as_object() const {
    if (type_ != Type::Object) type_error(type_, "object");
    return object_;
}

Json::Object& Json::as_object() {
    if (type_ != Type::Object) type_error(type_, "object");
    return object_;
}

bool Json::contains(const std::string& key) const {
    return find(key) != nullptr;
}

const Json* Json::find(const std::string& key) const {
    if (type_ != Type::Object) return nullptr;
    for (const auto& kv : object_) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

Json& Json::operator[](const std::string& key) {
    if (type_ == Type::Null) {
        type_ = Type::Object;
    }
    if (type_ != Type::Object) type_error(type_, "object");
    for (auto& kv : object_) {
        if (kv.first == key) return kv.second;
    }
    object_.emplace_back(key, Json());
    return object_.back().second;
}

const Json& Json::at(const std::string& key) const {
    const Json* v = find(key);
    if (!v) throw JsonError("json: missing required key '" + key + "'");
    return *v;
}

void Json::push_back(Json v) {
    if (type_ == Type::Null) {
        type_ = Type::Array;
    }
    if (type_ != Type::Array) type_error(type_, "array");
    array_.push_back(std::move(v));
}

std::size_t Json::size() const {
    if (type_ == Type::Array) return array_.size();
    if (type_ == Type::Object) return object_.size();
    return 0;
}

const Json& Json::operator[](std::size_t i) const {
    if (type_ != Type::Array) type_error(type_, "array");
    if (i >= array_.size()) throw JsonError("json: array index out of range");
    return array_[i];
}

double Json::number_or(const std::string& key, double fallback) const {
    const Json* v = find(key);
    return v ? v->as_double() : fallback;
}

std::int64_t Json::int_or(const std::string& key, std::int64_t fallback) const {
    const Json* v = find(key);
    return v ? v->as_int() : fallback;
}

std::string Json::string_or(const std::string& key, const std::string& fallback) const {
    const Json* v = find(key);
    return v ? v->as_string() : fallback;
}

bool Json::bool_or(const std::string& key, bool fallback) const {
    const Json* v = find(key);
    return v ? v->as_bool() : fallback;
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    out += '"';
    for (char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"':
                out += '\\';
                out += '"';
                break;
            case '\\':
                out += '\\';
                out += '\\';
                break;
            case '\b':
                out += '\\';
                out += 'b';
                break;
            case '\f':
                out += '\\';
                out += 'f';
                break;
            case '\n':
                out += '\\';
                out += 'n';
                break;
            case '\r':
                out += '\\';
                out += 'r';
                break;
            case '\t':
                out += '\\';
                out += 't';
                break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "u%04x", c);
                    out += '\\';
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
    return out;
}

std::string json_number_to_string(double v) {
    if (std::isnan(v) || std::isinf(v)) {
        throw JsonError("json: cannot serialize a non-finite number (" +
                        std::string(std::isnan(v) ? "NaN" : "inf") + ")");
    }
    // Shortest round-tripping decimal: try increasing precision until the
    // printed form parses back to the same bits.
    char buf[40];
    for (int prec = 15; prec <= 17; ++prec) {
        std::snprintf(buf, sizeof buf, "%.*g", prec, v);
        if (std::strtod(buf, nullptr) == v) break;
    }
    std::string s(buf);
    // "%g" can emit "1e+20"; JSON accepts that, but normalize "inf"-free
    // integral values like "5" so they stay readable. No change needed
    // otherwise -- a JSON number may carry an exponent.
    return s;
}

void Json::dump_to(std::string& out, int indent, int depth) const {
    const bool pretty = indent >= 0;
    const std::size_t step = pretty ? static_cast<std::size_t>(indent) : 0;
    const std::string pad =
        pretty ? std::string(step * (static_cast<std::size_t>(depth) + 1), ' ') : std::string();
    const std::string pad_close =
        pretty ? std::string(step * static_cast<std::size_t>(depth), ' ') : std::string();

    switch (type_) {
        case Type::Null: out += "null"; return;
        case Type::Bool: out += bool_ ? "true" : "false"; return;
        case Type::Int: out += std::to_string(int_); return;
        case Type::Double: out += json_number_to_string(double_); return;
        case Type::String: out += json_escape(string_); return;
        case Type::Array: {
            if (array_.empty()) {
                out += "[]";
                return;
            }
            out += '[';
            for (std::size_t k = 0; k < array_.size(); ++k) {
                if (k) out += ',';
                if (pretty) {
                    out += '\n';
                    out += pad;
                }
                array_[k].dump_to(out, indent, depth + 1);
            }
            if (pretty) {
                out += '\n';
                out += pad_close;
            }
            out += ']';
            return;
        }
        case Type::Object: {
            if (object_.empty()) {
                out += "{}";
                return;
            }
            out += '{';
            for (std::size_t k = 0; k < object_.size(); ++k) {
                if (k) out += ',';
                if (pretty) {
                    out += '\n';
                    out += pad;
                }
                out += json_escape(object_[k].first);
                out += ':';
                if (pretty) out += ' ';
                object_[k].second.dump_to(out, indent, depth + 1);
            }
            if (pretty) {
                out += '\n';
                out += pad_close;
            }
            out += '}';
            return;
        }
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    dump_to(out, indent, 0);
    return out;
}

Json Json::parse(const std::string& text) {
    Parser p(text);
    return p.parse();
}

Json Json::parse_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw JsonError("json: cannot open file '" + path + "'");
    std::ostringstream ss;
    ss << in.rdbuf();
    try {
        return parse(ss.str());
    } catch (const JsonError& e) {
        throw JsonError(std::string(e.what()) + " (in file '" + path + "')");
    }
}

bool operator==(const Json& a, const Json& b) {
    if (a.type_ != b.type_) {
        // Int and Double compare numerically so that config defaults written
        // as 5 match a parsed 5.0.
        if (a.is_number() && b.is_number()) return a.as_double() == b.as_double();
        return false;
    }
    switch (a.type_) {
        case Json::Type::Null: return true;
        case Json::Type::Bool: return a.bool_ == b.bool_;
        case Json::Type::Int: return a.int_ == b.int_;
        case Json::Type::Double: return a.double_ == b.double_;
        case Json::Type::String: return a.string_ == b.string_;
        case Json::Type::Array: return a.array_ == b.array_;
        case Json::Type::Object: return a.object_ == b.object_;
    }
    return false;
}

}  // namespace fabsim
