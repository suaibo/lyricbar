#include "util/config.hpp"

#include "util/json.hpp"
#include "util/text.hpp"

#include <windows.h>
#include <shlobj.h>

#include <fstream>
#include <sstream>

namespace lyricbar::util {

namespace {

constexpr wchar_t kRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"LyricBar";

std::string dockToString(HorizontalDock d) {
    switch (d) {
        case HorizontalDock::Left: return "left";
        case HorizontalDock::Right: return "right";
        case HorizontalDock::Custom: return "custom";
    }
    return "left";
}

HorizontalDock stringToDock(std::string_view s) {
    if (s == "right") return HorizontalDock::Right;
    if (s == "custom") return HorizontalDock::Custom;
    return HorizontalDock::Left;
}

} // namespace

std::filesystem::path getAppDataDir() {
    PWSTR rawPath = nullptr;
    std::filesystem::path base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &rawPath)) && rawPath) {
        base = std::filesystem::path(rawPath) / L"LyricBar";
        CoTaskMemFree(rawPath);
    } else {
        base = std::filesystem::temp_directory_path() / L"LyricBar";
    }
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    return base;
}

std::filesystem::path getCacheDir() {
    auto dir = getAppDataDir() / L"cache";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::filesystem::path getConfigPath() {
    return getAppDataDir() / L"config.json";
}

AppConfig loadConfig() {
    AppConfig cfg;
    std::ifstream in(getConfigPath(), std::ios::binary);
    if (!in) return cfg;
    std::ostringstream ss;
    ss << in.rdbuf();
    auto parsed = JsonValue::parse(ss.str());
    if (!parsed || !parsed->isObject()) return cfg;

    if (auto* v = parsed->get("showTranslation")) cfg.showTranslation = v->asBool(cfg.showTranslation);
    if (auto* v = parsed->get("wordByWordKaraoke")) cfg.wordByWordKaraoke = v->asBool(cfg.wordByWordKaraoke);
    if (auto* v = parsed->get("showAlbumCover")) cfg.showAlbumCover = v->asBool(cfg.showAlbumCover);
    if (auto* v = parsed->get("hideWhenIdle")) cfg.hideWhenIdle = v->asBool(cfg.hideWhenIdle);
    if (auto* v = parsed->get("unlockDrag")) cfg.unlockDrag = v->asBool(cfg.unlockDrag);
    if (auto* v = parsed->get("preferSpotify")) cfg.preferSpotify = v->asBool(cfg.preferSpotify);
    if (auto* v = parsed->get("dock")) cfg.dock = stringToDock(v->asStringOr("left"));
    if (auto* v = parsed->get("customOffsetX")) cfg.customOffsetX = static_cast<int>(v->asInt64(cfg.customOffsetX));
    if (auto* v = parsed->get("widthDip")) {
        int w = static_cast<int>(v->asInt64(cfg.widthDip));
        if (w >= 220 && w <= 720) cfg.widthDip = w;
    }
    if (auto* v = parsed->get("offsetMs")) cfg.offsetMs = static_cast<int>(v->asInt64(cfg.offsetMs));
    if (auto* v = parsed->get("preferredSource")) cfg.preferredSource = v->asStringOr("auto");
    if (auto* v = parsed->get("spotifySpDc")) cfg.spotifySpDc = v->asString();
    return cfg;
}

bool saveConfig(const AppConfig& cfg) {
    JsonValue obj(JsonValue::Object{});
    obj["showTranslation"] = cfg.showTranslation;
    obj["wordByWordKaraoke"] = cfg.wordByWordKaraoke;
    obj["showAlbumCover"] = cfg.showAlbumCover;
    obj["hideWhenIdle"] = cfg.hideWhenIdle;
    obj["unlockDrag"] = cfg.unlockDrag;
    obj["preferSpotify"] = cfg.preferSpotify;
    obj["dock"] = dockToString(cfg.dock);
    obj["customOffsetX"] = cfg.customOffsetX;
    obj["widthDip"] = cfg.widthDip;
    obj["offsetMs"] = cfg.offsetMs;
    obj["preferredSource"] = cfg.preferredSource;
    obj["spotifySpDc"] = cfg.spotifySpDc;

    std::ofstream out(getConfigPath(), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << obj.dump(2);
    return out.good();
}

bool isStartWithWindowsEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    bool exists = (RegQueryValueExW(key, kRunValueName, nullptr, &type, nullptr, &size) == ERROR_SUCCESS);
    RegCloseKey(key);
    return exists;
}

bool setStartWithWindows(bool enabled) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enabled) {
        wchar_t exePath[MAX_PATH]{};
        DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            std::wstring quoted = L"\"";
            quoted.append(exePath, len);
            quoted.push_back(L'"');
            ok = (RegSetValueExW(
                key,
                kRunValueName,
                0,
                REG_SZ,
                reinterpret_cast<const BYTE*>(quoted.c_str()),
                static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
        }
    } else {
        LONG res = RegDeleteValueW(key, kRunValueName);
        ok = (res == ERROR_SUCCESS || res == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(key);
    return ok;
}

} // namespace lyricbar::util
