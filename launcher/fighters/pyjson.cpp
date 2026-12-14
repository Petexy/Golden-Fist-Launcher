// JSON as the importer's Python reads and writes it (see pyjson.h).

#include "pyjson.h"

#include "unicode.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fighters::pyjson {

Value Value::boolean(bool b) {
    Value v;
    v.type_ = Type::kBool;
    v.bool_ = b;
    return v;
}
Value Value::integer(int64_t i) {
    Value v;
    v.type_ = Type::kInt;
    v.int_ = i;
    return v;
}
Value Value::floating(double f) {
    Value v;
    v.type_ = Type::kFloat;
    v.float_ = f;
    return v;
}
Value Value::string(std::string s) {
    Value v;
    v.type_ = Type::kString;
    v.string_ = std::move(s);
    return v;
}
Value Value::array(std::vector<Value> items) {
    Value v;
    v.type_ = Type::kArray;
    v.items_ = std::move(items);
    return v;
}
Value Value::object() {
    Value v;
    v.type_ = Type::kObject;
    return v;
}

const Value* Value::get(std::string_view key) const {
    for (const auto& [k, v] : members_)
        if (k == key) return &v;
    return nullptr;
}

Value& Value::set(std::string_view key, Value value) {
    for (auto& [k, v] : members_)
        if (k == key) return v = std::move(value);
    members_.emplace_back(std::string(key), std::move(value));
    return members_.back().second;
}

// ---------------------------------------------------------------------------------------------------- reading

class Parser {
public:
    explicit Parser(std::string_view text) : t_(text) {}

    std::optional<Value> document() {
        skip();
        Value v;
        if (!value(v, 0)) return std::nullopt;
        skip();
        if (p_ != t_.size()) return std::nullopt;   // ("Extra data")
        return v;
    }

private:
    void skip() {
        while (p_ < t_.size() && (t_[p_] == ' ' || t_[p_] == '\t' || t_[p_] == '\n' || t_[p_] == '\r')) ++p_;
    }
    bool literal(std::string_view word) {
        if (t_.substr(p_, word.size()) != word) return false;
        p_ += word.size();
        return true;
    }

    bool value(Value& v, int depth) {
        if (depth > 900) return false;              // (Python: RecursionError, which the importer catches too)
        if (p_ >= t_.size()) return false;
        char c = t_[p_];
        if (c == '{') return object(v, depth);
        if (c == '[') return array(v, depth);
        if (c == '"') {
            v.type_ = Value::Type::kString;
            return string(v.string_, v.surrogate_);
        }
        if (literal("null")) return v = Value(), true;
        if (literal("true")) return v = Value::boolean(true), true;
        if (literal("false")) return v = Value::boolean(false), true;
        if (literal("NaN")) return v = Value::floating(NAN), true;
        if (literal("Infinity")) return v = Value::floating(INFINITY), true;
        if (literal("-Infinity")) return v = Value::floating(-INFINITY), true;
        return number(v);
    }

