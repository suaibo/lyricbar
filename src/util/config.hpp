#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace lyricbar::util {

enum class HorizontalDock {
    Left,
    Right,
    Custom
};

struct AppConfig {
    bool showTranslation = true;
    bool wordByWordKaraoke = true;
    bool showAlbumCover = true;
    bool hideWhenIdle = false;
    bool unlockDrag = false;
    bool demoMode = false;
    bool preferSpotify = true; // Auto-prioritize Spotify SMTC & window over browsers
    HorizontalDock dock = HorizontalDock::Left;
    int customOffsetX = 12;   // DIPs from left of taskbar when dock == Custom
    int widthDip = 360;       // Widget width in DIPs
    int offsetMs = 0;         // Global lyric timing offset in ms
    std::string preferredSource = "auto"; // "auto", "netease", "qq", "lrclib"
    std::string spotifySpDc;              // Optional sp_dc cookie for exact Spotify Web API sync
};

std::filesystem::path getAppDataDir();
std::filesystem::path getCacheDir();
std::filesystem::path getConfigPath();

AppConfig loadConfig();
bool saveConfig(const AppConfig& cfg);

bool isStartWithWindowsEnabled();
bool setStartWithWindows(bool enabled);

} // namespace lyricbar::util
