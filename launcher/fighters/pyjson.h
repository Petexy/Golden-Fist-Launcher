#pragma once

// JSON as the importer's Python reads and writes it (json.loads, json.dumps): numbers stay whole numbers or floats as
// written (a manifest's counts must be whole: Python's `type(value) is int`), a member named twice keeps its first
// place and its last value, NaN and Infinity are read, strings may hold lone surrogates (\ud800); dumps() writes what
// json.dumps writes (ensure_ascii; indent None: ", " and ": " between items, indent n: a new line and n spaces per
// level), byte for byte.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fighters::pyjson {

class Value {
public:
    enum class Type { kNull, kBool, kInt, kFloat, kString, kArray, kObject };

    Value() = default;
    static Value null() { return Value(); }
    static Value boolean(bool b);
    static Value integer(int64_t i);
    static Value floating(double f);
    static Value string(std::string s);
    static Value array(std::vector<Value> items = {});
    static Value object();

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::kNull; }
    bool is_bool() const { return type_ == Type::kBool; }
    bool is_int() const { return type_ == Type::kInt; }      // a whole number (Python int; not a bool)
    bool is_string() const { return type_ == Type::kString; }
    bool is_array() const { return type_ == Type::kArray; }
    bool is_object() const { return type_ == Type::kObject; }

    bool as_bool() const { return bool_; }
    // A whole number in [0, below): Python's `type(value) is int and 0 <= value < below`.
    bool count_below(int64_t below) const { return type_ == Type::kInt && !big_ && int_ >= 0 && int_ < below; }
    int64_t as_int() const { return int_; }
    double as_float() const { return type_ == Type::kInt ? static_cast<double>(int_) : float_; }
    const std::string& str() const { return string_; }       // UTF-8 (a lone surrogate as its 3 bytes)
    bool lone_surrogate() const { return surrogate_; }

    const std::vector<Value>& items() const { return items_; }
    std::vector<Value>& items() { return items_; }
    const std::vector<std::pair<std::string, Value>>& members() const { return members_; }
    // A member, or nullptr.
    const Value* get(std::string_view key) const;
    // Sets a member (its place kept when it is there).
    Value& set(std::string_view key, Value value);
    void push(Value value) { items_.push_back(std::move(value)); }

private:
    friend class Parser;
    Type type_ = Type::kNull;
    bool bool_ = false, big_ = false, surrogate_ = false;
    int64_t int_ = 0;
    double float_ = 0;
    std::string string_;
    std::vector<Value> items_;
    std::vector<std::pair<std::string, Value>> members_;
};

// json.loads of UTF-8 text; none when Python's would raise (ValueError, or RecursionError: nesting past 900).
std::optional<Value> loads(std::string_view text);

// json.dumps(value, indent=indent) (indent < 0: None), sort_keys and ensure_ascii as Python's.
std::string dumps(const Value& value, int indent = -1, bool sort_keys = false, bool ensure_ascii = true);
// A Python float's repr ("0.1", "1e+16", "inf").
std::string float_repr(double f);
// A str's repr as Python writes it ('a', "it's").
std::string str_repr(std::string_view utf8);

} // namespace fighters::pyjson
