#pragma once

#include <string>

namespace st {

// Microsoft sign-in, same chain Lunar and every third-party launcher uses:
// MSA OAuth (device code) -> Xbox Live -> XSTS -> Minecraft login -> profile.
struct DeviceCode {
    std::string deviceCode;
    std::string userCode;
    std::string verificationUri;
    std::string message;
    int interval = 5;
    int expiresIn = 900;
};

bool startDeviceCode(DeviceCode& out, std::string& err);

enum class PollResult { Pending, SlowDown, Success, Error };

// Polls the token endpoint once. `msToken` is filled on Success.
PollResult pollDeviceCode(const DeviceCode& code, std::string& msToken, std::string& err);

// Exchanges the Microsoft token for a Minecraft session and stores name/uuid/token.
bool finishSignIn(const std::string& msToken, std::string& err);

// True when the stored Minecraft token still has more than five minutes left.
bool hasLiveSession();

} // namespace st
