#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace lyricbar::util {

class JsonValue {
public:
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;

    enum class Type { Null, Bool, Number, String, Array, Object };

    JsonValue() : data_(std::monostate{}) {}
    JsonValue(std::nullptr_t) : data_(std::monostate{}) {}
    JsonValue(bool b) : data_(b) {}
    JsonValue(int v) : data_(static_cast<double>(v)) {}
    JsonValue(int64_t v) : data_(static_cast<double>(v)) {}
    JsonValue(double v) : data_(v) {}
    JsonValue(const char* s) : data_(std::string(s)) {}
    JsonValue(std::string s) : data_(std::move(s)) {}
    JsonValue(Array a) : data_(std::move(a)) {}
    JsonValue(Object o) : data_(std::move(o)) {}

    Type type() const;
    bool isNull() const { return type() == Type::Null; }
    bool isBool() const { return type() == Type::Bool; }
    bool isNumber() const { return type() == Type::Number; }
    bool isString() const { return type() == Type::String; }
    bool isArray() const { return type() == Type::Array; }
    bool isObject() const { return type() == Type::Object; }

    bool asBool(bool fallback = false) const;
    double asDouble(double fallback = 0.0) const;
    int64_t asInt64(int64_t fallback = 0) const;
    const std::string& asString() const;
    std::string asStringOr(std::string_view fallback) const;
    const Array& asArray() const;
    const Object& asObject() const;

    const JsonValue* get(const std::string& key) const;
    bool has(const std::string& key) const { return get(key) != nullptr; }
    JsonValue& operator[](const std::string& key);

    std::string dump(int indent = -1) const;

    static std::optional<JsonValue> parse(std::string_view input);

private:
    std::variant<std::monostate, bool, double, std::string, Array, Object> data_;
};

} // namespace lyricbar::util
