#include "providers/lyrics_fetcher.hpp"

#include "lyrics/parser.hpp"
#include "providers/http_client.hpp"
#include "util/config.hpp"
#include "util/json.hpp"
#include "util/text.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <vector>

namespace lyricbar::providers {

namespace {

int scoreCandidate(
    const TrackQuery& q,
    const std::string& candTitle,
    const std::string& candArtist,
    int64_t candDurationMs) {
    int score = 0;
    std::string qt = util::normalizeTrackText(q.title);
    std::string ct = util::normalizeTrackText(candTitle);
    if (!qt.empty() && !ct.empty()) {
        if (qt == ct) score += 60;
        else if (ct.find(qt) != std::string::npos || qt.find(ct) != std::string::npos) score += 35;
    }

    std::string qa = util::normalizeTrackText(q.artist);
    std::string ca = util::normalizeTrackText(candArtist);
    if (!qa.empty() && !ca.empty()) {
        if (qa == ca) score += 30;
        else if (ca.find(qa) != std::string::npos || qa.find(ca) != std::string::npos) score += 18;
    }

    if (q.durationMs > 0 && candDurationMs > 0) {
        int64_t diff = std::llabs(q.durationMs - candDurationMs);
        if (diff <= 2000) score += 20;
        else if (diff <= 5000) score += 10;
        else if (diff > 20000) score -= 20;
    }
    return score;
}

lyrics::LyricDocument buildDocument(
    const std::string& source,
    const std::string& yrc,
    const std::string& lrc,
    const std::string& tlyric) {
    lyrics::LyricDocument doc;
    if (!yrc.empty()) {
        doc = lyrics::parseYrc(yrc, source);
    }
    if (doc.empty() && !lrc.empty()) {
        doc = lyrics::parseLrc(lrc, source);
    }
    if (!doc.empty() && !tlyric.empty()) {
        lyrics::mergeTranslationLrc(doc, tlyric);
    }
    return doc;
}

std::string makeCacheKey(const TrackQuery& q, const std::string& preferredSource) {
    std::string raw = preferredSource + "|" + util::normalizeTrackText(q.title) + "|" + util::normalizeTrackText(q.artist);
    return util::hashKey(raw);
}

} // namespace

std::optional<FetchResult> LyricsFetcher::loadFromCache(const std::string& cacheKey) {
    auto path = util::getCacheDir() / (util::utf8ToWide(cacheKey) + L".json");
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    auto parsed = util::JsonValue::parse(ss.str());
    if (!parsed || !parsed->isObject()) return std::nullopt;

    std::string source = parsed->get("source") ? parsed->get("source")->asStringOr("cache") : "cache";
    std::string yrc = parsed->get("yrc") ? parsed->get("yrc")->asString() : "";
    std::string lrc = parsed->get("lrc") ? parsed->get("lrc")->asString() : "";
    std::string tlyric = parsed->get("tlyric") ? parsed->get("tlyric")->asString() : "";
    std::string coverUrl = parsed->get("coverUrl") ? parsed->get("coverUrl")->asString() : "";

    auto doc = buildDocument(source, yrc, lrc, tlyric);
    if (doc.empty()) return std::nullopt;

    FetchResult res;
    res.document = std::move(doc);
    res.fallbackCoverUrl = std::move(coverUrl);
    res.fromCache = true;
    return res;
}

void LyricsFetcher::saveToCache(
    const std::string& cacheKey,
    const std::string& source,
    const std::string& yrc,
    const std::string& lrc,
    const std::string& tlyric,
    const std::string& coverUrl) {
    util::JsonValue obj(util::JsonValue::Object{});
    obj["source"] = source;
    obj["yrc"] = yrc;
    obj["lrc"] = lrc;
    obj["tlyric"] = tlyric;
    obj["coverUrl"] = coverUrl;

    auto path = util::getCacheDir() / (util::utf8ToWide(cacheKey) + L".json");
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out) {
        out << obj.dump();
    }
}

