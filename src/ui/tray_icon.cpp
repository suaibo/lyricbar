#include "ui/tray_icon.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace lyricbar::ui {

TrayIcon::TrayIcon() = default;

TrayIcon::~TrayIcon() {
    destroy();
}

HICON TrayIcon::createAppIcon() {
    constexpr int S = 32;
    std::vector<uint32_t> pixels(S * S, 0);

    // Crisp rounded badge with soft emerald-teal gradient and three white lyric wave bars
    for (int y = 0; y < S; ++y) {
        for (int x = 0; x < S; ++x) {
            float fx = (x + 0.5f) / S;
            float fy = (y + 0.5f) / S;
            // Rounded square SDF
            float cx = std::abs(fx - 0.5f) - 0.34f;
            float cy = std::abs(fy - 0.5f) - 0.34f;
            float dist = std::hypot(std::max(cx, 0.0f), std::max(cy, 0.0f)) - 0.14f;
            float alpha = std::clamp(0.5f - dist * S, 0.0f, 1.0f);
            if (alpha <= 0.01f) continue;

            // Gradient from warm emerald (#18B86A) to sky teal (#1E88E5)
            float t = std::clamp(fx * 0.6f + fy * 0.4f, 0.0f, 1.0f);
            float r = (24.0f * (1.0f - t) + 30.0f * t) / 255.0f;
            float g = (184.0f * (1.0f - t) + 136.0f * t) / 255.0f;
            float b = (106.0f * (1.0f - t) + 229.0f * t) / 255.0f;

            // Three vertical equalizer / lyric bars in pure white
            bool inBar =
                (x >= 8 && x <= 11 && y >= 13 && y <= 23) ||
                (x >= 14 && x <= 17 && y >= 8 && y <= 23) ||
                (x >= 20 && x <= 23 && y >= 11 && y <= 23);
            if (inBar) {
                r = 1.0f;
                g = 1.0f;
                b = 1.0f;
            }

            uint8_t a8 = static_cast<uint8_t>(alpha * 255.0f);
            uint8_t r8 = static_cast<uint8_t>(r * 255.0f);
            uint8_t g8 = static_cast<uint8_t>(g * 255.0f);
            uint8_t b8 = static_cast<uint8_t>(b * 255.0f);
            pixels[static_cast<size_t>(y * S + x)] =
                (static_cast<uint32_t>(a8) << 24) |
                (static_cast<uint32_t>(r8) << 16) |
                (static_cast<uint32_t>(g8) << 8) |
                static_cast<uint32_t>(b8);
        }
    }

    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = S;
    bi.bV5Height = -S;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC hdc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP hColor = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    if (hColor && bits) {
        std::memcpy(bits, pixels.data(), pixels.size() * sizeof(uint32_t));
    }
    HBITMAP hMask = CreateBitmap(S, S, 1, 1, nullptr);
    ReleaseDC(nullptr, hdc);

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HICON icon = CreateIconIndirect(&ii);

    if (hColor) DeleteObject(hColor);
    if (hMask) DeleteObject(hMask);
    return icon;
}

bool TrayIcon::create(HWND ownerHwnd, UINT callbackMsg) {
    ownerHwnd_ = ownerHwnd;
    hIcon_ = createAppIcon();

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = ownerHwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = callbackMsg;
    nid.hIcon = hIcon_;
    wcsncpy_s(nid.szTip, L"LyricBar - 任务栏歌词", _TRUNCATE);

    added_ = (Shell_NotifyIconW(NIM_ADD, &nid) == TRUE);
    return added_;
}

void TrayIcon::destroy() {
    if (added_ && ownerHwnd_) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = ownerHwnd_;
        nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        added_ = false;
    }
    if (hIcon_) {
        DestroyIcon(hIcon_);
        hIcon_ = nullptr;
    }
}

