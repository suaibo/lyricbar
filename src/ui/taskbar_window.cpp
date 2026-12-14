#include "ui/taskbar_window.hpp"

#include <windowsx.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>

namespace lyricbar::ui {

namespace {

constexpr wchar_t kWindowClassName[] = L"LyricBarTaskbarHostWnd";

float getWindowDpiSafe(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn && hwnd) {
            UINT d = fn(hwnd);
            if (d >= 72) return static_cast<float>(d);
        }
    }
    HDC hdc = GetDC(nullptr);
    int dpi = GetDeviceCaps(hdc, LOGPIXELSX);
    ReleaseDC(nullptr, hdc);
    return dpi > 0 ? static_cast<float>(dpi) : 96.0f;
}

} // namespace

TaskbarWindow::TaskbarWindow() = default;

TaskbarWindow::~TaskbarWindow() {
    destroy();
}

bool TaskbarWindow::create(HINSTANCE hInstance, WindowCallbacks callbacks) {
    callbacks_ = std::move(callbacks);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = &TaskbarWindow::wndProcStatic;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClassName;
    RegisterClassExW(&wc);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST;
    hwnd_ = CreateWindowExW(
        exStyle,
        kWindowClassName,
        L"LyricBar",
        WS_POPUP,
        0, 0, 360, 48,
        nullptr,
        nullptr,
        hInstance,
        this);

    if (!hwnd_) return false;
    dpi_ = getWindowDpiSafe(hwnd_);
    darkTaskbar_ = queryDarkTaskbarTheme();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    return true;
}

void TaskbarWindow::destroy() {
    releaseDib();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void TaskbarWindow::ensureDib(int widthPx, int heightPx) {
    if (widthPx <= 0 || heightPx <= 0) return;
    if (dibBitmap_ && dibW_ == widthPx && dibH_ == heightPx) return;
    releaseDib();

    HDC screenDc = GetDC(nullptr);
    memDc_ = CreateCompatibleDC(screenDc);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = widthPx;
    bmi.bmiHeader.biHeight = -heightPx; // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    dibBitmap_ = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
    if (dibBitmap_) {
        oldBitmap_ = SelectObject(memDc_, dibBitmap_);
        dibW_ = widthPx;
        dibH_ = heightPx;
    }
    ReleaseDC(nullptr, screenDc);
}

void TaskbarWindow::releaseDib() {
    if (memDc_ && oldBitmap_) {
        SelectObject(memDc_, oldBitmap_);
        oldBitmap_ = nullptr;
    }
    if (dibBitmap_) {
        DeleteObject(dibBitmap_);
        dibBitmap_ = nullptr;
    }
    if (memDc_) {
        DeleteDC(memDc_);
        memDc_ = nullptr;
    }
    dibBits_ = nullptr;
    dibW_ = 0;
    dibH_ = 0;
}

bool TaskbarWindow::queryDarkTaskbarTheme() {
    HKEY key = nullptr;
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0,
            KEY_READ,
            &key) == ERROR_SUCCESS) {
        if (RegQueryValueExW(key, L"SystemUsesLightTheme", nullptr, nullptr, reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS) {
            RegCloseKey(key);
            return value == 0;
        }
        RegCloseKey(key);
    }
    return true;
}

bool TaskbarWindow::isFullscreenAppActive(HWND taskbarHwnd) {
    HWND fg = GetForegroundWindow();
    if (!fg || fg == taskbarHwnd) return false;
    wchar_t cls[64]{};
    GetClassNameW(fg, cls, 64);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Shell_TrayWnd") == 0) {
        return false;
    }
    HMONITOR mon = MonitorFromWindow(taskbarHwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;

    RECT fgRect{};
    if (!GetWindowRect(fg, &fgRect)) return false;

    return fgRect.left <= mi.rcMonitor.left &&
           fgRect.top <= mi.rcMonitor.top &&
           fgRect.right >= mi.rcMonitor.right &&
           fgRect.bottom >= mi.rcMonitor.bottom;
}

void TaskbarWindow::syncWithTaskbar(const util::AppConfig& cfg, bool forceHide) {
    if (!hwnd_) return;

    showAlbumCoverCached_ = cfg.showAlbumCover;
    dragUnlockedCached_ = cfg.unlockDrag;
    darkTaskbar_ = queryDarkTaskbarTheme();

    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!taskbar || forceHide || !IsWindowVisible(taskbar) || isFullscreenAppActive(taskbar)) {
        if (visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
        return;
    }

    RECT tbRect{};
    if (!GetWindowRect(taskbar, &tbRect)) return;
    int tbWidth = tbRect.right - tbRect.left;
    int tbHeight = tbRect.bottom - tbRect.top;
    if (tbWidth <= 0 || tbHeight <= 0) return;

    taskbarLeftPx_ = tbRect.left;
    taskbarRightPx_ = tbRect.right;

    dpi_ = getWindowDpiSafe(taskbar);
    float scale = dpi_ / 96.0f;

    int targetH = tbHeight;
    int targetW = std::clamp(static_cast<int>(cfg.widthDip * scale), static_cast<int>(200 * scale), tbWidth / 2);

    int targetX = tbRect.left + static_cast<int>(10 * scale);
    int targetY = tbRect.top;

    if (!dragging_) {
        if (cfg.dock == util::HorizontalDock::Right) {
            HWND trayNotify = FindWindowExW(taskbar, nullptr, L"TrayNotifyWnd", nullptr);
            RECT trayRect{};
            if (trayNotify && GetWindowRect(trayNotify, &trayRect)) {
                targetX = trayRect.left - targetW - static_cast<int>(8 * scale);
            } else {
                targetX = tbRect.right - targetW - static_cast<int>(180 * scale);
            }
        } else if (cfg.dock == util::HorizontalDock::Custom) {
            targetX = tbRect.left + static_cast<int>(cfg.customOffsetX * scale);
        } else {
            // Left dock: sits gracefully on the left side of the Windows 11 centered taskbar
            targetX = tbRect.left + static_cast<int>(10 * scale);
        }
        int minX = static_cast<int>(tbRect.left);
        int maxX = std::max(minX, static_cast<int>(tbRect.right) - targetW);
        targetX = std::clamp(targetX, minX, maxX);
        xPx_ = targetX;
    }

    yPx_ = targetY;
    widthPx_ = targetW;
    heightPx_ = targetH;

    if (!visible_) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        visible_ = true;
    }

    // Keep above taskbar without stealing focus
    SetWindowPos(
        hwnd_,
        HWND_TOPMOST,
        xPx_,
        yPx_,
        widthPx_,
        heightPx_,
        SWP_NOACTIVATE | SWP_NOSENDCHANGING);
}

