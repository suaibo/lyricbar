#include "lyrics/parser.hpp"

#include "util/text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace lyricbar::lyrics {

namespace {

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

// Parses [mm:ss.xx] or [mm:ss.xxx] or [mm:ss:xx] starting at pos (which points to '[')
bool parseLrcTimestamp(std::string_view line, size_t& pos, int64_t& outMs) {
    if (pos >= line.size() || line[pos] != '[') return false;
    size_t close = line.find(']', pos + 1);
    if (close == std::string_view::npos) return false;

    std::string_view inner = line.substr(pos + 1, close - pos - 1);
    size_t colon = inner.find(':');
    if (colon == std::string_view::npos || colon == 0) return false;

    for (size_t i = 0; i < colon; ++i) {
        if (!isDigit(inner[i])) return false;
    }
    int64_t minutes = std::stoll(std::string(inner.substr(0, colon)));

    std::string_view rest = inner.substr(colon + 1);
    size_t dot = rest.find_first_of(".:");
    std::string_view secPart = (dot == std::string_view::npos) ? rest : rest.substr(0, dot);
    if (secPart.empty()) return false;
    for (char c : secPart) {
        if (!isDigit(c)) return false;
    }
    int64_t seconds = std::stoll(std::string(secPart));

    int64_t millis = 0;
    if (dot != std::string_view::npos) {
        std::string_view frac = rest.substr(dot + 1);
        if (frac.empty()) return false;
        for (char c : frac) {
            if (!isDigit(c)) return false;
        }
        if (frac.size() == 1) {
            millis = std::stoll(std::string(frac)) * 100;
        } else if (frac.size() == 2) {
            millis = std::stoll(std::string(frac)) * 10;
        } else {
            millis = std::stoll(std::string(frac.substr(0, 3)));
        }
    }

    outMs = (minutes * 60 + seconds) * 1000 + millis;
    pos = close + 1;
    return true;
}

bool isMetadataPlaceholder(std::wstring_view text) {
    if (text.empty()) return true;
    if (text == L"//" || text == L"／" || text == L"-") return true;
    return false;
}

// Detects and strips trailing repeat shorthand like "(X4)", "(x2)", "(×3)", "（X4）", "[x2]", " x4"
// Returns repeat count (>=2) if found, else 1.
int stripTrailingRepeatTag(std::wstring& text) {
    auto trimmed = util::trimWide(text);
    if (trimmed.size() < 3) return 1;

    auto isMultChar = [](wchar_t c) {
        return c == L'x' || c == L'X' || c == L'×' || c == L'*';
    };
    auto isDigitW = [](wchar_t c) {
        return c >= L'0' && c <= L'9';
    };

    // Case 1: Enclosed in (), （）, or []
    wchar_t last = trimmed.back();
    wchar_t openCh = 0;
    if (last == L')') openCh = L'(';
    else if (last == L'）') openCh = L'（';
    else if (last == L']') openCh = L'[';

    if (openCh != 0) {
        auto openPos = trimmed.rfind(openCh);
        if (openPos != std::wstring::npos && openPos > 0) {
            std::wstring inner = util::trimWide(trimmed.substr(openPos + 1, trimmed.size() - openPos - 2));
            int count = 0;
            if (inner.size() >= 2 && isMultChar(inner.front())) {
                std::wstring numPart = util::trimWide(inner.substr(1));
                if (!numPart.empty() && std::all_of(numPart.begin(), numPart.end(), isDigitW)) {
                    count = std::stoi(numPart);
                }
            } else if (inner.size() >= 2 && isMultChar(inner.back())) {
                std::wstring numPart = util::trimWide(inner.substr(0, inner.size() - 1));
                if (!numPart.empty() && std::all_of(numPart.begin(), numPart.end(), isDigitW)) {
                    count = std::stoi(numPart);
                }
            }
            if (count >= 2 && count <= 16) {
                text = util::trimWide(trimmed.substr(0, openPos));
                return count;
            }
        }
    }

    // Case 2: Bare trailing " x4" / " X4" / " ×4"
    auto sp = trimmed.find_last_of(L" \t");
    if (sp != std::wstring::npos && sp > 0 && sp + 2 < trimmed.size()) {
        std::wstring tail = trimmed.substr(sp + 1);
        if (tail.size() >= 2 && isMultChar(tail.front())) {
            std::wstring numPart = tail.substr(1);
            if (!numPart.empty() && std::all_of(numPart.begin(), numPart.end(), isDigitW)) {
                int count = std::stoi(numPart);
                if (count >= 2 && count <= 16) {
                    text = util::trimWide(trimmed.substr(0, sp));
                    return count;
                }
            }
        }
    }

    return 1;
}

std::vector<std::string_view> splitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find('\n', start);
        if (nl == std::string_view::npos) {
            auto seg = text.substr(start);
            if (!seg.empty() && seg.back() == '\r') seg.remove_suffix(1);
            lines.push_back(seg);
            break;
        }
        auto seg = text.substr(start, nl - start);
        if (!seg.empty() && seg.back() == '\r') seg.remove_suffix(1);
        lines.push_back(seg);
        start = nl + 1;
    }
    return lines;
}

} // namespace

