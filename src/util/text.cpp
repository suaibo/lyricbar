#include "util/text.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <sstream>

namespace lyricbar::util {

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string wideToUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::string trim(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && static_cast<unsigned char>(s[start]) <= 0x20) ++start;
    size_t end = s.size();
    while (end > start && static_cast<unsigned char>(s[end - 1]) <= 0x20) --end;
    return std::string(s.substr(start, end - start));
}

std::wstring trimWide(std::wstring_view s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == L' ' || s[start] == L'\t' || s[start] == L'\r' || s[start] == L'\n')) ++start;
    size_t end = s.size();
    while (end > start && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'\r' || s[end - 1] == L'\n')) --end;
    return std::wstring(s.substr(start, end - start));
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string normalizeTrackText(std::string_view s) {
    std::string lower = toLowerAscii(trim(s));
    // Remove bracketed suffixes like (remastered), [live], (feat. ...)
    std::string cleaned;
    cleaned.reserve(lower.size());
    int parenDepth = 0;
    int bracketDepth = 0;
    for (size_t i = 0; i < lower.size(); ++i) {
        char c = lower[i];
        if (c == '(') { ++parenDepth; continue; }
        if (c == ')') { if (parenDepth > 0) --parenDepth; continue; }
        if (c == '[') { ++bracketDepth; continue; }
        if (c == ']') { if (bracketDepth > 0) --bracketDepth; continue; }
        if (parenDepth > 0 || bracketDepth > 0) continue;
        cleaned.push_back(c);
    }
    // Strip " - remastered..." / " feat. ..."
    for (std::string_view marker : {" - ", " feat.", " ft."}) {
        auto pos = cleaned.find(marker);
        if (pos != std::string::npos && pos > 1) {
            cleaned.erase(pos);
        }
    }
    // Collapse punctuation & whitespace
    std::string out;
    out.reserve(cleaned.size());
    bool lastSpace = false;
    for (unsigned char c : cleaned) {
        if (c < 128) {
            if (std::isalnum(c)) {
                out.push_back(static_cast<char>(c));
                lastSpace = false;
            } else if (!lastSpace && !out.empty()) {
                out.push_back(' ');
                lastSpace = true;
            }
        } else {
            // Preserve UTF-8 multibyte characters (CJK, etc.)
            out.push_back(static_cast<char>(c));
            lastSpace = false;
        }
    }
    return trim(out);
}

std::string urlEncode(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string base64Decode(std::string_view b64) {
    static constexpr std::array<int8_t, 256> kTable = [] {
        std::array<int8_t, 256> t{};
        t.fill(-1);
        for (int i = 'A'; i <= 'Z'; ++i) t[i] = static_cast<int8_t>(i - 'A');
        for (int i = 'a'; i <= 'z'; ++i) t[i] = static_cast<int8_t>(i - 'a' + 26);
        for (int i = '0'; i <= '9'; ++i) t[i] = static_cast<int8_t>(i - '0' + 52);
        t['+'] = 62;
        t['/'] = 63;
        return t;
    }();

    std::string out;
    out.reserve((b64.size() * 3) / 4);
    uint32_t buf = 0;
    int bits = 0;
    for (unsigned char c : b64) {
        if (c == '=') break;
        int8_t v = kTable[c];
        if (v < 0) continue;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((buf >> bits) & 0xFF));
        }
    }
    return out;
}

std::string htmlUnescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            auto semi = s.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 10) {
                auto entity = s.substr(i + 1, semi - i - 1);
                if (entity == "amp") { out.push_back('&'); i = semi; continue; }
                if (entity == "lt") { out.push_back('<'); i = semi; continue; }
                if (entity == "gt") { out.push_back('>'); i = semi; continue; }
                if (entity == "quot") { out.push_back('"'); i = semi; continue; }
                if (entity == "apos" || entity == "#39") { out.push_back('\''); i = semi; continue; }
                if (entity.size() > 1 && entity[0] == '#') {
                    int code = 0;
                    if (entity[1] == 'x' || entity[1] == 'X') {
                        std::sscanf(std::string(entity.substr(2)).c_str(), "%x", &code);
                    } else {
                        std::sscanf(std::string(entity.substr(1)).c_str(), "%d", &code);
                    }
                    if (code > 0 && code < 128) {
                        out.push_back(static_cast<char>(code));
                        i = semi;
                        continue;
                    }
                }
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string hashKey(std::string_view s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

} // namespace lyricbar::util