void TrayIcon::setTooltip(const std::wstring& tip) {
    if (!added_ || !ownerHwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = ownerHwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_TIP;
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayIcon::showContextMenu(
    HWND ownerHwnd,
    POINT screenPt,
    const util::AppConfig& cfg,
    const std::wstring& trackHeader,
    bool isPlaying,
    bool autoStartEnabled) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    std::wstring header = trackHeader.empty() ? L"LyricBar · 等待播放" : trackHeader;
    AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, header.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING, IDM_PLAY_PAUSE, isPlaying ? L"暂停 (Pause)" : L"播放 (Play)");
    AppendMenuW(menu, MF_STRING, IDM_PREV_TRACK, L"上一曲 (Previous)");
    AppendMenuW(menu, MF_STRING, IDM_NEXT_TRACK, L"下一曲 (Next)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (cfg.showTranslation ? MF_CHECKED : 0), IDM_TOGGLE_TRANSLATION, L"显示翻译 (Translation)");
    AppendMenuW(menu, MF_STRING | (cfg.wordByWordKaraoke ? MF_CHECKED : 0), IDM_TOGGLE_KARAOKE, L"逐字高亮 (Karaoke Sweep)");
    AppendMenuW(menu, MF_STRING | (cfg.showAlbumCover ? MF_CHECKED : 0), IDM_TOGGLE_COVER, L"显示专辑封面 (Album Cover)");
    AppendMenuW(menu, MF_STRING | (cfg.hideWhenIdle ? MF_CHECKED : 0), IDM_TOGGLE_HIDE_IDLE, L"无播放时隐藏 (Hide When Idle)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Spotify auto-connect submenu
    HMENU spMenu = CreatePopupMenu();
    AppendMenuW(spMenu, MF_STRING | (cfg.preferSpotify ? MF_CHECKED : 0), IDM_TOGGLE_PREFER_SPOTIFY, L"Spotify 优先自动连接 (Auto-Connect)");
    AppendMenuW(spMenu, MF_SEPARATOR, 0, nullptr);
    std::wstring spStatus = cfg.spotifySpDc.empty()
        ? L"当前模式：免登录自动连接 (SMTC + 本地时钟)"
        : L"当前模式：Spotify Web API 精准同步 (已配置 sp_dc)";
    AppendMenuW(spMenu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, spStatus.c_str());
    AppendMenuW(spMenu, MF_STRING, IDM_SPOTIFY_PASTE_SPDC, L"从剪贴板导入 sp_dc (可选精准同步)");
    if (!cfg.spotifySpDc.empty()) {
        AppendMenuW(spMenu, MF_STRING, IDM_SPOTIFY_CLEAR_SPDC, L"清除已保存的 sp_dc");
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(spMenu), L"Spotify 连接 (Auto-Connect)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Position & width submenu
    HMENU posMenu = CreatePopupMenu();
    AppendMenuW(posMenu, MF_STRING | (cfg.dock == util::HorizontalDock::Left ? MF_CHECKED : 0), IDM_DOCK_LEFT, L"停靠任务栏左侧");
    AppendMenuW(posMenu, MF_STRING | (cfg.dock == util::HorizontalDock::Right ? MF_CHECKED : 0), IDM_DOCK_RIGHT, L"停靠托盘左侧");
    AppendMenuW(posMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(posMenu, MF_STRING | (cfg.unlockDrag ? MF_CHECKED : 0), IDM_TOGGLE_DRAG, L"解锁自由拖动 (或按住 Alt 拖动)");
    AppendMenuW(posMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(posMenu, MF_STRING | (cfg.widthDip <= 300 ? MF_CHECKED : 0), IDM_WIDTH_COMPACT, L"宽度：紧凑 (280px)");
    AppendMenuW(posMenu, MF_STRING | (cfg.widthDip > 300 && cfg.widthDip < 420 ? MF_CHECKED : 0), IDM_WIDTH_MEDIUM, L"宽度：标准 (360px)");
    AppendMenuW(posMenu, MF_STRING | (cfg.widthDip >= 420 ? MF_CHECKED : 0), IDM_WIDTH_WIDE, L"宽度：宽屏 (460px)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(posMenu), L"位置与尺寸 (Layout)");

    // Offset submenu
    HMENU offMenu = CreatePopupMenu();
    std::wstring offLabel = L"当前偏移：" + std::to_wstring(cfg.offsetMs) + L" ms";
    AppendMenuW(offMenu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, offLabel.c_str());
    AppendMenuW(offMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(offMenu, MF_STRING, IDM_OFFSET_MINUS, L"歌词提前 -200 ms");
    AppendMenuW(offMenu, MF_STRING, IDM_OFFSET_PLUS, L"歌词延后 +200 ms");
    AppendMenuW(offMenu, MF_STRING, IDM_OFFSET_RESET, L"重置偏移 (0 ms)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(offMenu), L"歌词时间微调 (Offset)");

    // Source submenu
    HMENU srcMenu = CreatePopupMenu();
    AppendMenuW(srcMenu, MF_STRING | (cfg.preferredSource == "auto" ? MF_CHECKED : 0), IDM_SOURCE_AUTO, L"自动优选 (NetEase → QQ → LRCLIB)");
    AppendMenuW(srcMenu, MF_STRING | (cfg.preferredSource == "netease" ? MF_CHECKED : 0), IDM_SOURCE_NETEASE, L"网易云音乐 (支持逐字 YRC)");
    AppendMenuW(srcMenu, MF_STRING | (cfg.preferredSource == "qq" ? MF_CHECKED : 0), IDM_SOURCE_QQ, L"QQ 音乐");
    AppendMenuW(srcMenu, MF_STRING | (cfg.preferredSource == "lrclib" ? MF_CHECKED : 0), IDM_SOURCE_LRCLIB, L"LRCLIB");
    AppendMenuW(srcMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(srcMenu, MF_STRING, IDM_REFETCH_LYRICS, L"重新获取当前歌词");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(srcMenu), L"歌词来源 (Source)");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (cfg.demoMode ? MF_CHECKED : 0), IDM_TOGGLE_DEMO, L"演示预览模式 (Demo Preview)");
    AppendMenuW(menu, MF_STRING | (autoStartEnabled ? MF_CHECKED : 0), IDM_TOGGLE_AUTOSTART, L"开机自启动 (Start with Windows)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出 LyricBar");

    SetForegroundWindow(ownerHwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, screenPt.x, screenPt.y, 0, ownerHwnd, nullptr);
    PostMessageW(ownerHwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

} // namespace lyricbar::ui
