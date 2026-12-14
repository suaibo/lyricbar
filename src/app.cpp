#include "app.hpp"

#include <objbase.h>

#include "lyrics/parser.hpp"
#include "providers/lyrics_fetcher.hpp"
#include "util/text.hpp"

#include <algorithm>
#include <cmath>

namespace lyricbar {

namespace {

double monotonicSeconds() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) / static_cast<double>(freq.QuadPart);
}

} // namespace

App::App() = default;

App::~App() {
    stopMediaThread();
}

int App::run(HINSTANCE hInstance, bool startInDemoMode) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    config_ = util::loadConfig();
    if (startInDemoMode) {
        config_.demoMode = true;
    }
    demoLyrics_ = lyrics::createDemoDocument();
    demoStartSec_ = monotonicSeconds();

    if (!renderer_.initialize()) {
        CoUninitialize();
        return 1;
    }

    ui::WindowCallbacks cbs;
    cbs.onCoverClick = [this]() {
        if (!config_.demoMode) {
            pendingMediaAction_.store(1);
        }
    };
    cbs.onDoubleClick = [this]() {
        if (!config_.demoMode) {
            pendingMediaAction_.store(2);
        }
    };
    cbs.onWheelOffset = [this](int deltaMs) {
        adjustOffset(deltaMs);
    };
    cbs.onDragMoved = [this](int newOffsetDip) {
        config_.dock = util::HorizontalDock::Custom;
        config_.customOffsetX = newOffsetDip;
        util::saveConfig(config_);
    };
    cbs.onContextMenu = [this](POINT pt) {
        std::wstring header;
        bool playing = false;
        if (config_.demoMode) {
            header = L"Demo Preview · LyricBar";
            playing = true;
        } else {
            std::lock_guard<std::mutex> lk(stateMutex_);
            if (latestMedia_.hasSession && !latestMedia_.title.empty()) {
                header = util::utf8ToWide(latestMedia_.title);
                if (!latestMedia_.artist.empty()) {
                    header += L" - " + util::utf8ToWide(latestMedia_.artist);
                }
                playing = (latestMedia_.status == media::PlaybackStatus::Playing);
            }
        }
        tray_.showContextMenu(
            window_.hwnd(),
            pt,
            config_,
            header,
            playing,
            util::isStartWithWindowsEnabled());
    };
    cbs.onMenuCommand = [this](UINT cmdId) {
        handleMenuCommand(cmdId);
    };
    cbs.onTrayCallback = [this](LPARAM lParam) {
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            POINT pt{};
            GetCursorPos(&pt);
            std::wstring header;
            bool playing = false;
            if (config_.demoMode) {
                header = L"Demo Preview · LyricBar";
                playing = true;
            } else {
                std::lock_guard<std::mutex> lk(stateMutex_);
                if (latestMedia_.hasSession && !latestMedia_.title.empty()) {
                    header = util::utf8ToWide(latestMedia_.title);
                    playing = (latestMedia_.status == media::PlaybackStatus::Playing);
                }
            }
            tray_.showContextMenu(
                window_.hwnd(),
                pt,
                config_,
                header,
                playing,
                util::isStartWithWindowsEnabled());
        } else if (lParam == WM_LBUTTONDBLCLK) {
            config_.demoMode = !config_.demoMode;
            demoStartSec_ = monotonicSeconds();
        }
    };

    if (!window_.create(hInstance, std::move(cbs))) {
        renderer_.shutdown();
        CoUninitialize();
        return 1;
    }

    tray_.create(window_.hwnd(), ui::TaskbarWindow::kTrayCallbackMsg);
    window_.syncWithTaskbar(config_);

    running_.store(true);
    startMediaThread();

    // 60fps animation timer
    SetTimer(window_.hwnd(), 1, 16, nullptr);
    lastFrameSec_ = monotonicSeconds();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_TIMER && msg.wParam == 1) {
            onFrameTick();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(window_.hwnd(), 1);
    stopMediaThread();
    tray_.destroy();
    window_.destroy();
    renderer_.shutdown();
    CoUninitialize();
    return 0;
}

void App::startMediaThread() {
    mediaThread_ = std::thread([this]() { mediaThreadLoop(); });
}

void App::stopMediaThread() {
    running_.store(false);
    if (mediaThread_.joinable()) {
        mediaThread_.join();
    }
}

