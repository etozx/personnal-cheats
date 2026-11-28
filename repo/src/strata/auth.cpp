#include "strata/auth.h"

#include "json/json.hpp"
#include "strata/mc.h"

#include <windows.h>
#include <winhttp.h>

#include <ctime>
#include <string>

using json = nlohmann::json;

namespace st {
namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

struct Url {
    std::wstring host;
    std::wstring path;
    bool secure = true;
};

Url splitUrl(const std::string& url) {
    Url out;
    std::string rest = url;
    if (rest.rfind("https://", 0) == 0) {
        rest = rest.substr(8);
        out.secure = true;
    } else if (rest.rfind("http://", 0) == 0) {
        rest = rest.substr(7);
        out.secure = false;
    }
    const size_t slash = rest.find('/');
    const std::string host = slash == std::string::npos ? rest : rest.substr(0, slash);
    const std::string path = slash == std::string::npos ? "/" : rest.substr(slash);
    out.host = widen(host);
    out.path = widen(path);
    return out;
}

bool httpRequest(const std::wstring& verb, const std::string& url, const std::wstring& contentType,
                 const std::string& body, std::string& response, std::string& err) {
    const Url target = splitUrl(url);

    HINTERNET session = WinHttpOpen(L"Strata/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        err = "WinHttpOpen failed";
        return false;
    }
    WinHttpSetTimeouts(session, 15000, 15000, 30000, 60000);

    HINTERNET connection = WinHttpConnect(session, target.host.c_str(), target.secure ? INTERNET_DEFAULT_HTTPS_PORT
                                                                                       : INTERNET_DEFAULT_HTTP_PORT,
                                          0);
    if (!connection) {
        err = "could not reach " + std::string(target.host.begin(), target.host.end());
        WinHttpCloseHandle(session);
        return false;
    }

    HINTERNET request = WinHttpOpenRequest(connection, verb.c_str(), target.path.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           target.secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request) {
        err = "WinHttpOpenRequest failed";
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        return false;
    }

    if (!contentType.empty()) {
        WinHttpAddRequestHeaders(request, (L"Content-Type: " + contentType).c_str(), static_cast<DWORD>(-1),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }
    WinHttpAddRequestHeaders(request, L"Accept: application/json", static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);
    WinHttpAddRequestHeaders(request, L"User-Agent: Strata/1.0", static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);

    const BOOL sent = WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                         body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.c_str()),
                                         static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
    if (!sent || !WinHttpReceiveResponse(request, nullptr)) {
        err = "network request failed (error " + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        return false;
    }

    DWORD status = 0;
    DWORD size = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);

    response.clear();
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available) || available == 0) break;
        std::string chunk(available, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request, chunk.data(), available, &read) || read == 0) break;
        chunk.resize(read);
        response += chunk;
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);

    if (status < 200 || status >= 300) {
        err = "HTTP " + std::to_string(status) + ": " + response.substr(0, 300);
        return false;
    }
    return true;
}

std::string formEncode(const std::string& value) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : value) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

const char* kOauthBase = "https://login.microsoftonline.com/consumers/oauth2/v2.0";

std::string clientId() {
    return settings().clientId.empty() ? "00000000402b5328" : settings().clientId;
}

} // namespace

bool startDeviceCode(DeviceCode& out, std::string& err) {
    const std::string body = "client_id=" + formEncode(clientId()) + "&scope=" + formEncode("XboxLive.signin offline_access");
    std::string response;
    if (!httpRequest(L"POST", std::string(kOauthBase) + "/devicecode", L"application/x-www-form-urlencoded", body,
                     response, err)) {
        return false;
    }
    try {
        const json doc = json::parse(response);
        out.deviceCode = doc.value("device_code", "");
        out.userCode = doc.value("user_code", "");
        out.verificationUri = doc.value("verification_uri", "https://microsoft.com/link");
        out.message = doc.value("message", "");
        out.interval = doc.value("interval", 5);
        out.expiresIn = doc.value("expires_in", 900);
    } catch (const std::exception& e) {
        err = std::string("could not read the device code response: ") + e.what();
        return false;
    }
    if (out.deviceCode.empty() || out.userCode.empty()) {
        err = "the sign-in service returned an empty code";
        return false;
    }
    return true;
}

PollResult pollDeviceCode(const DeviceCode& code, std::string& msToken, std::string& err) {
    const std::string body = "grant_type=" + formEncode("urn:ietf:params:oauth:grant-type:device_code") +
                             "&client_id=" + formEncode(clientId()) + "&device_code=" + formEncode(code.deviceCode);
    std::string response;
    const bool ok = httpRequest(L"POST", std::string(kOauthBase) + "/token", L"application/x-www-form-urlencoded", body,
                                response, err);
    json doc;
    try {
        doc = json::parse(response);
    } catch (...) {
        if (!ok) return PollResult::Error;
        err = "the sign-in service sent an unreadable response";
        return PollResult::Error;
    }

    if (ok && doc.contains("access_token")) {
        msToken = doc["access_token"].get<std::string>();
        return PollResult::Success;
    }
    const std::string error = doc.value("error", "");
    if (error == "authorization_pending") return PollResult::Pending;
    if (error == "slow_down") return PollResult::SlowDown;
    if (error == "expired_token") {
        err = "the code expired - start the sign-in again";
        return PollResult::Error;
    }
    if (error == "authorization_declined") {
        err = "sign-in was declined";
        return PollResult::Error;
    }
    if (!err.empty()) return PollResult::Error;
    err = doc.value("error_description", "sign-in failed");
    return PollResult::Error;
}