    bool number(Value& v) {
        size_t start = p_, q = p_;
        if (q < t_.size() && t_[q] == '-') ++q;
        if (q >= t_.size() || t_[q] < '0' || t_[q] > '9') return false;
        if (t_[q] == '0') ++q;
        else
            while (q < t_.size() && t_[q] >= '0' && t_[q] <= '9') ++q;
        bool whole = true;
        if (q + 1 < t_.size() && t_[q] == '.' && t_[q + 1] >= '0' && t_[q + 1] <= '9') {
            whole = false;
            q += 1;
            while (q < t_.size() && t_[q] >= '0' && t_[q] <= '9') ++q;
        }
        if (q < t_.size() && (t_[q] == 'e' || t_[q] == 'E')) {
            size_t r = q + 1;
            if (r < t_.size() && (t_[r] == '+' || t_[r] == '-')) ++r;
            if (r < t_.size() && t_[r] >= '0' && t_[r] <= '9') {
                while (r < t_.size() && t_[r] >= '0' && t_[r] <= '9') ++r;
                q = r;
                whole = false;
            }
        }
        std::string_view text = t_.substr(start, q - start);
        p_ = q;
        if (whole) {
            v = Value::integer(0);
            auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v.int_);
            if (ec != std::errc() || end != text.data() + text.size()) {
                v.big_ = true;                          // (past 64 bits: never a count the manifest may have)
                v.int_ = text[0] == '-' ? -1 : INT64_MAX;
            }
            return true;
        }
        std::string copy(text);
        v = Value::floating(std::strtod(copy.c_str(), nullptr));
        return true;
    }

    bool hex4(size_t at, unsigned& out) const {
        if (at + 4 > t_.size()) return false;
        out = 0;
        for (size_t k = 0; k < 4; ++k) {
            char c = t_[at + k];
            unsigned d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                       : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
            if (d > 15) return false;
            out = out * 16 + d;
        }
        return true;
    }

    bool string(std::string& out, bool& surrogate) {
        ++p_;                                           // (the opening quote)
        out.clear();
        while (true) {
            if (p_ >= t_.size()) return false;
            unsigned char c = static_cast<unsigned char>(t_[p_]);
            if (c == '"') {
                ++p_;
                return true;
            }
            if (c < 0x20) return false;                 // (strict: no control characters)
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                ++p_;
                continue;
            }
            if (p_ + 1 >= t_.size()) return false;
            char e = t_[p_ + 1];
            p_ += 2;
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                unsigned u;
                if (!hex4(p_, u)) return false;
                p_ += 4;
                char32_t cp = u;
                if (u >= 0xD800 && u <= 0xDBFF && p_ + 1 < t_.size() && t_[p_] == '\\' && t_[p_ + 1] == 'u') {
                    unsigned low;
                    if (hex4(p_ + 2, low) && low >= 0xDC00 && low <= 0xDFFF) {
                        cp = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                        p_ += 6;
                    }
                }
                if (cp >= 0xD800 && cp <= 0xDFFF) surrogate = true;
                unicode::append(out, cp);
                break;
            }
            default: return false;
            }
        }
    }

    bool array(Value& v, int depth) {
        v = Value::array();
        ++p_;
        skip();
        if (p_ < t_.size() && t_[p_] == ']') return ++p_, true;
        while (true) {
            skip();
            Value item;
            if (!value(item, depth + 1)) return false;
            v.items_.push_back(std::move(item));
            skip();
            if (p_ >= t_.size()) return false;
            if (t_[p_] == ']') return ++p_, true;
            if (t_[p_] != ',') return false;
            ++p_;
        }
    }

    bool object(Value& v, int depth) {
        v = Value::object();
        ++p_;
        skip();
        if (p_ < t_.size() && t_[p_] == '}') return ++p_, true;
        while (true) {
            skip();
            if (p_ >= t_.size() || t_[p_] != '"') return false;
            std::string key;
            bool surrogate = false;
            if (!string(key, surrogate)) return false;
            skip();
            if (p_ >= t_.size() || t_[p_] != ':') return false;
            ++p_;
            skip();
            Value item;
            if (!value(item, depth + 1)) return false;
            v.set(key, std::move(item));
            skip();
            if (p_ >= t_.size()) return false;
            if (t_[p_] == '}') return ++p_, true;
            if (t_[p_] != ',') return false;
            ++p_;
        }
    }

    std::string_view t_;
    size_t p_ = 0;
};

std::optional<Value> loads(std::string_view text) { return Parser(text).document(); }

// ---------------------------------------------------------------------------------------------------- writing

namespace {

void quote(std::string& out, std::string_view text, bool ensure_ascii) {
    out.push_back('"');
    auto put_u = [&](unsigned u) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "\\u%04x", u & 0xFFFFu);
        out += buf;
    };
    size_t i = 0;
    while (i < text.size()) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) put_u(c);
                else out.push_back(static_cast<char>(c));
            }
            ++i;
            continue;
        }
        // a multi-byte character (lone surrogates come as their 3 bytes)
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        char32_t cp = c & (more == 3 ? 0x07 : more == 2 ? 0x0F : 0x1F);
        for (int k = 1; k <= more && i + k < text.size(); ++k) cp = (cp << 6) | (text[i + k] & 0x3F);
        if (!ensure_ascii) {
            out.append(text.substr(i, more + 1));
        } else if (cp >= 0x10000) {
            put_u(0xD800 + ((cp - 0x10000) >> 10));
            put_u(0xDC00 + ((cp - 0x10000) & 0x3FF));
        } else {
            put_u(cp);
        }
        i += more + 1;
    }
    out.push_back('"');
}