void finalizeDocument(LyricDocument& doc) {
    std::stable_sort(doc.lines.begin(), doc.lines.end(), [](const LyricLine& a, const LyricLine& b) {
        return a.startMs < b.startMs;
    });

    // Remove consecutive duplicate empty lines
    std::vector<LyricLine> cleaned;
    cleaned.reserve(doc.lines.size());
    for (auto& line : doc.lines) {
        if (line.text.empty()) {
            // Keep an empty line only if it acts as an instrumental break after a non-empty line
            if (!cleaned.empty() && !cleaned.back().text.empty()) {
                cleaned.push_back(std::move(line));
            }
            continue;
        }
        cleaned.push_back(std::move(line));
    }
    doc.lines = std::move(cleaned);

    for (size_t i = 0; i < doc.lines.size(); ++i) {
        if (doc.lines[i].endMs <= doc.lines[i].startMs) {
            if (i + 1 < doc.lines.size() && doc.lines[i + 1].startMs > doc.lines[i].startMs) {
                doc.lines[i].endMs = doc.lines[i + 1].startMs;
            } else {
                doc.lines[i].endMs = doc.lines[i].startMs + 5000;
            }
        }
    }

    // Clean trailing repeat shorthand like "(X4)" and expand long LRC repeats into timed lines
    std::vector<LyricLine> expanded;
    expanded.reserve(doc.lines.size());
    for (auto& line : doc.lines) {
        if (!line.translation.empty()) {
            stripTrailingRepeatTag(line.translation);
        }
        if (line.hasSyllables()) {
            int rep = stripTrailingRepeatTag(line.text);
            if (rep >= 2) {
                while (!line.syllables.empty() && line.syllables.back().utf16Start >= line.text.size()) {
                    line.syllables.pop_back();
                }
                if (!line.syllables.empty()) {
                    auto& last = line.syllables.back();
                    if (last.utf16Start + last.utf16Length > line.text.size()) {
                        last.utf16Length = static_cast<uint32_t>(line.text.size() - last.utf16Start);
                        last.text = line.text.substr(last.utf16Start, last.utf16Length);
                    }
                }
            }
            expanded.push_back(std::move(line));
        } else {
            int rep = stripTrailingRepeatTag(line.text);
            int64_t totalDur = line.endMs - line.startMs;
            if (rep >= 2 && rep <= 8 && totalDur >= rep * 1200) {
                int64_t slice = totalDur / rep;
                for (int r = 0; r < rep; ++r) {
                    LyricLine copy;
                    copy.startMs = line.startMs + r * slice;
                    copy.endMs = (r + 1 == rep) ? line.endMs : (copy.startMs + slice);
                    copy.text = line.text;
                    copy.translation = line.translation;
                    expanded.push_back(std::move(copy));
                }
            } else {
                expanded.push_back(std::move(line));
            }
        }
    }
    doc.lines = std::move(expanded);
}

LyricDocument parseLrc(std::string_view lrcUtf8, std::string_view source) {
    LyricDocument doc;
    doc.source = std::string(source);

    for (auto rawLine : splitLines(lrcUtf8)) {
        size_t pos = 0;
        while (pos < rawLine.size() && (rawLine[pos] == ' ' || rawLine[pos] == '\t')) ++pos;

        std::vector<int64_t> timestamps;
        int64_t ts = 0;
        while (parseLrcTimestamp(rawLine, pos, ts)) {
            timestamps.push_back(ts);
        }
        if (timestamps.empty()) continue;

        std::string contentUtf8 = util::trim(util::htmlUnescape(rawLine.substr(pos)));
        std::wstring content = util::utf8ToWide(contentUtf8);

        for (int64_t t : timestamps) {
            LyricLine line;
            line.startMs = t;
            line.text = content;
            doc.lines.push_back(std::move(line));
        }
    }

    finalizeDocument(doc);
    return doc;
}

