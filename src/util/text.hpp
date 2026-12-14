#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lyricbar::util {

std::wstring utf8ToWide(std::string_view utf8);
std::string wideToUtf8(std::wstring_view wide);

std::string trim(std::string_view s);
std::wstring trimWide(std::wstring_view s);
std::string toLowerAscii(std::string_view s);

// Strips common track noise like "(Remastered 2023)", "[Explicit]", "feat. X" for matching
std::string normalizeTrackText(std::string_view s);

std::string urlEncode(std::string_view s);
std::string base64Decode(std::string_view b64);
std::string htmlUnescape(std::string_view s);

// Simple FNV-1a 64-bit hex hash for cache keys
std::string hashKey(std::string_view s);

} // namespace lyricbar::util
