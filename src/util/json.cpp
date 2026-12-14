#include "util/json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace lyricbar::util {

namespace {

const std::string kEmptyString;
const JsonValue::Array kEmptyArray;
const JsonValue::Object kEmptyObject;

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class Parser {
public:
    explicit Parser(std::string_view s) : s_(s) {}

    std::optional<JsonValue> parseRoot() {
        skipWs();
        auto val = parseValue(0);
        if (!val) return std::nullopt;
        skipWs();
        if (pos_ != s_.size()) return std::nullopt;
        return val;
    }

private:
    static constexpr int kMaxDepth = 128;

    void skipWs() {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool consume(std::string_view lit) {
        if (s_.substr(pos_, lit.size()) == lit) {
            pos_ += lit.size();
            return true;
        }
        return false;
    }

    std::optional<JsonValue> parseValue(int depth) {
        if (depth > kMaxDepth) return std::nullopt;
        skipWs();
        if (pos_ >= s_.size()) return std::nullopt;
        char c = s_[pos_];
        if (c == '{') return parseObject(depth + 1);
        if (c == '[') return parseArray(depth + 1);
        if (c == '"') {
            auto str = parseString();
            if (!str) return std::nullopt;
            return JsonValue(std::move(*str));
        }
        if (c == 't' && consume("true")) return JsonValue(true);
        if (c == 'f' && consume("false")) return JsonValue(false);
        if (c == 'n' && consume("null")) return JsonValue(nullptr);
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
        return std::nullopt;
    }

    std::optional<uint32_t> parseHex4() {
        if (pos_ + 4 > s_.size()) return std::nullopt;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return std::nullopt;
        }
        return v;
    }

    std::optional<std::string> parseString() {
        if (pos_ >= s_.size() || s_[pos_] != '"') return std::nullopt;
        ++pos_;
        std::string out;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return out;
            if (c == '\\') {
                if (pos_ >= s_.size()) return std::nullopt;
                char e = s_[pos_++];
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
                        auto u1 = parseHex4();
                        if (!u1) return std::nullopt;
                        uint32_t cp = *u1;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (pos_ + 2 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                                pos_ += 2;
                                auto u2 = parseHex4();
                                if (!u2) return std::nullopt;
                                if (*u2 >= 0xDC00 && *u2 <= 0xDFFF) {
                                    cp = 0x10000 + (((cp - 0xD800) << 10) | (*u2 - 0xDC00));
                                }
                            }
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default: return std::nullopt;
                }
            } else {
                out.push_back(c);
            }
        }
        return std::nullopt;
    }

    std::optional<JsonValue> parseNumber() {
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size()) return std::nullopt;
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        } else {
            return std::nullopt;
        }
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return std::nullopt;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return std::nullopt;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        std::string token(s_.substr(start, pos_ - start));
        char* endPtr = nullptr;
        double val = std::strtod(token.c_str(), &endPtr);
        if (!endPtr || *endPtr != '\0') return std::nullopt;
        return JsonValue(val);
    }

    std::optional<JsonValue> parseArray(int depth) {
        ++pos_; // '['
        JsonValue::Array arr;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return JsonValue(std::move(arr));
        }
        while (pos_ < s_.size()) {
            auto item = parseValue(depth);
            if (!item) return std::nullopt;
            arr.push_back(std::move(*item));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                return JsonValue(std::move(arr));
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    std::optional<JsonValue> parseObject(int depth) {
        ++pos_; // '{'
        JsonValue::Object obj;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return JsonValue(std::move(obj));
        }
        while (pos_ < s_.size()) {
            skipWs();
            auto key = parseString();
            if (!key) return std::nullopt;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return std::nullopt;
            ++pos_;
            auto val = parseValue(depth);
            if (!val) return std::nullopt;
            obj.emplace(std::move(*key), std::move(*val));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                return JsonValue(std::move(obj));
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    std::string_view s_;
    size_t pos_ = 0;
};

void escapeJsonString(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

void dumpValue(const JsonValue& v, std::string& out, int indent, int level) {
    auto addIndent = [&](int lvl) {
        if (indent >= 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(indent * lvl), ' ');
        }
    };

    switch (v.type()) {
        case JsonValue::Type::Null:
            out += "null";
            break;
        case JsonValue::Type::Bool:
            out += v.asBool() ? "true" : "false";
            break;
        case JsonValue::Type::Number: {
            double d = v.asDouble();
            if (std::isfinite(d) && std::floor(d) == d && std::abs(d) < 9e15) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(d));
                out += buf;
            } else {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.15g", d);
                out += buf;
            }
            break;
        }
        case JsonValue::Type::String:
            escapeJsonString(out, v.asString());
            break;
        case JsonValue::Type::Array: {
            const auto& arr = v.asArray();
            if (arr.empty()) { out += "[]"; break; }
            out.push_back('[');
            for (size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) out.push_back(',');
                addIndent(level + 1);
                dumpValue(arr[i], out, indent, level + 1);
            }
            addIndent(level);
            out.push_back(']');
            break;
        }
        case JsonValue::Type::Object: {
            const auto& obj = v.asObject();
            if (obj.empty()) { out += "{}"; break; }
            out.push_back('{');
            bool first = true;
            for (const auto& [k, val] : obj) {
                if (!first) out.push_back(',');
                first = false;
                addIndent(level + 1);
                escapeJsonString(out, k);
                out += (indent >= 0 ? ": " : ":");
                dumpValue(val, out, indent, level + 1);
            }
            addIndent(level);
            out.push_back('}');
            break;
        }
    }
}

} // namespace

JsonValue::Type JsonValue::type() const {
    return static_cast<Type>(data_.index());
}

bool JsonValue::asBool(bool fallback) const {
    if (auto* p = std::get_if<bool>(&data_)) return *p;
    return fallback;
}

double JsonValue::asDouble(double fallback) const {
    if (auto* p = std::get_if<double>(&data_)) return *p;
    return fallback;
}

int64_t JsonValue::asInt64(int64_t fallback) const {
    if (auto* p = std::get_if<double>(&data_)) return static_cast<int64_t>(*p);
    return fallback;
}

const std::string& JsonValue::asString() const {
    if (auto* p = std::get_if<std::string>(&data_)) return *p;
    return kEmptyString;
}

std::string JsonValue::asStringOr(std::string_view fallback) const {
    if (auto* p = std::get_if<std::string>(&data_)) return *p;
    return std::string(fallback);
}

const JsonValue::Array& JsonValue::asArray() const {
    if (auto* p = std::get_if<Array>(&data_)) return *p;
    return kEmptyArray;
}

const JsonValue::Object& JsonValue::asObject() const {
    if (auto* p = std::get_if<Object>(&data_)) return *p;
    return kEmptyObject;
}

const JsonValue* JsonValue::get(const std::string& key) const {
    if (auto* obj = std::get_if<Object>(&data_)) {
        auto it = obj->find(key);
        if (it != obj->end()) return &it->second;
    }
    return nullptr;
}

JsonValue& JsonValue::operator[](const std::string& key) {
    if (!isObject()) data_ = Object{};
    return std::get<Object>(data_)[key];
}

std::string JsonValue::dump(int indent) const {
    std::string out;
    dumpValue(*this, out, indent, 0);
    return out;
}

std::optional<JsonValue> JsonValue::parse(std::string_view input) {
    Parser p(input);
    return p.parseRoot();
}

} // namespace lyricbar::util