LyricDocument parseYrc(std::string_view yrcUtf8, std::string_view source) {
    LyricDocument doc;
    doc.source = std::string(source);

    for (auto rawLine : splitLines(yrcUtf8)) {
        if (rawLine.empty() || rawLine[0] != '[') continue;
        // Skip JSON metadata lines like {"t":0,"c":[...]}
        if (rawLine[0] == '{') continue;

        size_t close = rawLine.find(']');
        if (close == std::string_view::npos) continue;
        std::string_view header = rawLine.substr(1, close - 1);
        size_t comma = header.find(',');
        if (comma == std::string_view::npos) continue;

        // Verify numeric header [startMs,durationMs]
        std::string_view startStr = header.substr(0, comma);
        std::string_view durStr = header.substr(comma + 1);
        if (startStr.empty() || durStr.empty()) continue;
        bool validNums = true;
        for (char c : startStr) if (!isDigit(c)) validNums = false;
        for (char c : durStr) if (!isDigit(c)) validNums = false;
        if (!validNums) continue;

        LyricLine line;
        line.startMs = std::stoll(std::string(startStr));
        int64_t lineDur = std::stoll(std::string(durStr));
        line.endMs = line.startMs + lineDur;

        std::string_view body = rawLine.substr(close + 1);
        size_t pos = 0;
        while (pos < body.size()) {
            size_t openP = body.find('(', pos);
            if (openP == std::string_view::npos) break;
            size_t closeP = body.find(')', openP + 1);
            if (closeP == std::string_view::npos) break;

            std::string_view meta = body.substr(openP + 1, closeP - openP - 1);
            size_t c1 = meta.find(',');
            if (c1 == std::string_view::npos) { pos = closeP + 1; continue; }
            size_t c2 = meta.find(',', c1 + 1);
            std::string_view wStartStr = meta.substr(0, c1);
            std::string_view wDurStr = (c2 == std::string_view::npos)
                ? meta.substr(c1 + 1)
                : meta.substr(c1 + 1, c2 - c1 - 1);

            size_t nextOpenP = body.find('(', closeP + 1);
            std::string_view wordUtf8 = (nextOpenP == std::string_view::npos)
                ? body.substr(closeP + 1)
                : body.substr(closeP + 1, nextOpenP - (closeP + 1));

            int64_t wStart = std::strtoll(std::string(wStartStr).c_str(), nullptr, 10);
            int64_t wDur = std::strtoll(std::string(wDurStr).c_str(), nullptr, 10);

            std::wstring wordWide = util::utf8ToWide(wordUtf8);
            if (!wordWide.empty()) {
                Syllable syl;
                syl.startMs = wStart;
                syl.durationMs = std::max<int64_t>(1, wDur);
                syl.text = wordWide;
                syl.utf16Start = static_cast<uint32_t>(line.text.size());
                syl.utf16Length = static_cast<uint32_t>(wordWide.size());
                line.text += wordWide;
                line.syllables.push_back(std::move(syl));
            }

            pos = (nextOpenP == std::string_view::npos) ? body.size() : nextOpenP;
        }

        if (!line.text.empty()) {
            doc.hasWordTiming = true;
            doc.lines.push_back(std::move(line));
        }
    }

    finalizeDocument(doc);
    return doc;
}

void mergeTranslationLrc(LyricDocument& doc, std::string_view tlyricUtf8, int64_t toleranceMs) {
    if (doc.empty() || tlyricUtf8.empty()) return;
    LyricDocument trans = parseLrc(tlyricUtf8, "translation");
    if (trans.empty()) return;

    for (const auto& tLine : trans.lines) {
        if (isMetadataPlaceholder(tLine.text)) continue;

        int bestIdx = -1;
        int64_t bestDiff = toleranceMs + 1;
        for (size_t i = 0; i < doc.lines.size(); ++i) {
            if (doc.lines[i].text.empty()) continue;
            int64_t diff = std::llabs(doc.lines[i].startMs - tLine.startMs);
            if (diff < bestDiff) {
                bestDiff = diff;
                bestIdx = static_cast<int>(i);
            }
        }
        if (bestIdx >= 0 && doc.lines[bestIdx].translation.empty()) {
            std::wstring cleanTrans = tLine.text;
            stripTrailingRepeatTag(cleanTrans);
            doc.lines[bestIdx].translation = std::move(cleanTrans);
            doc.hasTranslation = true;
        }
    }
}

