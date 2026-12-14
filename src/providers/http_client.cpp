#include "providers/http_client.hpp"

#include "util/text.hpp"

#include <windows.h>
#include <winhttp.h>

#include <vector>

namespace lyricbar::providers {

namespace {

HttpResponse sendRequest(
    const wchar_t* method,
    std::string_view urlUtf8,
    std::string_view body,
    std::string_view contentType,
    const std::map<std::string, std::string>& headers,
    int timeoutMs) {
    HttpResponse resp;
    std::wstring urlW = util::utf8ToWide(urlUtf8);
    if (urlW.empty()) return resp;

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path));

    if (!WinHttpCrackUrl(urlW.c_str(), static_cast<DWORD>(urlW.size()), 0, &uc)) {
        return resp;
    }

    HINTERNET hSession = WinHttpOpen(
        L"LyricBar/0.1 (Windows NT 10.0; Win64; x64)",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) return resp;

    WinHttpSetTimeouts(hSession, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(hSession, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return resp;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        method,
        path,
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    std::wstring headerBlock;
    if (!contentType.empty() && !body.empty()) {
        headerBlock += L"Content-Type: " + util::utf8ToWide(contentType) + L"\r\n";
    }
    for (const auto& [k, v] : headers) {
        headerBlock += util::utf8ToWide(k) + L": " + util::utf8ToWide(v) + L"\r\n";
    }
    if (!headerBlock.empty()) {
        WinHttpAddRequestHeaders(
            hRequest,
            headerBlock.c_str(),
            static_cast<DWORD>(headerBlock.size()),
            WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    BOOL sent = WinHttpSendRequest(
        hRequest,
        WINHTTP_NO_ADDITIONAL_HEADERS,
        0,
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0);

    if (sent && WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        if (WinHttpQueryHeaders(
                hRequest,
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX,
                &statusCode,
                &statusSize,
                WINHTTP_NO_HEADER_INDEX)) {
            resp.statusCode = static_cast<int>(statusCode);
        }

        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
            size_t oldSize = resp.body.size();
            resp.body.resize(oldSize + avail);
            DWORD read = 0;
            if (!WinHttpReadData(hRequest, resp.body.data() + oldSize, avail, &read)) {
                resp.body.resize(oldSize);
                break;
            }
            resp.body.resize(oldSize + read);
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return resp;
}

} // namespace

HttpResponse HttpClient::get(
    std::string_view url,
    const std::map<std::string, std::string>& headers,
    int timeoutMs) {
    return sendRequest(L"GET", url, {}, {}, headers, timeoutMs);
}

HttpResponse HttpClient::post(
    std::string_view url,
    std::string_view body,
    std::string_view contentType,
    const std::map<std::string, std::string>& headers,
    int timeoutMs) {
    return sendRequest(L"POST", url, body, contentType, headers, timeoutMs);
}

} // namespace lyricbar::providers