void App::mediaThreadLoop() {
    media::SmtcClient smtc;
    smtc.initialize();

    while (running_.load()) {
        int action = pendingMediaAction_.exchange(0);
        if (action == 1) smtc.togglePlayPause();
        else if (action == 2) smtc.skipNext();
        else if (action == 3) smtc.skipPrevious();

        media::MediaSnapshot snap = smtc.poll(false);
        double nowSec = monotonicSeconds();

        bool trackChanged = false;
        {
            std::lock_guard<std::mutex> lk(stateMutex_);
            std::string newKey = snap.hasSession ? (snap.title + "|" + snap.artist) : "";
            if (newKey != activeTrackKey_) {
                activeTrackKey_ = newKey;
                currentLyrics_ = {};
                trackChanged = snap.hasSession && !snap.title.empty();
                if (!snap.thumbnailUpdated) {
                    clearPendingCover_ = true;
                }
            }
            if (snap.thumbnailUpdated && !snap.thumbnailBytes.empty()) {
                pendingCoverBytes_ = snap.thumbnailBytes;
                hasPendingCover_ = true;
                clearPendingCover_ = false;
            }
            latestMedia_ = snap;
            latestMediaTimestampSec_ = nowSec;
        }

        if (trackChanged) {
            triggerLyricFetch(snap, false);
        }

        // Sleep ~120ms in short slices so shutdown & playback commands respond instantly
        for (int i = 0; i < 6 && running_.load() && pendingMediaAction_.load() == 0; ++i) {
            Sleep(20);
        }
    }

    smtc.shutdown();
}

void App::triggerLyricFetch(const media::MediaSnapshot& snap, bool bypassCache) {
    uint64_t gen = 0;
    std::string preferred;
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        gen = ++fetchGeneration_;
        preferred = config_.preferredSource;
    }

    providers::TrackQuery q;
    q.title = snap.title;
    q.artist = snap.artist;
    q.album = snap.album;
    q.durationMs = snap.durationMs;
    bool needFallbackCover = snap.thumbnailBytes.empty();

    std::thread([this, q, preferred, bypassCache, gen, needFallbackCover]() {
        auto result = providers::LyricsFetcher::fetch(q, preferred, bypassCache);
        if (!result) return;

        std::vector<uint8_t> coverBytes;
        if (needFallbackCover && !result->fallbackCoverUrl.empty()) {
            std::string raw = providers::LyricsFetcher::downloadImageBytes(result->fallbackCoverUrl);
            if (!raw.empty()) {
                coverBytes.assign(raw.begin(), raw.end());
            }
        }

        std::lock_guard<std::mutex> lk(stateMutex_);
        if (gen != fetchGeneration_) return; // Track changed while fetching
        currentLyrics_ = std::move(result->document);
        if (!coverBytes.empty() && !hasPendingCover_) {
            pendingCoverBytes_ = std::move(coverBytes);
            hasPendingCover_ = true;
            clearPendingCover_ = false;
        }
    }).detach();
}

void App::adjustOffset(int deltaMs) {
    config_.offsetMs = std::clamp(config_.offsetMs + deltaMs, -10000, 10000);
    util::saveConfig(config_);
    toastText_ = (config_.offsetMs >= 0 ? L"+" : L"") + std::to_wstring(config_.offsetMs) + L"ms";
    toastExpireSec_ = monotonicSeconds() + 1.4;
}