std::optional<FetchResult> LyricsFetcher::fetchNetease(const TrackQuery& query) {
    std::string kw = util::trim(query.title + " " + query.artist);
    if (kw.empty()) return std::nullopt;

    std::string searchUrl =
        "https://music.163.com/api/search/get/web?csrf_token=&s=" + util::urlEncode(kw) +
        "&type=1&offset=0&total=true&limit=10";

    std::map<std::string, std::string> headers = {
        {"Referer", "https://music.163.com/"},
        {"User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36"}
    };

    auto searchResp = HttpClient::get(searchUrl, headers);
    if (!searchResp.ok()) return std::nullopt;

    auto parsed = util::JsonValue::parse(searchResp.body);
    if (!parsed || !parsed->isObject()) return std::nullopt;
    const auto* result = parsed->get("result");
    if (!result || !result->isObject()) return std::nullopt;
    const auto* songs = result->get("songs");
    if (!songs || !songs->isArray() || songs->asArray().empty()) return std::nullopt;

    int64_t bestId = 0;
    int bestScore = -1000;
    std::string bestCover;

    for (const auto& song : songs->asArray()) {
        if (!song.isObject()) continue;
        int64_t id = song.get("id") ? song.get("id")->asInt64() : 0;
        if (id <= 0) continue;
        std::string name = song.get("name") ? song.get("name")->asString() : "";
        int64_t dur = song.get("duration") ? song.get("duration")->asInt64() : 0;

        std::string artists;
        if (const auto* artArr = song.get("artists"); artArr && artArr->isArray()) {
            for (const auto& a : artArr->asArray()) {
                if (const auto* n = a.get("name")) {
                    if (!artists.empty()) artists += " ";
                    artists += n->asString();
                }
            }
        }

        int sc = scoreCandidate(query, name, artists, dur);
        if (sc > bestScore) {
            bestScore = sc;
            bestId = id;
            if (const auto* alb = song.get("album"); alb && alb->isObject()) {
                if (const auto* pic = alb->get("picUrl"); pic && pic->isString()) {
                    bestCover = pic->asString();
                }
            }
        }
    }

    if (bestId <= 0 || bestScore < 15) return std::nullopt;

    // Fetch lyric (requesting yrc word-by-word + lrc + translations)
    std::string lyricUrl =
        "https://music.163.com/api/song/lyric?id=" + std::to_string(bestId) +
        "&lv=-1&kv=-1&tv=-1&yv=1&ytv=1";
    auto lyricResp = HttpClient::get(lyricUrl, headers);
    if (!lyricResp.ok()) return std::nullopt;

    auto lyricJson = util::JsonValue::parse(lyricResp.body);
    if (!lyricJson || !lyricJson->isObject()) return std::nullopt;

    std::string yrc;
    std::string lrc;
    std::string tlyric;

    if (const auto* y = lyricJson->get("yrc"); y && y->isObject()) {
        if (const auto* s = y->get("lyric")) yrc = s->asString();
    }
    if (const auto* l = lyricJson->get("lrc"); l && l->isObject()) {
        if (const auto* s = l->get("lyric")) lrc = s->asString();
    }
    if (const auto* yt = lyricJson->get("ytlrc"); yt && yt->isObject()) {
        if (const auto* s = yt->get("lyric")) tlyric = s->asString();
    }
    if (tlyric.empty()) {
        if (const auto* t = lyricJson->get("tlyric"); t && t->isObject()) {
            if (const auto* s = t->get("lyric")) tlyric = s->asString();
        }
    }

    auto doc = buildDocument("netease", yrc, lrc, tlyric);
    if (doc.empty()) return std::nullopt;

    saveToCache(makeCacheKey(query, "auto"), "netease", yrc, lrc, tlyric, bestCover);

    FetchResult res;
    res.document = std::move(doc);
    res.fallbackCoverUrl = std::move(bestCover);
    return res;
}

