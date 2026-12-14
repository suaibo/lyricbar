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
    bool isSpotify = false;
    bool timelineReliable = false; // False when Spotify SMTC omits Position/EndTime
    std::string sourceAppId;
    std::string title;
    std::string artist;
    std::string album;
    PlaybackStatus status = PlaybackStatus::Closed;
    int64_t positionMs = 0;       // Live interpolated playback position in ms
    int64_t durationMs = 0;       // Track duration in ms
    int64_t rawPositionMs = 0;    // Last reported SMTC position
    int64_t lastUpdatedUtc100ns = 0;
    std::vector<uint8_t> thumbnailBytes; // Populated only when track changes
    bool thumbnailUpdated = false;
};

class SmtcClient {
public:
    SmtcClient();
    ~SmtcClient();

    SmtcClient(const SmtcClient&) = delete;
    SmtcClient& operator=(const SmtcClient&) = delete;

    bool initialize();
    void shutdown();

    // preferSpotify: prioritizes Spotify Desktop/Store SMTC session over browsers/other apps
    // refreshMetadata: when false, only performs cheap synchronous PlaybackInfo + Timeline reads
    MediaSnapshot poll(bool preferSpotify = true, bool refreshMetadata = true, bool forceFetchThumbnail = false);

    // Playback transport actions (targets preferred Spotify session if present)
    bool togglePlayPause(bool preferSpotify = true);
    bool skipNext(bool preferSpotify = true);
    bool skipPrevious(bool preferSpotify = true);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace lyricbar::media
