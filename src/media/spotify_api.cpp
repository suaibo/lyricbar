#include "media/spotify_api.hpp"

#include "lyrics/parser.hpp"
#include "providers/http_client.hpp"
#include "util/json.hpp"
#include "util/text.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <vector>

namespace lyricbar::media {

namespace {

int64_t unixEpochMs() {
    auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

std::string hmacSha1HexOrRaw(const std::vector<uint8_t>& key, const uint8_t* data, size_t dataLen, uint8_t outHash[20]) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA1_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) {
        return {};
    }
    bool ok = false;
    if (BCryptCreateHash(
            hAlg,
            &hHash,
            nullptr,
            0,
            const_cast<PUCHAR>(key.data()),
            static_cast<ULONG>(key.size()),
            0) == 0) {
        if (BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(dataLen), 0) == 0 &&
            BCryptFinishHash(hHash, outHash, 20, 0) == 0) {
            ok = true;
        }
        BCryptDestroyHash(hHash);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok ? "ok" : "";
}

std::string bytesToHexString(const std::vector<uint8_t>& bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

} // namespace

std::string SpotifyApiClient::normalizeSpDc(const std::string& raw) {
    std::string s = util::trim(raw);
    auto pos = s.find("sp_dc=");
    if (pos != std::string::npos) {
        s = s.substr(pos + 6);
        auto semi = s.find(';');
        if (semi != std::string::npos) {
            s = s.substr(0, semi);
        }
    }
    s = util::trim(s);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        s = s.substr(1, s.size() - 2);
    }
    return s;
}

void SpotifyApiClient::setSpDc(const std::string& rawSpDc) {
    std::string norm = normalizeSpDc(rawSpDc);
    if (norm != spDc_) {
        spDc_ = norm;
        accessToken_.clear();
        tokenExpiryMs_ = 0;
        lastAuthFailMs_ = 0;
    }
}

std::string SpotifyApiClient::computeTotp(int64_t timestampSec, int& outVersion) {
    // Bundled TOTP secret v61 (same transformation algorithm as Lyricify-Lyrics-Helper)
    outVersion = 61;
    static constexpr std::array<uint8_t, 26> kCipher = {
        44, 55, 47, 42, 70, 40, 34, 114, 76, 74, 50, 111, 120,
        97, 75, 76, 94, 102, 43, 69, 49, 120, 118, 80, 64, 78
    };

    std::string decDigits;
    decDigits.reserve(kCipher.size() * 3);
    for (size_t i = 0; i < kCipher.size(); ++i) {
        uint8_t v = static_cast<uint8_t>(kCipher[i] ^ ((i % 33) + 9));
        decDigits += std::to_string(v);
    }

    // Secret bytes are UTF-8 ASCII digits converted to hex-decoded key (matching Spotify WebPlayer TOTP)
    std::vector<uint8_t> utf8Bytes(decDigits.begin(), decDigits.end());
    std::string hexStr = bytesToHexString(utf8Bytes);
    std::vector<uint8_t> keyBytes;
    keyBytes.reserve(hexStr.size() / 2);
    for (size_t i = 0; i + 1 < hexStr.size(); i += 2) {
        auto hexVal = [](char c) -> uint8_t {
            if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
            if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(c - 'a' + 10);
            if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(c - 'A' + 10);
            return 0;
        };
        keyBytes.push_back(static_cast<uint8_t>((hexVal(hexStr[i]) << 4) | hexVal(hexStr[i + 1])));
    }

    uint64_t counter = static_cast<uint64_t>(timestampSec / 30);
    uint8_t counterBe[8]{};
    for (int i = 7; i >= 0; --i) {
        counterBe[i] = static_cast<uint8_t>(counter & 0xFF);
        counter >>= 8;
    }

    uint8_t hash[20]{};
    if (hmacSha1HexOrRaw(keyBytes, counterBe, 8, hash).empty()) {
        return {};
    }

    int offset = hash[19] & 0x0F;
    uint32_t binCode =
        ((static_cast<uint32_t>(hash[offset]) & 0x7F) << 24) |
        ((static_cast<uint32_t>(hash[offset + 1]) & 0xFF) << 16) |
        ((static_cast<uint32_t>(hash[offset + 2]) & 0xFF) << 8) |
        (static_cast<uint32_t>(hash[offset + 3]) & 0xFF);

    char buf[8];
    std::snprintf(buf, sizeof(buf), "%06u", binCode % 1000000u);
    return std::string(buf);
}

