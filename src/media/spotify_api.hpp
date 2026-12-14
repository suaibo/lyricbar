#pragma once

#include "lyrics/models.hpp"
#include "media/smtc_client.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace lyricbar::media {

struct SpotifyTrackState {
    bool active = false;
    bool isPlaying = false;
    std::string trackId;
    std::string title;
    std::string artist;
    std::string album;
    std::string coverUrl;
    int64_t positionMs = 0;
    int64_t durationMs = 0;
};

class SpotifyApiClient {
public:
    void setSpDc(const std::string& rawSpDc);
    bool isConfigured() const { return !spDc_.empty(); }
    bool isConnected() const { return !accessToken_.empty(); }

    // Fetches current playback state from Spotify Web API (handles automatic token refresh)
    std::optional<SpotifyTrackState> pollCurrentlyPlaying();

    // Fetches official Spotify synced lyrics for a track ID
    std::optional<lyrics::LyricDocument> fetchTrackLyrics(const std::string& trackId);

private:
    bool ensureAccessToken();
    static std::string normalizeSpDc(const std::string& raw);
    static std::string computeTotp(int64_t timestampSec, int& outVersion);

    std::string spDc_;
    std::string accessToken_;
    int64_t tokenExpiryMs_ = 0;
    int64_t lastAuthFailMs_ = 0;
};

} // namespace lyricbar::media
