#pragma once

#include "lyrics/models.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace lyricbar::providers {

struct TrackQuery {
    std::string title;
    std::string artist;
    std::string album;
    int64_t durationMs = 0;
};

struct FetchResult {
    lyrics::LyricDocument document;
    std::string fallbackCoverUrl;
    bool fromCache = false;
};

class LyricsFetcher {
public:
    // preferredSource: "auto", "netease", "qq", "lrclib"
    static std::optional<FetchResult> fetch(
        const TrackQuery& query,
        const std::string& preferredSource = "auto",
        bool bypassCache = false);

    // Downloads raw image bytes from a cover URL (e.g. when SMTC thumbnail is absent)
    static std::string downloadImageBytes(const std::string& url);

private:
    static std::optional<FetchResult> fetchNetease(const TrackQuery& query);
    static std::optional<FetchResult> fetchQQMusic(const TrackQuery& query);
    static std::optional<FetchResult> fetchLrclib(const TrackQuery& query);

    static std::optional<FetchResult> loadFromCache(const std::string& cacheKey);
    static void saveToCache(
        const std::string& cacheKey,
        const std::string& source,
        const std::string& yrc,
        const std::string& lrc,
        const std::string& tlyric,
        const std::string& coverUrl);
};

} // namespace lyricbar::providers