std::optional<FetchResult> LyricsFetcher::fetchQQMusic(const TrackQuery& query) {
    std::string kw = util::trim(query.title + " " + query.artist);
    if (kw.empty()) return std::nullopt;

    util::JsonValue param(util::JsonValue::Object{});
    param["num_per_page"] = 10;
    param["page_num"] = 1;
    param["query"] = kw;
    param["search_type"] = 0;

    util::JsonValue req1(util::JsonValue::Object{});
    req1["method"] = "DoSearchForQQMusicDesktop";
    req1["module"] = "music.search.SearchCgiService";
    req1["param"] = std::move(param);

    util::JsonValue payload(util::JsonValue::Object{});
    payload["req_1"] = std::move(req1);

    std::map<std::string, std::string> headers = {
        {"Referer", "https://y.qq.com/"},
        {"User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36"}
    };

    auto searchResp = HttpClient::post(
        "https://u6.y.qq.com/cgi-bin/musicu.fcg",
        payload.dump(),
        "application/json",
        headers);
    if (!searchResp.ok()) return std::nullopt;

    auto parsed = util::JsonValue::parse(searchResp.body);
    if (!parsed || !parsed->isObject()) return std::nullopt;
    const auto* r1 = parsed->get("req_1");
    const auto* data = r1 ? r1->get("data") : nullptr;
    const auto* body = data ? data->get("body") : nullptr;
    const auto* songObj = body ? body->get("song") : nullptr;
    const auto* list = songObj ? songObj->get("list") : nullptr;
    if (!list || !list->isArray() || list->asArray().empty()) return std::nullopt;

    std::string bestMid;
    std::string bestAlbumMid;
    int bestScore = -1000;

    for (const auto& item : list->asArray()) {
        if (!item.isObject()) continue;
        std::string mid = item.get("mid") ? item.get("mid")->asString() : "";
        if (mid.empty()) continue;
        std::string name = item.get("name") ? item.get("name")->asString() : "";
        int64_t intervalSec = item.get("interval") ? item.get("interval")->asInt64() : 0;

        std::string singers;
        if (const auto* sArr = item.get("singer"); sArr && sArr->isArray()) {
            for (const auto& s : sArr->asArray()) {
                if (const auto* n = s.get("name")) {
                    if (!singers.empty()) singers += " ";
                    singers += n->asString();
                }
            }
        }

        int sc = scoreCandidate(query, name, singers, intervalSec * 1000);
        if (sc > bestScore) {
            bestScore = sc;
            bestMid = mid;
            if (const auto* alb = item.get("album"); alb && alb->isObject()) {
                if (const auto* am = alb->get("mid")) bestAlbumMid = am->asString();
            }
        }
    }

    if (bestMid.empty() || bestScore < 15) return std::nullopt;

    std::string lyricUrl =
        "https://c.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg?songmid=" +
        util::urlEncode(bestMid) + "&format=json&nobase64=0";
    auto lyricResp = HttpClient::get(lyricUrl, headers);
    if (!lyricResp.ok()) return std::nullopt;

    auto lyricJson = util::JsonValue::parse(lyricResp.body);
    if (!lyricJson || !lyricJson->isObject()) return std::nullopt;

    std::string lrcB64 = lyricJson->get("lyric") ? lyricJson->get("lyric")->asString() : "";
    std::string transB64 = lyricJson->get("trans") ? lyricJson->get("trans")->asString() : "";
    std::string lrc = util::base64Decode(lrcB64);
    std::string tlyric = util::base64Decode(transB64);

    auto doc = buildDocument("qq", "", lrc, tlyric);
    if (doc.empty()) return std::nullopt;

    std::string coverUrl;
    if (!bestAlbumMid.empty()) {
        coverUrl = "https://y.gtimg.cn/music/photo_new/T002R300x300M000" + bestAlbumMid + ".jpg";
    }
    saveToCache(makeCacheKey(query, "auto"), "qq", "", lrc, tlyric, coverUrl);

    FetchResult res;
    res.document = std::move(doc);
    res.fallbackCoverUrl = std::move(coverUrl);
    return res;
}