uint8_t* TaskbarWindow::acquireBackBuffer(int widthPx, int heightPx, size_t& outByteSize) {
    outByteSize = 0;
    if (!hwnd_ || !visible_ || widthPx <= 0 || heightPx <= 0) return nullptr;
    ensureDib(widthPx, heightPx);
    if (!dibBits_ || !memDc_) return nullptr;
    outByteSize = static_cast<size_t>(widthPx) * static_cast<size_t>(heightPx) * 4;
    return static_cast<uint8_t*>(dibBits_);
}

void TaskbarWindow::commitBackBuffer() {
    if (!hwnd_ || !visible_ || !memDc_ || dibW_ <= 0 || dibH_ <= 0) return;

    POINT ptDst{xPx_, yPx_};
    SIZE sizeWnd{dibW_, dibH_};
    POINT ptSrc{0, 0};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(hwnd_, nullptr, &ptDst, &sizeWnd, memDc_, &ptSrc, 0, &blend, ULW_ALPHA);
}

void TaskbarWindow::present(const uint8_t* pixels, int widthPx, int heightPx) {
    size_t bytes = 0;
    uint8_t* dst = acquireBackBuffer(widthPx, heightPx, bytes);
    if (!dst || !pixels) return;
    std::memcpy(dst, pixels, bytes);
    commitBackBuffer();
}

LRESULT CALLBACK TaskbarWindow::wndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TaskbarWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<TaskbarWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<TaskbarWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->wndProc(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TaskbarWindow::wndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_MOUSEMOVE: {
            if (!trackingMouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd_;
                TrackMouseEvent(&tme);
                trackingMouse_ = true;
            }
            hovered_ = true;

            float scale = dpi_ / 96.0f;
            float xDip = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
            float yDip = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
            float hDip = static_cast<float>(heightPx_) / scale;
            float coverSz = std::clamp(hDip - 14.0f, 24.0f, 34.0f);
            float coverY = (hDip - coverSz) * 0.5f;
            coverHovered_ = showAlbumCoverCached_ &&
                            xDip >= 7.0f && xDip <= 7.0f + coverSz &&
                            yDip >= coverY && yDip <= coverY + coverSz;

            if (dragging_) {
                POINT pt{};
                GetCursorPos(&pt);
                int newX = dragStartWinX_ + (pt.x - dragStartMouseX_);
                newX = std::clamp(newX, taskbarLeftPx_, std::max(taskbarLeftPx_, taskbarRightPx_ - widthPx_));
                xPx_ = newX;
                SetWindowPos(hwnd_, HWND_TOPMOST, xPx_, yPx_, widthPx_, heightPx_, SWP_NOACTIVATE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            hovered_ = false;
            coverHovered_ = false;
            return 0;

        case WM_LBUTTONDOWN: {
            bool altHeld = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (dragUnlockedCached_ || altHeld) {
                dragging_ = true;
                POINT pt{};
                GetCursorPos(&pt);
                dragStartMouseX_ = pt.x;
                dragStartWinX_ = xPx_;
                SetCapture(hwnd_);
                return 0;
            }
            if (coverHovered_ && callbacks_.onCoverClick) {
                callbacks_.onCoverClick();
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (dragging_) {
                dragging_ = false;
                ReleaseCapture();
                float scale = dpi_ / 96.0f;
                int offsetDip = static_cast<int>((xPx_ - taskbarLeftPx_) / scale);
                if (callbacks_.onDragMoved) {
                    callbacks_.onDragMoved(offsetDip);
                }
            }
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            if (!coverHovered_ && callbacks_.onDoubleClick) {
                callbacks_.onDoubleClick();
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta != 0 && callbacks_.onWheelOffset) {
                callbacks_.onWheelOffset(delta > 0 ? 100 : -100);
            }
            return 0;
        }

        case WM_RBUTTONUP: {
            POINT pt{};
            GetCursorPos(&pt);
            if (callbacks_.onContextMenu) {
                callbacks_.onContextMenu(pt);
            }
            return 0;
        }

        case WM_COMMAND: {
            UINT cmdId = LOWORD(wParam);
            if (callbacks_.onMenuCommand) {
                callbacks_.onMenuCommand(cmdId);
            }
            return 0;
        }

        case kTrayCallbackMsg: {
            if (callbacks_.onTrayCallback) {
                callbacks_.onTrayCallback(lParam);
            }
            return 0;
        }

        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace lyricbar::ui