bool finishSignIn(const std::string& msToken, std::string& err) {
    // 1. Xbox Live.
    json xblBody = {{"Properties",
                     {{"AuthMethod", "RPS"},
                      {"SiteName", "user.auth.xboxlive.com"},
                      {"RpsTicket", "d=" + msToken}}},
                    {"RelyingParty", "http://auth.xboxlive.com"},
                    {"TokenType", "JWT"}};
    std::string response;
    if (!httpRequest(L"POST", "https://user.auth.xboxlive.com/user/authenticate", L"application/json",
                     xblBody.dump(), response, err)) {
        return false;
    }
    std::string xblToken;
    std::string uhs;
    try {
        const json doc = json::parse(response);
        xblToken = doc.value("Token", "");
        uhs = doc["DisplayClaims"]["xui"][0].value("uhs", "");
    } catch (const std::exception& e) {
        err = std::string("Xbox Live response was unreadable: ") + e.what();
        return false;
    }
    if (xblToken.empty() || uhs.empty()) {
        err = "Xbox Live did not return a token";
        return false;
    }

    // 2. XSTS.
    json xstsBody = {{"Properties", {{"SandboxId", "RETAIL"}, {"UserTokens", json::array({xblToken})}}},
                     {"RelyingParty", "rp://api.minecraftservices.com/"},
                     {"TokenType", "JWT"}};
    if (!httpRequest(L"POST", "https://xsts.auth.xboxlive.com/xsts/authorize", L"application/json", xstsBody.dump(),
                     response, err)) {
        return false;
    }
    std::string xstsToken;
    try {
        const json doc = json::parse(response);
        xstsToken = doc.value("Token", "");
        if (doc.contains("XErr")) {
            const long long xerr = doc["XErr"].get<long long>();
            if (xerr == 2148916233) err = "This Microsoft account has no Xbox profile - create one at xbox.com";
            else if (xerr == 2148916235) err = "Xbox Live is not available in this country";
            else if (xerr == 2148916238) err = "This is a child account and needs to be added to a Microsoft family";
            else err = "Xbox Live refused the sign-in (XErr " + std::to_string(xerr) + ")";
            return false;
        }
    } catch (const std::exception& e) {
        err = std::string("XSTS response was unreadable: ") + e.what();
        return false;
    }
    if (xstsToken.empty()) {
        err = "XSTS did not return a token";
        return false;
    }

    // 3. Minecraft.
    json mcBody = {{"identityToken", "XBL3.0 x=" + uhs + ";" + xstsToken}};
    if (!httpRequest(L"POST", "https://api.minecraftservices.com/authentication/login_with_xbox", L"application/json",
                     mcBody.dump(), response, err)) {
        return false;
    }
    std::string mcToken;
    try {
        const json doc = json::parse(response);
        mcToken = doc.value("access_token", "");
    } catch (const std::exception& e) {
        err = std::string("Minecraft login response was unreadable: ") + e.what();
        return false;
    }
    if (mcToken.empty()) {
        err = "Minecraft did not return a session token";
        return false;
    }

    // 4. Profile (name + uuid).
    std::string profileResponse;
    const Url profile = splitUrl("https://api.minecraftservices.com/minecraft/profile");
    HINTERNET session = WinHttpOpen(L"Strata/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        err = "WinHttpOpen failed";
        return false;
    }
    HINTERNET connection = WinHttpConnect(session, profile.host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", profile.path.c_str(), nullptr,
                                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                        WINHTTP_FLAG_SECURE)
                                   : nullptr;
    bool profileOk = false;
    if (request) {
        const std::wstring authHeader = L"Authorization: Bearer " + widen(mcToken);
        WinHttpAddRequestHeaders(request, authHeader.c_str(), static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);
        WinHttpAddRequestHeaders(request, L"Accept: application/json", static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);
        if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            for (;;) {
                DWORD available = 0;
                if (!WinHttpQueryDataAvailable(request, &available) || available == 0) break;
                std::string chunk(available, '\0');
                DWORD read = 0;
                if (!WinHttpReadData(request, chunk.data(), available, &read) || read == 0) break;
                chunk.resize(read);
                profileResponse += chunk;
            }
            profileOk = true;
        }
    }
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);

    if (!profileOk) {
        err = "could not read the Minecraft profile";
        return false;
    }
    try {
        const json doc = json::parse(profileResponse);
        settings().userName = doc.value("name", settings().userName);
        const std::string id = doc.value("id", "");
        if (!id.empty()) settings().uuid = id;
    } catch (const std::exception& e) {
        err = std::string("profile response was unreadable: ") + e.what();
        return false;
    }

    settings().accessToken = mcToken;
    settings().tokenExpiry = static_cast<long long>(std::time(nullptr)) + 23 * 3600;
    settings().sessionKind = "microsoft";
    saveSettings();
    return true;
}

bool hasLiveSession() {
    return !settings().accessToken.empty() &&
           settings().tokenExpiry > static_cast<long long>(std::time(nullptr)) + 300;
}

} // namespace st
