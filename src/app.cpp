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

void trimProcessWorkingSet() {
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

std::string readClipboardUtf8(HWND hwnd) {
    if (!OpenClipboard(hwnd)) return {};
    std::string out;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* text = static_cast<const wchar_t*>(GlobalLock(hData));
        if (text) {
            out = util::wideToUtf8(text);
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return out;
}

uint64_t mixHash(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
}

uint64_t hashWString(uint64_t h, const std::wstring& s) {
    for (wchar_t c : s) {
        h = mixHash(h, static_cast<uint64_t>(c));
    }
    return h;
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
    preferSpotifyAtomic_.store(config_.preferSpotify);
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        sharedSpDc_ = config_.spotifySpDc;
    }
    spDcDirty_.store(!config_.spotifySpDc.empty());

    demoLyrics_ = lyrics::createDemoDocument();
    demoStartSec_ = monotonicSeconds();

    if (!renderer_.initialize()) {
        CoUninitialize();
        return 1;
    }

    auto buildTrackHeader = [this]() -> std::pair<std::wstring, bool> {
        if (config_.demoMode) {
            return {L"Demo Preview · LyricBar", true};
        }
        std::lock_guard<std::mutex> lk(stateMutex_);
        if (latestMedia_.hasSession && !latestMedia_.title.empty()) {
            std::wstring prefix;
            if (spotifyApiActive_) prefix = L"Spotify API · ";
            else if (latestMedia_.isSpotify) prefix = L"Spotify · ";
            std::wstring h = prefix + util::utf8ToWide(latestMedia_.title);
            if (!latestMedia_.artist.empty()) {
                h += L" - " + util::utf8ToWide(latestMedia_.artist);
            }
            return {h, latestMedia_.status == media::PlaybackStatus::Playing};
        }
        return {L"LyricBar · 等待 Spotify 播放", false};
    };

    ui::WindowCallbacks cbs;
    cbs.onTimer = [this]() {
        onFrameTick();
    };
    cbs.onTaskbarRecreated = [this]() {
        tray_.destroy();
        tray_.create(window_.hwnd(), ui::TaskbarWindow::kTrayCallbackMsg);
        window_.syncWithTaskbar(config_);
        ++visualRevision_;
    };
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
        ++visualRevision_;
    };
    cbs.onContextMenu = [this, buildTrackHeader](POINT pt) {
        auto [header, playing] = buildTrackHeader();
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
    cbs.onTrayCallback = [this, buildTrackHeader](LPARAM lParam) {
        if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            POINT pt{};
            GetCursorPos(&pt);
            auto [header, playing] = buildTrackHeader();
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
            ++visualRevision_;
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

    lastFrameSec_ = monotonicSeconds();
    setAdaptiveTimer(33);
    onFrameTick();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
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

void App::setAdaptiveTimer(UINT intervalMs) {
    if (currentTimerMs_ != intervalMs && window_.hwnd()) {
        currentTimerMs_ = intervalMs;
        SetTimer(window_.hwnd(), 1, intervalMs, nullptr);
    }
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

    media::SpotifyApiClient spotifyApi;
    double lastSpotifyPollSec = -10.0;
    int smtcMetaDivider = 0;

    while (running_.load()) {
        bool preferSpotify = preferSpotifyAtomic_.load();

        if (spDcDirty_.exchange(false)) {
            std::string newSpDc;
            {
                std::lock_guard<std::mutex> lk(stateMutex_);
                newSpDc = sharedSpDc_;
            }
            spotifyApi.setSpDc(newSpDc);
            lastSpotifyPollSec = -10.0;
        }

        int action = pendingMediaAction_.exchange(0);
        if (action == 1) smtc.togglePlayPause(preferSpotify);
        else if (action == 2) smtc.skipNext(preferSpotify);
        else if (action == 3) smtc.skipPrevious(preferSpotify);

        bool refreshMeta = (smtcMetaDivider == 0) || (action != 0);
        smtcMetaDivider = (smtcMetaDivider + 1) % 3;

        media::MediaSnapshot snap = smtc.poll(preferSpotify, refreshMeta, false);
        double nowSec = monotonicSeconds();
        std::string spotifyTrackId;
        bool usedSpotifyApi = false;

        // Optional Spotify Web API exact sync when sp_dc is configured
        if (spotifyApi.isConfigured()) {
            double pollGap = (snap.status == media::PlaybackStatus::Playing) ? 2.5 : 6.0;
            if (nowSec - lastSpotifyPollSec >= pollGap || action != 0) {
                lastSpotifyPollSec = nowSec;
                if (auto sp = spotifyApi.pollCurrentlyPlaying()) {
                    if (sp->active && !sp->title.empty()) {
                        usedSpotifyApi = true;
                        snap.hasSession = true;
                        snap.isSpotify = true;
                        snap.timelineReliable = true;
                        snap.sourceAppId = "Spotify Web API";
                        snap.title = sp->title;
                        snap.artist = sp->artist;
                        snap.album = sp->album;
                        snap.status = sp->isPlaying ? media::PlaybackStatus::Playing : media::PlaybackStatus::Paused;
                        snap.positionMs = sp->positionMs;
                        snap.durationMs = sp->durationMs;
                        spotifyTrackId = sp->trackId;
                    }
                }
            }
        }

        bool trackChanged = false;
        {
            std::lock_guard<std::mutex> lk(stateMutex_);
            spotifyApiActive_ = usedSpotifyApi || (spotifyApi.isConnected() && snap.isSpotify);
            std::string newKey = snap.hasSession ? (snap.title + "|" + snap.artist) : "";
            if (newKey != activeTrackKey_) {
                activeTrackKey_ = newKey;
                activeSpotifyTrackId_ = spotifyTrackId;
                currentLyrics_ = {};
                trackChanged = snap.hasSession && !snap.title.empty();
                if (!snap.thumbnailUpdated) {
                    clearPendingCover_ = true;
                }
            } else if (!spotifyTrackId.empty()) {
                activeSpotifyTrackId_ = spotifyTrackId;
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
            triggerLyricFetch(snap, spotifyTrackId, false);
        }

        // Adaptive background sleep: near-0% CPU when paused or idle
        int sleepMs = !snap.hasSession ? 1500
                    : (snap.status == media::PlaybackStatus::Playing ? 350 : 800);
        int slices = sleepMs / 25;
        for (int i = 0; i < slices && running_.load() && pendingMediaAction_.load() == 0 && !spDcDirty_.load(); ++i) {
            Sleep(25);
        }
    }

    smtc.shutdown();
}

void App::triggerLyricFetch(const media::MediaSnapshot& snap, const std::string& spotifyTrackId, bool bypassCache) {
    uint64_t gen = 0;
    std::string preferred;
    std::string spDcCopy;
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        gen = ++fetchGeneration_;
        preferred = config_.preferredSource;
        spDcCopy = sharedSpDc_;
    }

    providers::TrackQuery q;
    q.title = snap.title;
    q.artist = snap.artist;
    q.album = snap.album;
    q.durationMs = snap.durationMs;
    bool needFallbackCover = snap.thumbnailBytes.empty();

    std::thread([this, q, preferred, spDcCopy, spotifyTrackId, bypassCache, gen, needFallbackCover]() {
        auto result = providers::LyricsFetcher::fetch(q, preferred, bypassCache);

        // Fallback to official Spotify color-lyrics if sp_dc is set and other sources missed
        if (!result && !spDcCopy.empty() && !spotifyTrackId.empty()) {
            media::SpotifyApiClient sp;
            sp.setSpDc(spDcCopy);
            if (auto doc = sp.fetchTrackLyrics(spotifyTrackId)) {
                providers::FetchResult r;
                r.document = std::move(*doc);
                result = std::move(r);
            }
        }

        if (!result) return;

        std::vector<uint8_t> coverBytes;
        if (needFallbackCover && !result->fallbackCoverUrl.empty()) {
            std::string raw = providers::LyricsFetcher::downloadImageBytes(result->fallbackCoverUrl);
            if (!raw.empty()) {
                coverBytes.assign(raw.begin(), raw.end());
            }
        }

        {
            std::lock_guard<std::mutex> lk(stateMutex_);
            if (gen != fetchGeneration_) return;
            currentLyrics_ = std::move(result->document);
            if (!coverBytes.empty() && !hasPendingCover_) {
                pendingCoverBytes_ = std::move(coverBytes);
                hasPendingCover_ = true;
                clearPendingCover_ = false;
            }
        }
        trimProcessWorkingSet();
    }).detach();
}

void App::adjustOffset(int deltaMs) {
    config_.offsetMs = std::clamp(config_.offsetMs + deltaMs, -10000, 10000);
    util::saveConfig(config_);
    toastText_ = (config_.offsetMs >= 0 ? L"+" : L"") + std::to_wstring(config_.offsetMs) + L"ms";
    toastExpireSec_ = monotonicSeconds() + 1.4;
    ++visualRevision_;
    setAdaptiveTimer(16);
}

void App::handleMenuCommand(UINT cmdId) {
    ++visualRevision_;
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
        case ui::IDM_TOGGLE_PREFER_SPOTIFY:
            config_.preferSpotify = !config_.preferSpotify;
            preferSpotifyAtomic_.store(config_.preferSpotify);
            util::saveConfig(config_);
            break;
        case ui::IDM_SPOTIFY_PASTE_SPDC: {
            std::string clip = util::trim(readClipboardUtf8(window_.hwnd()));
            if (clip.size() >= 20) {
                config_.spotifySpDc = clip;
                util::saveConfig(config_);
                {
                    std::lock_guard<std::mutex> lk(stateMutex_);
                    sharedSpDc_ = clip;
                }
                spDcDirty_.store(true);
                toastText_ = L"Spotify✓";
                toastExpireSec_ = monotonicSeconds() + 1.8;
            } else {
                MessageBoxW(
                    window_.hwnd(),
                    L"请先复制 Spotify 网页版 (open.spotify.com) 的 sp_dc Cookie 值到剪贴板，然后再次点击此菜单项。\n\n"
                    L"提示：不配置 sp_dc 也能免登录自动连接本地 Spotify 桌面端。",
                    L"LyricBar · Spotify 精准同步",
                    MB_OK | MB_ICONINFORMATION);
            }
            break;
        }
        case ui::IDM_SPOTIFY_CLEAR_SPDC:
            config_.spotifySpDc.clear();
            util::saveConfig(config_);
            {
                std::lock_guard<std::mutex> lk(stateMutex_);
                sharedSpDc_.clear();
                spotifyApiActive_ = false;
            }
            spDcDirty_.store(true);
            toastText_ = L"已清除";
            toastExpireSec_ = monotonicSeconds() + 1.4;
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
            std::string spId;
            {
                std::lock_guard<std::mutex> lk(stateMutex_);
                snap = latestMedia_;
                spId = activeSpotifyTrackId_;
            }
            if (snap.hasSession && !snap.title.empty()) {
                triggerLyricFetch(snap, spId, true);
            }
            break;
        }
        case ui::IDM_REFETCH_LYRICS: {
            media::MediaSnapshot snap;
            std::string spId;
            {
                std::lock_guard<std::mutex> lk(stateMutex_);
                snap = latestMedia_;
                spId = activeSpotifyTrackId_;
            }
            if (snap.hasSession && !snap.title.empty()) {
                triggerLyricFetch(snap, spId, true);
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
    float dt = static_cast<float>(std::clamp(nowSec - lastFrameSec_, 0.001, 0.25));
    lastFrameSec_ = nowSec;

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
        if (applyNewCover) {
            renderer_.setAlbumArtBytes(newCover);
            ++visualRevision_;
            trimProcessWorkingSet();
        } else if (applyClearCover) {
            renderer_.clearAlbumArt();
            ++visualRevision_;
        }
    }

    bool shouldHide = config_.hideWhenIdle && !config_.demoMode && !mediaSnap.hasSession;

    if (nowSec - lastTaskbarSyncSec_ > 0.50) {
        lastTaskbarSyncSec_ = nowSec;
        window_.syncWithTaskbar(config_, shouldHide);
    }

    if (shouldHide) {
        setAdaptiveTimer(500);
        return;
    }

    renderer_.resize(window_.widthPx(), window_.heightPx(), window_.dpi());

    // Smooth hover fade
    float hoverTarget = window_.isHovered() ? 1.0f : 0.0f;
    bool hoverAnimating = std::abs(hoverTarget - hoverAlpha_) > 0.01f;
    if (hoverAnimating) {
        hoverAlpha_ += (hoverTarget - hoverAlpha_) * std::min(1.0f, dt * 14.0f);
        if (std::abs(hoverTarget - hoverAlpha_) <= 0.01f) {
            hoverAlpha_ = hoverTarget;
        }
    }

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

    bool toastAnimating = false;
    if (nowSec < toastExpireSec_) {
        float rem = static_cast<float>(toastExpireSec_ - nowSec);
        rs.toastText = toastText_;
        rs.toastAlpha = std::clamp(rem / 0.35f, 0.0f, 1.0f);
        toastAnimating = true;
    }

    if (config_.demoMode) {
        rs.hasMedia = true;
        rs.isPlaying = true;
        rs.isSpotify = true;
        rs.trackTitle = L"Midnight Taskbar";
        rs.trackArtist = L"LyricBar Demo";
        int64_t demoPosMs = static_cast<int64_t>(std::fmod((nowSec - demoStartSec_) * 1000.0, 17400.0));
        rs.lyric = lyrics::evaluateAt(demoLyrics_, demoPosMs);
    } else {
        rs.hasMedia = mediaSnap.hasSession;
        rs.isPlaying = (mediaSnap.status == media::PlaybackStatus::Playing);
        rs.isSpotify = mediaSnap.isSpotify;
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

    bool lineTransitioning = rs.lineTransition < 0.99f;
    bool karaokeActive = rs.isPlaying && config_.wordByWordKaraoke && !rs.lyric.text.empty();
    bool interludeActive = rs.isPlaying && rs.lyric.inInstrumentalGap && rs.hasMedia;

    // Adaptive frame pacing for ultra-low CPU
    if (lineTransitioning || hoverAnimating || toastAnimating) {
        setAdaptiveTimer(16); // Crisp 60fps for short transitions & hover fades
    } else if (karaokeActive || interludeActive) {
        setAdaptiveTimer(33); // Silky 30fps for karaoke sweep (50% less CPU than 60fps)
    } else if (rs.isPlaying) {
        setAdaptiveTimer(150); // Line-by-line static LRC: only wakes to check next line
    } else if (rs.hasMedia) {
        setAdaptiveTimer(250); // Paused: near-0% CPU
    } else {
        setAdaptiveTimer(500); // Idle: ~0.0% CPU
    }

    // Visual fingerprint: skip D2D render + UpdateLayeredWindow when frame is identical
    uint64_t h = 14695981039346656037ULL;
    h = mixHash(h, visualRevision_);
    h = mixHash(h, static_cast<uint64_t>(window_.widthPx()));
    h = mixHash(h, static_cast<uint64_t>(window_.heightPx()));
    h = mixHash(h, rs.darkTheme ? 1 : 0);
    h = mixHash(h, rs.isPlaying ? 1 : 0);
    h = mixHash(h, rs.hasMedia ? 1 : 0);
    h = mixHash(h, rs.coverHovered ? 1 : 0);
    h = mixHash(h, static_cast<uint64_t>(std::lround(rs.hoverAlpha * 50.0f)));
    h = mixHash(h, static_cast<uint64_t>(std::lround(rs.toastAlpha * 50.0f)));
    h = mixHash(h, static_cast<uint64_t>(std::lround(rs.lineTransition * 60.0f)));
    h = mixHash(h, static_cast<uint64_t>(rs.lyric.lineIndex + 10));
    h = hashWString(h, rs.lyric.text.empty() ? rs.trackTitle : rs.lyric.text);
    h = hashWString(h, rs.lyric.text.empty() ? rs.trackArtist : rs.lyric.translation);
    if (karaokeActive) {
        h = mixHash(h, static_cast<uint64_t>(rs.lyric.activeUnitIndex));
        h = mixHash(h, static_cast<uint64_t>(std::lround(rs.lyric.overallProgress * 400.0f)));
    }
    if (interludeActive) {
        h = mixHash(h, static_cast<uint64_t>(std::lround(nowSec * 15.0)));
    }

    if (h == lastFrameHash_) {
        return; // Zero-cost dirty-frame skip!
    }
    lastFrameHash_ = h;

    // Zero-copy direct render into TaskbarWindow's DIB section
    size_t backBytes = 0;
    uint8_t* backBuf = window_.acquireBackBuffer(window_.widthPx(), window_.heightPx(), backBytes);
    if (backBuf && renderer_.renderToBuffer(rs, backBuf, backBytes)) {
        window_.commitBackBuffer();
    }
}

int App::renderPreviewSnapshot(const std::wstring& outputPath, bool darkTheme) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ui::TaskbarRenderer renderer;
    if (!renderer.initialize()) {
        CoUninitialize();
        return 1;
    }
    renderer.resize(720, 96, 192.0f);

    auto doc = lyrics::createDemoDocument();
    ui::RenderState rs;
    rs.darkTheme = darkTheme;
    rs.showAlbumCover = true;
    rs.showTranslation = true;
    rs.wordByWordKaraoke = true;
    rs.isPlaying = true;
    rs.hasMedia = true;
    rs.isSpotify = true;
    rs.lineTransition = 1.0f;
    rs.lyric = lyrics::evaluateAt(doc, 2820);

    bool ok = renderer.render(rs) && renderer.saveToPng(outputPath, true, darkTheme);
    renderer.shutdown();
    CoUninitialize();
    return ok ? 0 : 1;
}

} // namespace lyricbar
