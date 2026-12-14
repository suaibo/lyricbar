#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace lyricbar::providers {

struct HttpResponse {
    int statusCode = 0;
    std::string body;
    bool ok() const { return statusCode >= 200 && statusCode < 300; }
};

class HttpClient {
public:
    static HttpResponse get(
        std::string_view url,
        const std::map<std::string, std::string>& headers = {},
        int timeoutMs = 8000);

    static HttpResponse post(
        std::string_view url,
        std::string_view body,
        std::string_view contentType = "application/json",
        const std::map<std::string, std::string>& headers = {},
        int timeoutMs = 8000);
};

} // namespace lyricbar::providers