bool SpotifyApiClient::ensureAccessToken() {
    if (spDc_.empty()) return false;
    int64_t nowMs = unixEpochMs();
    if (!accessToken_.empty() && nowMs + 60000 < tokenExpiryMs_) {
        return true;
    }
    // Back off 30s after a failed auth attempt to stay near-0% CPU
    if (lastAuthFailMs_ > 0 && nowMs - lastAuthFailMs_ < 30000) {
        return false;
    }

    int64_t serverSec = nowMs / 1000;
    auto stResp = providers::HttpClient::get(
        "https://open.spotify.com/api/server-time",
        {{"User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36"}},
        4000);
    if (stResp.ok()) {
        if (auto j = util::JsonValue::parse(stResp.body); j && j->isObject()) {
            if (const auto* sv = j->get("serverTime"); sv && sv->isNumber()) {
                serverSec = sv->asInt64(serverSec);
            }
        }
    }

    int ver = 61;
    std::string totp = computeTotp(serverSec, ver);
    std::string url =
        "https://open.spotify.com/api/token?reason=init&productType=web-player&totp=" +
        totp + "&totpServer=" + totp + "&totpVer=" + std::to_string(ver);

    std::map<std::string, std::string> headers = {
        {"Cookie", "sp_dc=" + spDc_},
        {"Referer", "https://open.spotify.com/"},
        {"Origin", "https://open.spotify.com"},
        {"App-Platform", "WebPlayer"},
        {"Accept", "application/json"},
        {"User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36"}
    };

    auto resp = providers::HttpClient::get(url, headers, 6000);
    if (!resp.ok()) {
        lastAuthFailMs_ = nowMs;
        return false;
    }

    auto parsed = util::JsonValue::parse(resp.body);
    if (!parsed || !parsed->isObject()) {
        lastAuthFailMs_ = nowMs;
        return false;
    }

    const auto* tok = parsed->get("accessToken");
    if (!tok || !tok->isString() || tok->asString().empty()) {
        lastAuthFailMs_ = nowMs;
        return false;
    }

    accessToken_ = tok->asString();
    tokenExpiryMs_ = parsed->get("accessTokenExpirationTimestampMs")
        ? parsed->get("accessTokenExpirationTimestampMs")->asInt64(nowMs + 3000000)
        : (nowMs + 3000000);
    lastAuthFailMs_ = 0;
    return true;
}

std::optional<SpotifyTrackState> SpotifyApiClient::pollCurrentlyPlaying() {
    if (!ensureAccessToken()) return std::nullopt;

    std::map<std::string, std::string> headers = {
        {"Authorization", "Bearer " + accessToken_},
        {"Accept", "application/json"},
        {"App-Platform", "WebPlayer"},
        {"Origin", "https://open.spotify.com"},
        {"Referer", "https://open.spotify.com/"}
    };

    auto resp = providers::HttpClient::get(
        "https://api.spotify.com/v1/me/player/currently-playing?additional_types=track",
        headers,
        5000);

    if (resp.statusCode == 204) {
        SpotifyTrackState idle;
        idle.active = false;
        return idle;
    }
    if (resp.statusCode == 401) {
        accessToken_.clear();
        return std::nullopt;
    }
    if (!resp.ok()) return std::nullopt;

    auto parsed = util::JsonValue::parse(resp.body);
    if (!parsed || !parsed->isObject()) return std::nullopt;
    const auto* item = parsed->get("item");
    if (!item || !item->isObject()) return std::nullopt;

    SpotifyTrackState st;
    st.active = true;
    st.isPlaying = parsed->get("is_playing") ? parsed->get("is_playing")->asBool(false) : false;
    st.positionMs = parsed->get("progress_ms") ? parsed->get("progress_ms")->asInt64(0) : 0;
    st.durationMs = item->get("duration_ms") ? item->get("duration_ms")->asInt64(0) : 0;
    st.trackId = item->get("id") ? item->get("id")->asString() : "";
    st.title = item->get("name") ? item->get("name")->asString() : "";

    if (const auto* artists = item->get("artists"); artists && artists->isArray()) {
        for (const auto& a : artists->asArray()) {
            if (const auto* n = a.get("name")) {
                if (!st.artist.empty()) st.artist += ", ";
                st.artist += n->asString();
            }
        }
    }

    if (const auto* alb = item->get("album"); alb && alb->isObject()) {
        if (const auto* an = alb->get("name")) st.album = an->asString();
        if (const auto* imgs = alb->get("images"); imgs && imgs->isArray() && !imgs->asArray().empty()) {
            // Pick smallest adequate cover (~300px or 64px) to minimize memory & bandwidth
            const auto& arr = imgs->asArray();
            const auto& chosen = arr.size() >= 2 ? arr[arr.size() - 2] : arr.back();
            if (const auto* u = chosen.get("url")) st.coverUrl = u->asString();
        }
    }

    return st;
}

std::optional<lyrics::LyricDocument> SpotifyApiClient::fetchTrackLyrics(const std::string& trackId) {
    if (trackId.empty() || !ensureAccessToken()) return std::nullopt;

    std::string url =
        "https://spclient.wg.spotify.com/color-lyrics/v2/track/" + trackId +
        "?format=json&market=from_token";

    std::map<std::string, std::string> headers = {
        {"Authorization", "Bearer " + accessToken_},
        {"App-Platform", "WebPlayer"},
        {"Accept", "application/json"},
        {"User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36"}
    };

    auto resp = providers::HttpClient::get(url, headers, 6000);
    if (!resp.ok()) return std::nullopt;

    auto parsed = util::JsonValue::parse(resp.body);
    if (!parsed || !parsed->isObject()) return std::nullopt;
    const auto* lyrObj = parsed->get("lyrics");
    if (!lyrObj || !lyrObj->isObject()) return std::nullopt;
    const auto* linesArr = lyrObj->get("lines");
    if (!linesArr || !linesArr->isArray()) return std::nullopt;

    lyrics::LyricDocument doc;
    doc.source = "spotify";
    for (const auto& item : linesArr->asArray()) {
        if (!item.isObject()) continue;
        std::string startStr = item.get("startTimeMs") ? item.get("startTimeMs")->asString() : "";
        std::string words = item.get("words") ? item.get("words")->asString() : "";
        if (startStr.empty()) continue;

        lyrics::LyricLine line;
        line.startMs = std::strtoll(startStr.c_str(), nullptr, 10);
        line.text = util::utf8ToWide(util::trim(words));
        doc.lines.push_back(std::move(line));
    }

    lyrics::finalizeDocument(doc);
    if (doc.empty()) return std::nullopt;
    return doc;
}

} // namespace lyricbar::media
