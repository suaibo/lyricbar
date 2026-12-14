#pragma once

#include "lyrics/models.hpp"

#include <cstdint>
#include <string_view>

namespace lyricbar::lyrics {

// Parses standard LRC (including multi-timestamp lines and [mm:ss.xx] / [mm:ss.xxx])
LyricDocument parseLrc(std::string_view lrcUtf8, std::string_view source = "lrc");

// Parses NetEase YRC word-by-word lyrics
LyricDocument parseYrc(std::string_view yrcUtf8, std::string_view source = "netease");

// Merges LRC-formatted translation lines into an existing LyricDocument by nearest timestamp
void mergeTranslationLrc(LyricDocument& doc, std::string_view tlyricUtf8, int64_t toleranceMs = 350);

// Finalizes line endMs timestamps and sorts lines chronologically
void finalizeDocument(LyricDocument& doc);

// Evaluates the active lyric line & karaoke sweep progress at positionMs
ActiveLyricState evaluateAt(const LyricDocument& doc, int64_t positionMs);

// Built-in rich bilingual word-by-word demo document for instant visual preview
LyricDocument createDemoDocument();

} // namespace lyricbar::lyrics
