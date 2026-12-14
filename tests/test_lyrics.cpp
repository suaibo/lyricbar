#include "lyrics/parser.hpp"
#include "util/json.hpp"
#include "util/text.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace lyricbar;

#define ASSERT_TRUE(cond)                                                              \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::cerr << "FAIL at line " << __LINE__ << ": " #cond << std::endl;       \
            return 1;                                                                  \
        }                                                                              \
    } while (0)

int testJson() {
    auto parsed = util::JsonValue::parse(R"({"code":200,"name":"Hello \u4e16\u754c","arr":[1,true,null,-3.5]})");
    ASSERT_TRUE(parsed.has_value());
    ASSERT_TRUE(parsed->isObject());
    ASSERT_TRUE(parsed->get("code")->asInt64() == 200);
    ASSERT_TRUE(parsed->get("name")->asString() == "Hello \xE4\xB8\x96\xE7\x95\x8C");
    const auto& arr = parsed->get("arr")->asArray();
    ASSERT_TRUE(arr.size() == 4);
    ASSERT_TRUE(arr[1].asBool() == true);
    ASSERT_TRUE(arr[2].isNull());
    ASSERT_TRUE(std::abs(arr[3].asDouble() - (-3.5)) < 1e-9);
    return 0;
}

int testLrcAndTranslation() {
    const char* lrc =
        "[ti:Test Song]\n"
        "[00:01.50]First line\n"
        "[00:05.00][00:15.00]Chorus line\n";
    const char* trans =
        "[00:01.60]第一行\n"
        "[00:05.05]副歌行\n";

    auto doc = lyrics::parseLrc(lrc, "test");
    ASSERT_TRUE(doc.lines.size() == 3);
    ASSERT_TRUE(doc.lines[0].startMs == 1500);
    ASSERT_TRUE(doc.lines[0].text == L"First line");
    ASSERT_TRUE(doc.lines[1].startMs == 5000);
    ASSERT_TRUE(doc.lines[2].startMs == 15000);

    lyrics::mergeTranslationLrc(doc, trans);
    ASSERT_TRUE(doc.hasTranslation);
    ASSERT_TRUE(doc.lines[0].translation == L"第一行");
    ASSERT_TRUE(doc.lines[1].translation == L"副歌行");
    return 0;
}

int testYrcKaraokeEvaluation() {
    auto doc = lyrics::createDemoDocument();
    ASSERT_TRUE(doc.hasWordTiming);
    ASSERT_TRUE(doc.hasTranslation);
    ASSERT_TRUE(doc.lines.size() == 4);

    // At 2780ms: inside "'cause " which starts at 2440ms with duration 680ms -> halfway through "'cause "
    auto st = lyrics::evaluateAt(doc, 2780);
    ASSERT_TRUE(st.lineIndex == 0);
    ASSERT_TRUE(st.isWordTimed);
    ASSERT_TRUE(st.text == L"I said it, I said it 'cause I can");
    ASSERT_TRUE(st.translation == L"我就说了 怎么的吧");
    ASSERT_TRUE(std::abs(st.unitFraction - 0.5f) < 0.02f);
    ASSERT_TRUE(st.overallProgress > 0.5f && st.overallProgress < 0.9f);
    return 0;
}

int testTextHelpers() {
    ASSERT_TRUE(util::normalizeTrackText("Runaway (Remastered 2023) [Explicit]") == "runaway");
    ASSERT_TRUE(util::base64Decode("SGVsbG8=") == "Hello");
    ASSERT_TRUE(util::htmlUnescape("I&apos;m &amp; You") == "I'm & You");
    return 0;
}

int testRepeatTagStripping() {
    const char* lrc =
        "[00:10.00]Around the world (X4)\n"
        "[00:22.00]Next line\n";
    auto doc = lyrics::parseLrc(lrc, "test");
    // 12 seconds / 4 repeats -> expanded into 4 clean timed lines + 1 next line = 5 lines
    ASSERT_TRUE(doc.lines.size() == 5);
    ASSERT_TRUE(doc.lines[0].text == L"Around the world");
    ASSERT_TRUE(doc.lines[0].startMs == 10000);
    ASSERT_TRUE(doc.lines[1].startMs == 13000);
    ASSERT_TRUE(doc.lines[2].startMs == 16000);
    ASSERT_TRUE(doc.lines[3].startMs == 19000);
    ASSERT_TRUE(doc.lines[4].text == L"Next line");
    return 0;
}

int main() {
    if (testJson() != 0) return 1;
    if (testLrcAndTranslation() != 0) return 1;
    if (testYrcKaraokeEvaluation() != 0) return 1;
    if (testTextHelpers() != 0) return 1;
    if (testRepeatTagStripping() != 0) return 1;
    std::cout << "All LyricBar unit tests passed!" << std::endl;
    return 0;
}
