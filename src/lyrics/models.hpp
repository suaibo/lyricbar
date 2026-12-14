#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace lyricbar::lyrics {

struct Syllable {
    int64_t startMs = 0;
    int64_t durationMs = 0;
    std::wstring text;
    uint32_t utf16Start = 0;  // Start offset in parent LyricLine::text
    uint32_t utf16Length = 0; // UTF-16 code units in parent LyricLine::text
};

struct LyricLine {
    int64_t startMs = 0;
    int64_t endMs = 0; // 0 means inferred from next line
    std::wstring text;
    std::wstring translation;
    std::vector<Syllable> syllables;

    bool hasSyllables() const { return !syllables.empty(); }
};

struct LyricDocument {
    std::string source; // "netease", "qq", "lrclib", "demo", "cache"
    bool hasWordTiming = false;
    bool hasTranslation = false;
    std::vector<LyricLine> lines;

    bool empty() const { return lines.empty(); }
};

struct ActiveLyricState {
    int lineIndex = -1;
    std::wstring text;
    std::wstring translation;
    // Exact UTF-16 position and fractional progress within the active glyph/syllable
    uint32_t activeUnitIndex = 0;
    uint32_t activeUnitLength = 0;
    float unitFraction = 0.0f;    // [0..1] within [activeUnitIndex, activeUnitIndex + activeUnitLength)
    float overallProgress = 0.0f; // [0..1] across entire line
    bool isWordTimed = false;
    bool inInstrumentalGap = false;
};

} // namespace lyricbar::lyrics
