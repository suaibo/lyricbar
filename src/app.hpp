#pragma once

#include "lyrics/models.hpp"
#include "media/smtc_client.hpp"
#include "media/spotify_api.hpp"
#include "ui/renderer.hpp"
#include "ui/taskbar_window.hpp"
#include "ui/tray_icon.hpp"
#include "util/config.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lyricbar {

class App {
public:
    App();
    ~App();

    int run(HINSTANCE hInstance, bool startInDemoMode = false);

    // Renders a static high-DPI preview image for verification / documentation
    static int renderPreviewSnapshot(const std::wstring& outputPath, bool darkTheme);

private:
    void startMediaThread();
    void stopMediaThread();
    void mediaThreadLoop();

    void triggerLyricFetch(const media::MediaSnapshot& snap, const std::string& spotifyTrackId, bool bypassCache);
    void handleMenuCommand(UINT cmdId);
    void adjustOffset(int deltaMs);
    void setAdaptiveTimer(UINT intervalMs);
    void onFrameTick();

    util::AppConfig config_;
    ui::TaskbarWindow window_;
    ui::TaskbarRenderer renderer_;
    ui::TrayIcon tray_;

    std::atomic<bool> running_{false};
    std::atomic<int> pendingMediaAction_{0}; // 1=toggle, 2=next, 3=prev
    std::atomic<bool> preferSpotifyAtomic_{true};
    std::atomic<bool> spDcDirty_{false};
    std::thread mediaThread_;

    // Shared state protected by stateMutex_
    std::mutex stateMutex_;
    media::MediaSnapshot latestMedia_;
    double latestMediaTimestampSec_ = 0.0;
    std::string activeTrackKey_;
    std::string activeSpotifyTrackId_;
    std::string sharedSpDc_;
    bool spotifyApiActive_ = false;
    lyrics::LyricDocument currentLyrics_;
    lyrics::LyricDocument demoLyrics_;
    std::vector<uint8_t> pendingCoverBytes_;
    bool hasPendingCover_ = false;
    bool clearPendingCover_ = false;
    uint64_t fetchGeneration_ = 0;

    // UI animation & dirty-frame state (UI thread only)
    int lastLineIndex_ = -2;
    std::wstring prevLineText_;
    std::wstring prevLineTrans_;
    double lineChangeTimeSec_ = -10.0;
    float hoverAlpha_ = 0.0f;
    std::wstring toastText_;
    double toastExpireSec_ = 0.0;
    double demoStartSec_ = 0.0;
    double lastTaskbarSyncSec_ = -10.0;
    double lastFrameSec_ = 0.0;

    UINT currentTimerMs_ = 0;
    uint64_t lastFrameHash_ = 0;
    uint64_t visualRevision_ = 1;
};

} // namespace lyricbar