std::optional<FetchResult> LyricsFetcher::fetchLrclib(const TrackQuery& query) {
    if (query.title.empty()) return std::nullopt;

    std::string url = "https://lrclib.net/api/get?track_name=" + util::urlEncode(query.title);
    if (!query.artist.empty()) url += "&artist_name=" + util::urlEncode(query.artist);
    if (!query.album.empty()) url += "&album_name=" + util::urlEncode(query.album);
    if (query.durationMs > 0) url += "&duration=" + std::to_string(query.durationMs / 1000);

    std::map<std::string, std::string> headers = {
        {"User-Agent", "LyricBar/0.1 (https://github.com/suaibo/lyricbar)"}
    };

    auto resp = HttpClient::get(url, headers);
    std::string synced;

    if (resp.ok()) {
        if (auto parsed = util::JsonValue::parse(resp.body); parsed && parsed->isObject()) {
            if (const auto* s = parsed->get("syncedLyrics"); s && s->isString()) {
                synced = s->asString();
            }
        }
    }

    // Fallback to /api/search if exact /api/get missed
    if (synced.empty()) {
        std::string searchUrl = "https://lrclib.net/api/search?track_name=" + util::urlEncode(query.title);
        if (!query.artist.empty()) searchUrl += "&artist_name=" + util::urlEncode(query.artist);
        auto sResp = HttpClient::get(searchUrl, headers);
        if (sResp.ok()) {
            if (auto arr = util::JsonValue::parse(sResp.body); arr && arr->isArray()) {
                int bestScore = -1000;
                for (const auto& item : arr->asArray()) {
                    if (!item.isObject()) continue;
                    const auto* s = item.get("syncedLyrics");
                    if (!s || !s->isString() || s->asString().empty()) continue;
                    std::string t = item.get("trackName") ? item.get("trackName")->asString() : "";
                    std::string a = item.get("artistName") ? item.get("artistName")->asString() : "";
                    int64_t dur = item.get("duration") ? static_cast<int64_t>(item.get("duration")->asDouble() * 1000.0) : 0;
                    int sc = scoreCandidate(query, t, a, dur);
                    if (sc > bestScore) {
                        bestScore = sc;
                        synced = s->asString();
                    }
                }
            }
        }
    }

    if (synced.empty()) return std::nullopt;
    auto doc = buildDocument("lrclib", "", synced, "");
    if (doc.empty()) return std::nullopt;

    saveToCache(makeCacheKey(query, "auto"), "lrclib", "", synced, "", "");

    FetchResult res;
    res.document = std::move(doc);
    return res;
}

std::optional<FetchResult> LyricsFetcher::fetch(
    const TrackQuery& query,
    const std::string& preferredSource,
    bool bypassCache) {
    if (query.title.empty()) return std::nullopt;

    std::string key = makeCacheKey(query, preferredSource);
    if (!bypassCache) {
        if (auto cached = loadFromCache(key)) {
            return cached;
        }
    }

    std::vector<std::string> order;
    if (preferredSource == "qq") {
        order = {"qq", "netease", "lrclib"};
    } else if (preferredSource == "lrclib") {
        order = {"lrclib", "netease", "qq"};
    } else if (preferredSource == "netease") {
        order = {"netease", "qq", "lrclib"};
    } else {
        order = {"netease", "qq", "lrclib"};
    }

    for (const auto& src : order) {
        std::optional<FetchResult> res;
        if (src == "netease") res = fetchNetease(query);
        else if (src == "qq") res = fetchQQMusic(query);
        else if (src == "lrclib") res = fetchLrclib(query);

        if (res && !res->document.empty()) {
            return res;
        }
    }
    return std::nullopt;
}

std::string LyricsFetcher::downloadImageBytes(const std::string& url) {
    if (url.empty()) return {};
    auto resp = HttpClient::get(url, {}, 6000);
    if (!resp.ok()) return {};
    return resp.body;
}

} // namespace lyricbar::providers