void write(std::string& out, const Value& v, int indent, int level, bool sort_keys, bool ensure_ascii) {
    auto newline = [&](int lv) {
        out.push_back('\n');
        out.append(static_cast<size_t>(indent) * lv, ' ');
    };
    switch (v.type()) {
    case Value::Type::kNull: out += "null"; break;
    case Value::Type::kBool: out += v.as_bool() ? "true" : "false"; break;
    case Value::Type::kInt: out += std::to_string(v.as_int()); break;
    case Value::Type::kFloat: {
        double f = v.as_float();
        out += std::isnan(f) ? "NaN" : std::isinf(f) ? (f > 0 ? "Infinity" : "-Infinity") : float_repr(f);
        break;
    }
    case Value::Type::kString: quote(out, v.str(), ensure_ascii); break;
    case Value::Type::kArray: {
        if (v.items().empty()) {
            out += "[]";
            break;
        }
        out.push_back('[');
        bool first = true;
        for (const Value& item : v.items()) {
            if (!first) out += indent >= 0 ? "," : ", ";
            first = false;
            if (indent >= 0) newline(level + 1);
            write(out, item, indent, level + 1, sort_keys, ensure_ascii);
        }
        if (indent >= 0) newline(level);
        out.push_back(']');
        break;
    }
    case Value::Type::kObject: {
        if (v.members().empty()) {
            out += "{}";
            break;
        }
        std::vector<const std::pair<std::string, Value>*> members;
        for (const auto& m : v.members()) members.push_back(&m);
        if (sort_keys)          // (Python compares str by code point: as UTF-8 bytes do)
            std::stable_sort(members.begin(), members.end(), [](auto* a, auto* b) { return a->first < b->first; });
        out.push_back('{');
        bool first = true;
        for (const auto* m : members) {
            if (!first) out += indent >= 0 ? "," : ", ";
            first = false;
            if (indent >= 0) newline(level + 1);
            quote(out, m->first, ensure_ascii);
            out += ": ";
            write(out, m->second, indent, level + 1, sort_keys, ensure_ascii);
        }
        if (indent >= 0) newline(level);
        out.push_back('}');
        break;
    }
    }
}

} // namespace

std::string dumps(const Value& value, int indent, bool sort_keys, bool ensure_ascii) {
    std::string out;
    write(out, value, indent, 0, sort_keys, ensure_ascii);
    return out;
}

std::string float_repr(double f) {
    if (std::isnan(f)) return "nan";
    if (std::isinf(f)) return f > 0 ? "inf" : "-inf";
    if (f == 0) return std::signbit(f) ? "-0.0" : "0.0";
    // the shortest digits that read back as f, placed as Python's repr places them (exponent below -4 or from 16 on:
    // scientific)
    char buf[64];
    auto [end, ec] = std::to_chars(buf, buf + sizeof buf, f, std::chars_format::scientific);
    std::string s(buf, end);
    size_t e = s.find('e');
    std::string mant = s.substr(0, e);
    int exp = std::atoi(s.c_str() + e + 1);
    bool neg = mant[0] == '-';
    if (neg) mant.erase(0, 1);
    std::string digits;
    for (char c : mant)
        if (c != '.') digits.push_back(c);
    std::string out = neg ? "-" : "";
    if (exp < -4 || exp >= 16) {
        out += digits.substr(0, 1);
        if (digits.size() > 1) out += "." + digits.substr(1);
        char eb[16];
        std::snprintf(eb, sizeof eb, "e%c%02d", exp < 0 ? '-' : '+', exp < 0 ? -exp : exp);
        out += eb;
        return out;
    }
    if (exp < 0) {
        out += "0." + std::string(static_cast<size_t>(-exp - 1), '0') + digits;
    } else if (static_cast<size_t>(exp) + 1 >= digits.size()) {
        out += digits + std::string(static_cast<size_t>(exp) + 1 - digits.size(), '0') + ".0";
    } else {
        out += digits.substr(0, exp + 1) + "." + digits.substr(exp + 1);
    }
    return out;
}

std::string str_repr(std::string_view utf8) {
    bool single = utf8.find('\'') != std::string_view::npos && utf8.find('"') == std::string_view::npos;
    char q = single ? '"' : '\'';
    std::string out(1, q);
    auto cps = unicode::decode(utf8);
    if (!cps) return out + std::string(utf8) + q;
    for (char32_t c : *cps) {
        if (c == static_cast<char32_t>(q) || c == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (!unicode::printable(c)) {
            char buf[16];
            if (c < 0x100) std::snprintf(buf, sizeof buf, "\\x%02x", static_cast<unsigned>(c));
            else if (c < 0x10000) std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
            else std::snprintf(buf, sizeof buf, "\\U%08x", static_cast<unsigned>(c));
            out += buf;
        } else {
            unicode::append(out, c);
        }
    }
    out.push_back(q);
    return out;
}

} // namespace fighters::pyjson