ActiveLyricState evaluateAt(const LyricDocument& doc, int64_t positionMs) {
    ActiveLyricState state;
    if (doc.lines.empty()) return state;

    // Find the last line whose startMs <= positionMs
    int idx = -1;
    for (size_t i = 0; i < doc.lines.size(); ++i) {
        if (doc.lines[i].startMs <= positionMs) {
            idx = static_cast<int>(i);
        } else {
            break;
        }
    }

    if (idx < 0) {
        state.inInstrumentalGap = true;
        return state;
    }

    const auto& line = doc.lines[static_cast<size_t>(idx)];
    if (line.text.empty()) {
        state.lineIndex = idx;
        state.inInstrumentalGap = true;
        return state;
    }

    state.lineIndex = idx;
    state.text = line.text;
    state.translation = line.translation;
    state.isWordTimed = line.hasSyllables();

    if (line.hasSyllables()) {
        // Locate current syllable
        const auto& syls = line.syllables;
        if (positionMs < syls.front().startMs) {
            state.activeUnitIndex = 0;
            state.activeUnitLength = syls.front().utf16Length;
            state.unitFraction = 0.0f;
            state.overallProgress = 0.0f;
            return state;
        }

        const auto& last = syls.back();
        if (positionMs >= last.startMs + last.durationMs) {
            state.activeUnitIndex = static_cast<uint32_t>(line.text.size());
            state.activeUnitLength = 0;
            state.unitFraction = 1.0f;
            state.overallProgress = 1.0f;
            return state;
        }

        for (size_t i = 0; i < syls.size(); ++i) {
            const auto& s = syls[i];
            int64_t sEnd = s.startMs + s.durationMs;
            if (positionMs < s.startMs) {
                // Between previous syllable and this one
                state.activeUnitIndex = s.utf16Start;
                state.activeUnitLength = 0;
                state.unitFraction = 0.0f;
                state.overallProgress = static_cast<float>(s.utf16Start) / static_cast<float>(line.text.size());
                return state;
            }
            if (positionMs <= sEnd) {
                float frac = static_cast<float>(positionMs - s.startMs) / static_cast<float>(std::max<int64_t>(1, s.durationMs));
                frac = std::clamp(frac, 0.0f, 1.0f);
                state.activeUnitIndex = s.utf16Start;
                state.activeUnitLength = s.utf16Length;
                state.unitFraction = frac;
                float charPos = static_cast<float>(s.utf16Start) + frac * static_cast<float>(s.utf16Length);
                state.overallProgress = std::clamp(charPos / static_cast<float>(line.text.size()), 0.0f, 1.0f);
                return state;
            }
        }
    } else {
        // Line-by-line LRC smooth sweep across line duration
        int64_t dur = std::max<int64_t>(400, line.endMs - line.startMs);
        float frac = static_cast<float>(positionMs - line.startMs) / static_cast<float>(dur);
        frac = std::clamp(frac, 0.0f, 1.0f);
        state.overallProgress = frac;
        state.activeUnitIndex = 0;
        state.activeUnitLength = static_cast<uint32_t>(line.text.size());
        state.unitFraction = frac;
    }

    return state;
}

LyricDocument createDemoDocument() {
    static constexpr const char* kDemoYrc =
        "[0,4200](0,380,0)I (380,460,0)said (840,420,0)it, (1260,340,0)I (1600,480,0)said (2080,360,0)it (2440,680,0)'cause (3120,380,0)I (3500,700,0)can\n"
        "[4200,4500](4200,520,0)Drift(4720,480,0)ing (5200,540,0)through (5740,420,0)the (6160,680,0)mid(6840,560,0)night (7400,620,0)glow (8020,680,0)again\n"
        "[8700,4400](8700,520,0)Ev(9220,380,0)ery (9600,620,0)word (10220,480,0)falls (10700,520,0)right (11220,480,0)in (11700,540,0)time (12240,860,0)with you\n"
        "[13100,4300](13100,600,0)Qui(13700,520,0)et (14220,580,0)lights (14800,460,0)a(15260,540,0)long (15800,420,0)the (16220,580,0)task(16800,600,0)bar\n";

    static constexpr const char* kDemoTrans =
        "[00:00.00]我就说了 怎么的吧\n"
        "[00:04.20]再次穿梭于午夜微光之中\n"
        "[00:08.70]每个字都恰好落在你的节拍里\n"
        "[00:13.10]任务栏边静谧流动的微光\n";

    LyricDocument doc = parseYrc(kDemoYrc, "demo");
    mergeTranslationLrc(doc, kDemoTrans);
    return doc;
}

} // namespace lyricbar::lyrics