void App::handleMenuCommand(UINT cmdId) {
    switch (cmdId) {
        case ui::IDM_PLAY_PAUSE:
            pendingMediaAction_.store(1);
            break;
        case ui::IDM_NEXT_TRACK:
            pendingMediaAction_.store(2);
            break;
        case ui::IDM_PREV_TRACK:
            pendingMediaAction_.store(3);
            break;
        case ui::IDM_TOGGLE_TRANSLATION:
            config_.showTranslation = !config_.showTranslation;
            util::saveConfig(config_);
            break;
        case ui::IDM_TOGGLE_KARAOKE:
            config_.wordByWordKaraoke = !config_.wordByWordKaraoke;
            util::saveConfig(config_);
            break;
        case ui::IDM_TOGGLE_COVER:
            config_.showAlbumCover = !config_.showAlbumCover;
            util::saveConfig(config_);
            break;
        case ui::IDM_TOGGLE_HIDE_IDLE:
            config_.hideWhenIdle = !config_.hideWhenIdle;
            util::saveConfig(config_);
            break;
        case ui::IDM_TOGGLE_DRAG:
            config_.unlockDrag = !config_.unlockDrag;
            util::saveConfig(config_);
            break;
        case ui::IDM_DOCK_LEFT:
            config_.dock = util::HorizontalDock::Left;
            util::saveConfig(config_);
            window_.syncWithTaskbar(config_);
            break;
        case ui::IDM_DOCK_RIGHT:
            config_.dock = util::HorizontalDock::Right;
            util::saveConfig(config_);
            window_.syncWithTaskbar(config_);
            break;
        case ui::IDM_WIDTH_COMPACT:
            config_.widthDip = 280;
            util::saveConfig(config_);
            window_.syncWithTaskbar(config_);
            break;
        case ui::IDM_WIDTH_MEDIUM:
            config_.widthDip = 360;
            util::saveConfig(config_);
            window_.syncWithTaskbar(config_);
            break;
        case ui::IDM_WIDTH_WIDE:
            config_.widthDip = 460;
            util::saveConfig(config_);
            window_.syncWithTaskbar(config_);
            break;
        case ui::IDM_OFFSET_MINUS:
            adjustOffset(-200);
            break;
        case ui::IDM_OFFSET_PLUS:
            adjustOffset(200);
            break;
        case ui::IDM_OFFSET_RESET:
            config_.offsetMs = 0;
            util::saveConfig(config_);
            toastText_ = L"0ms";
            toastExpireSec_ = monotonicSeconds() + 1.2;
            break;
        case ui::IDM_SOURCE_AUTO:
        case ui::IDM_SOURCE_NETEASE:
        case ui::IDM_SOURCE_QQ:
        case ui::IDM_SOURCE_LRCLIB: {
            if (cmdId == ui::IDM_SOURCE_AUTO) config_.preferredSource = "auto";
            else if (cmdId == ui::IDM_SOURCE_NETEASE) config_.preferredSource = "netease";
            else if (cmdId == ui::IDM_SOURCE_QQ) config_.preferredSource = "qq";
            else if (cmdId == ui::IDM_SOURCE_LRCLIB) config_.preferredSource = "lrclib";
            util::saveConfig(config_);
            media::MediaSnapshot snap;
            {
                std::lock_guard<std::mutex> lk(stateMutex_);
                snap = latestMedia_;
            }
            if (snap.hasSession && !snap.title.empty()) {
                triggerLyricFetch(snap, true);
            }
            break;
        }
        case ui::IDM_REFETCH_LYRICS: {
            media::MediaSnapshot snap;
            {
                std::lock_guard<std::mutex> lk(stateMutex_);
                snap = latestMedia_;
            }
            if (snap.hasSession && !snap.title.empty()) {
                triggerLyricFetch(snap, true);
            }
            break;
        }
        case ui::IDM_TOGGLE_DEMO:
            config_.demoMode = !config_.demoMode;
            demoStartSec_ = monotonicSeconds();
            lastLineIndex_ = -2;
            if (config_.demoMode) {
                renderer_.clearAlbumArt();
            }
            break;
        case ui::IDM_TOGGLE_AUTOSTART:
            util::setStartWithWindows(!util::isStartWithWindowsEnabled());
            break;
        case ui::IDM_EXIT:
            PostQuitMessage(0);
            break;
        default:
            break;
    }
}

