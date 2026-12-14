#pragma once

#include "ui/renderer.hpp"
#include "util/config.hpp"

#include <windows.h>

#include <functional>

namespace lyricbar::ui {

struct WindowCallbacks {
    std::function<void()> onTimer;
    std::function<void()> onTaskbarRecreated;
    std::function<void()> onCoverClick;
    std::function<void()> onDoubleClick;
    std::function<void(int deltaMs)> onWheelOffset;
    std::function<void(int newCustomOffsetXDip)> onDragMoved;
    std::function<void(POINT screenPt)> onContextMenu;
    std::function<void(UINT commandId)> onMenuCommand;
    std::function<void(LPARAM lParam)> onTrayCallback;
};

class TaskbarWindow {
public:
    static constexpr UINT kTrayCallbackMsg = WM_APP + 42;

    TaskbarWindow();
    ~TaskbarWindow();

    TaskbarWindow(const TaskbarWindow&) = delete;
    TaskbarWindow& operator=(const TaskbarWindow&) = delete;

    bool create(HINSTANCE hInstance, WindowCallbacks callbacks);
    void destroy();

    HWND hwnd() const { return hwnd_; }
    float dpi() const { return dpi_; }
    bool isDarkTaskbar() const { return darkTaskbar_; }
    bool isHovered() const { return hovered_; }
    bool isCoverHovered() const { return coverHovered_; }

    // Synchronizes window rect, DPI, theme, and visibility with the Windows taskbar
    void syncWithTaskbar(const util::AppConfig& cfg, bool forceHide = false);

    // Zero-copy presentation: acquires DIB buffer pointer and commits via UpdateLayeredWindow
    uint8_t* acquireBackBuffer(int widthPx, int heightPx, size_t& outByteSize);
    void commitBackBuffer();

    // Legacy upload helper
    void present(const uint8_t* pixels, int widthPx, int heightPx);

    // Query current pixel dimensions
    int widthPx() const { return widthPx_; }
    int heightPx() const { return heightPx_; }

private:
    static LRESULT CALLBACK wndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT wndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void ensureDib(int widthPx, int heightPx);
    void releaseDib();
    static bool queryDarkTaskbarTheme();
    static bool isFullscreenAppActive(HWND taskbarHwnd);

    HWND hwnd_ = nullptr;
    HWND attachedTaskbar_ = nullptr;
    bool embeddedAsChild_ = false;
    UINT taskbarCreatedMsg_ = 0;
    WindowCallbacks callbacks_;

    HDC memDc_ = nullptr;
    HBITMAP dibBitmap_ = nullptr;
    HGDIOBJ oldBitmap_ = nullptr;
    void* dibBits_ = nullptr;
    int dibW_ = 0;
    int dibH_ = 0;

    int xPx_ = 0;
    int yPx_ = 0;
    int widthPx_ = 360;
    int heightPx_ = 48;
    float dpi_ = 96.0f;
    bool darkTaskbar_ = true;
    bool visible_ = true;

    bool hovered_ = false;
    bool coverHovered_ = false;
    bool trackingMouse_ = false;
    bool showAlbumCoverCached_ = true;
    bool dragUnlockedCached_ = false;

    bool dragging_ = false;
    int dragStartMouseX_ = 0;
    int dragStartWinX_ = 0;
    int taskbarLeftPx_ = 0;
    int taskbarRightPx_ = 1920;
};

} // namespace lyricbar::ui
