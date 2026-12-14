#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace lyricbar::media {

enum class PlaybackStatus {
    Closed = 0,
    Opened = 1,
    Changing = 2,
    Stopped = 3,
    Playing = 4,
    Paused = 5
};

struct MediaSnapshot {
    bool hasSession = false;
    std::string sourceAppId;
    std::string title;
    std::string artist;
    std::string album;
    PlaybackStatus status = PlaybackStatus::Closed;
    int64_t positionMs = 0;       // Live interpolated playback position in ms
    int64_t durationMs = 0;       // Track duration in ms
    int64_t rawPositionMs = 0;    // Last reported SMTC position
    int64_t lastUpdatedUtc100ns = 0;
    std::vector<uint8_t> thumbnailBytes; // Populated when track changes
    bool thumbnailUpdated = false;
};

class SmtcClient {
public:
    SmtcClient();
    ~SmtcClient();

    SmtcClient(const SmtcClient&) = delete;
    SmtcClient& operator=(const SmtcClient&) = delete;

    // Initializes WinRT SMTC session manager (safe to call on a dedicated background thread)
    bool initialize();
    void shutdown();

    // Polls current SMTC session state. Pass fetchThumbnail=true when track changed.
    MediaSnapshot poll(bool forceFetchThumbnail = false);

    // Playback transport actions
    bool togglePlayPause();
    bool skipNext();
    bool skipPrevious();

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace lyricbar::media
