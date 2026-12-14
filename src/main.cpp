#include "app.hpp"

#include <windows.h>
#include <shellapi.h>

#include <string>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    // Enable Per-Monitor V2 DPI awareness if not already set by manifest
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn) {
            fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool demoMode = false;
    bool lightPreview = false;
    std::wstring previewPath;

    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            if (arg == L"--demo") {
                demoMode = true;
            } else if (arg == L"--light") {
                lightPreview = true;
            } else if (arg == L"--render-preview" && i + 1 < argc) {
                previewPath = argv[++i];
            }
        }
        LocalFree(argv);
    }

    if (!previewPath.empty()) {
        return lyricbar::App::renderPreviewSnapshot(previewPath, !lightPreview);
    }

    HANDLE singleInstanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\LyricBar_SingleInstance_Mutex");
    if (singleInstanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(singleInstanceMutex);
        return 0;
    }

    lyricbar::App app;
    int code = app.run(hInstance, demoMode);

    if (singleInstanceMutex) {
        ReleaseMutex(singleInstanceMutex);
        CloseHandle(singleInstanceMutex);
    }
    return code;
}
