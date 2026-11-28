#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace st {

struct Settings {
    std::string mcDir;
    std::string userName = "Player";
    std::string uuid;
    std::string javaPath;
    int memoryMb = 4096;
    bool injectClient = true;

    // Microsoft session (empty = offline). The token is a Minecraft session
    // token; it is what lets the game join online servers like Donut SMP.
    std::string accessToken;
    std::string sessionKind = "offline";
    long long tokenExpiry = 0;
    std::string clientId;
};

Settings& settings();
void loadSettings();
void saveSettings();
std::string appDataDir();
std::string defaultMcDir();
std::string logPath();

struct Installation {
    std::string id;        // version folder id, e.g. strata-1.21.11
    std::string display;   // "Strata 1.21.11"
    std::string mcVersion; // "1.21.11"
    std::string loader;    // "Fabric 0.19.3" or empty
    std::string base;      // inheritsFrom target
    std::string jarPath;
    int memoryMb = 0;      // 0 = use settings default
};

std::vector<std::string> listVersionIds();
std::string pickBaseVersion();
bool createInstallation(const std::string& base, Installation& out, std::string& err);
std::vector<Installation> strataInstallations();
bool removeInstallation(const Installation& ins, std::string& err);
bool installationHealthy(const Installation& ins, std::string& why);

std::string detectJava(std::string& source);

// Downloads a Java 21 runtime into %APPDATA%\Strata\jre when none is usable.
bool ensureRuntime(std::string& err);

// Reads the official launcher's stored profile (name + uuid only, never a token)
// so a direct launch keeps the same player data as the real account.
bool detectAccount(std::string& name, std::string& uuid);

// Per-installation game directory: its own mods/config, linked saves and packs.
std::string gameDirFor(const Installation& ins);

struct LaunchPlan {
    std::string command;   // full command line (quoted)
    std::string javaPath;
    std::string mainClass;
    int libraryCount = 0;
    int nativeJars = 0;
    std::vector<std::string> warnings;
};

bool buildPlan(const Installation& ins, LaunchPlan& plan, std::string& err);
bool spawnGame(const Installation& ins, LaunchPlan& plan, DWORD& pid, std::string& err);
bool injectClient(DWORD pid, std::string& err);
bool gameRunning(DWORD pid);
// True once the process owns a visible top-level window (the GLFW game window).
bool gameWindowReady(DWORD pid);
void stopGame(DWORD pid);

} // namespace st
