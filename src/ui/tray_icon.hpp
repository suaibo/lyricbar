#pragma once

#include "util/config.hpp"

#include <windows.h>

#include <string>

namespace lyricbar::ui {

enum MenuCommandId : UINT {
    IDM_PLAY_PAUSE = 1001,
    IDM_NEXT_TRACK = 1002,
    IDM_PREV_TRACK = 1003,
    IDM_TOGGLE_TRANSLATION = 1010,
    IDM_TOGGLE_KARAOKE = 1011,
    IDM_TOGGLE_COVER = 1012,
    IDM_TOGGLE_HIDE_IDLE = 1013,
    IDM_TOGGLE_DRAG = 1014,
    IDM_TOGGLE_PREFER_SPOTIFY = 1015,
    IDM_SPOTIFY_PASTE_SPDC = 1016,
    IDM_SPOTIFY_CLEAR_SPDC = 1017,
    IDM_DOCK_LEFT = 1020,
    IDM_DOCK_RIGHT = 1021,
    IDM_WIDTH_COMPACT = 1025,
    IDM_WIDTH_MEDIUM = 1026,
    IDM_WIDTH_WIDE = 1027,
    IDM_OFFSET_MINUS = 1030,
    IDM_OFFSET_PLUS = 1031,
    IDM_OFFSET_RESET = 1032,
    IDM_SOURCE_AUTO = 1040,
    IDM_SOURCE_NETEASE = 1041,
    IDM_SOURCE_QQ = 1042,
    IDM_SOURCE_LRCLIB = 1043,
    IDM_REFETCH_LYRICS = 1044,
    IDM_TOGGLE_DEMO = 1050,
    IDM_TOGGLE_AUTOSTART = 1051,
    IDM_EXIT = 1099
};

class TrayIcon {
public:
    TrayIcon();
    ~TrayIcon();

    bool create(HWND ownerHwnd, UINT callbackMsg);
    void destroy();
    void setTooltip(const std::wstring& tip);

    void showContextMenu(
        HWND ownerHwnd,
        POINT screenPt,
        const util::AppConfig& cfg,
        const std::wstring& trackHeader,
        bool isPlaying,
        bool autoStartEnabled);

private:
    static HICON createAppIcon();

    HWND ownerHwnd_ = nullptr;
    HICON hIcon_ = nullptr;
    bool added_ = false;
};

} // namespace lyricbar::ui