void App::onFrameTick() {
    double nowSec = monotonicSeconds();
    float dt = static_cast<float>(std::clamp(nowSec - lastFrameSec_, 0.001, 0.1));
    lastFrameSec_ = nowSec;

    // Pull latest media & lyric state
    media::MediaSnapshot mediaSnap;
    double snapTime = nowSec;
    lyrics::LyricDocument docCopy;
    std::vector<uint8_t> newCover;
    bool applyNewCover = false;
    bool applyClearCover = false;

    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        mediaSnap = latestMedia_;
        snapTime = latestMediaTimestampSec_;
        docCopy = currentLyrics_;
        if (hasPendingCover_) {
            newCover = std::move(pendingCoverBytes_);
            hasPendingCover_ = false;
            applyNewCover = true;
        } else if (clearPendingCover_) {
            clearPendingCover_ = false;
            applyClearCover = true;
        }
    }

    if (!config_.demoMode) {
        if (applyNewCover) renderer_.setAlbumArtBytes(newCover);
        else if (applyClearCover) renderer_.clearAlbumArt();
    }

    bool shouldHide = config_.hideWhenIdle && !config_.demoMode && !mediaSnap.hasSession;

    // Periodically re-sync taskbar geometry, DPI, theme, and fullscreen state (~300ms)
    if (nowSec - lastTaskbarSyncSec_ > 0.30) {
        lastTaskbarSyncSec_ = nowSec;
        window_.syncWithTaskbar(config_, shouldHide);
    }

    if (shouldHide) return;

    renderer_.resize(window_.widthPx(), window_.heightPx(), window_.dpi());

    // Smooth hover fade
    float hoverTarget = window_.isHovered() ? 1.0f : 0.0f;
    hoverAlpha_ += (hoverTarget - hoverAlpha_) * std::min(1.0f, dt * 14.0f);

    ui::RenderState rs;
    rs.darkTheme = window_.isDarkTaskbar();
    rs.showAlbumCover = config_.showAlbumCover;
    rs.showTranslation = config_.showTranslation;
    rs.wordByWordKaraoke = config_.wordByWordKaraoke;
    rs.isHovered = window_.isHovered();
    rs.coverHovered = window_.isCoverHovered();
    rs.hoverAlpha = hoverAlpha_;
    rs.dragUnlocked = config_.unlockDrag;
    rs.timeSec = nowSec;

    if (nowSec < toastExpireSec_) {
        float rem = static_cast<float>(toastExpireSec_ - nowSec);
        rs.toastText = toastText_;
        rs.toastAlpha = std::clamp(rem / 0.35f, 0.0f, 1.0f);
    }

    if (config_.demoMode) {
        rs.hasMedia = true;
        rs.isPlaying = true;
        rs.trackTitle = L"Midnight Taskbar";
        rs.trackArtist = L"LyricBar Demo";
        int64_t demoPosMs = static_cast<int64_t>(std::fmod((nowSec - demoStartSec_) * 1000.0, 17400.0));
        rs.lyric = lyrics::evaluateAt(demoLyrics_, demoPosMs);
    } else {
        rs.hasMedia = mediaSnap.hasSession;
        rs.isPlaying = (mediaSnap.status == media::PlaybackStatus::Playing);
        rs.trackTitle = util::utf8ToWide(mediaSnap.title);
        rs.trackArtist = util::utf8ToWide(mediaSnap.artist);

        int64_t livePosMs = mediaSnap.positionMs;
        if (rs.isPlaying) {
            livePosMs += static_cast<int64_t>((nowSec - snapTime) * 1000.0);
        }
        livePosMs += config_.offsetMs;
        if (livePosMs < 0) livePosMs = 0;

        if (!docCopy.empty()) {
            rs.lyric = lyrics::evaluateAt(docCopy, livePosMs);
        }
    }

    // Track line transition for smooth vertical crossfade
    if (rs.lyric.lineIndex != lastLineIndex_) {
        if (lastLineIndex_ >= -1 && !rs.lyric.text.empty()) {
            lineChangeTimeSec_ = nowSec;
        }
        lastLineIndex_ = rs.lyric.lineIndex;
    }

    float transT = static_cast<float>((nowSec - lineChangeTimeSec_) / 0.22);
    rs.lineTransition = std::clamp(transT, 0.0f, 1.0f);
    rs.prevText = prevLineText_;
    rs.prevTranslation = prevLineTrans_;

    if (rs.lineTransition >= 0.99f && !rs.lyric.text.empty()) {
        prevLineText_ = rs.lyric.text;
        prevLineTrans_ = rs.lyric.translation;
    }

    if (renderer_.render(rs)) {
        window_.present(renderer_.pixels(), renderer_.pixelWidth(), renderer_.pixelHeight());
    }
}

int App::renderPreviewSnapshot(const std::wstring& outputPath, bool darkTheme) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ui::TaskbarRenderer renderer;
    if (!renderer.initialize()) {
        CoUninitialize();
        return 1;
    }
    // Render at crisp 200% DPI (192 DPI) -> 720x96 px (360x48 DIPs)
    renderer.resize(720, 96, 192.0f);

    auto doc = lyrics::createDemoDocument();
    ui::RenderState rs;
    rs.darkTheme = darkTheme;
    rs.showAlbumCover = true;
    rs.showTranslation = true;
    rs.wordByWordKaraoke = true;
    rs.isPlaying = true;
    rs.hasMedia = true;
    rs.lineTransition = 1.0f;
    // Snapshot right at "'cau|se I can"
    rs.lyric = lyrics::evaluateAt(doc, 2820);

    bool ok = renderer.render(rs) && renderer.saveToPng(outputPath, true, darkTheme);
    renderer.shutdown();
    CoUninitialize();
    return ok ? 0 : 1;
}

} // namespace lyricbar
