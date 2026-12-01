#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <commdlg.h>

#include <atomic>
#include <cctype>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <deque>
#include <fstream>
#include <set>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

#include "imgui.h"
#include "imgui_internal.h"  // DisabledStackSize, so a disabled button shows no hover
#include "imgui_impl_opengl3.h"
#include "imgui_impl_win32.h"

#include "injector/inject.h"
#include "shared/gl/aurora.h"
#include "shared/gl/gl.h"
#include "shared/log.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"
#include "shared/ui/widgets.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

using vp::theme::alpha;
// Injector palette: blood to rose on flat near-black. Local so the in-game menu
// keeps its own theme.
constexpr ImU32 kAccent = IM_COL32(186, 26, 54, 255);
constexpr ImU32 kAccentAlt = IM_COL32(255, 92, 138, 255);
constexpr ImU32 kAccentMint = IM_COL32(110, 226, 180, 255);
constexpr ImU32 kAccentPink = IM_COL32(255, 132, 190, 255);
using vp::theme::kDanger;
using vp::theme::kPanelLine;
using vp::theme::kText;
using vp::theme::kTextDim;
using vp::theme::kTextFaint;

// ---------------------------------------------------------------- GL context
typedef HGLRC(WINAPI* PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int*);
typedef BOOL(WINAPI* PFN_wglSwapIntervalEXT)(int);

constexpr int kWGL_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
constexpr int kWGL_CONTEXT_MINOR_VERSION_ARB = 0x2092;
constexpr int kWGL_CONTEXT_PROFILE_MASK_ARB = 0x9126;
constexpr int kWGL_CONTEXT_CORE_PROFILE_BIT_ARB = 0x00000001;

HGLRC createContext(HWND window) {
    HDC dc = GetDC(window);
    PIXELFORMATDESCRIPTOR descriptor{};
    descriptor.nSize = sizeof(descriptor);
    descriptor.nVersion = 1;
    descriptor.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    descriptor.iPixelType = PFD_TYPE_RGBA;
    descriptor.cColorBits = 32;
    descriptor.cAlphaBits = 8;
    descriptor.cDepthBits = 24;
    descriptor.iLayerType = PFD_MAIN_PLANE;

    const int format = ChoosePixelFormat(dc, &descriptor);
    if (format == 0) {
        return nullptr;
    }
    SetPixelFormat(dc, format, &descriptor);

    HGLRC legacy = wglCreateContext(dc);
    if (!legacy) {
        return nullptr;
    }
    wglMakeCurrent(dc, legacy);

    auto createAttribs =
        reinterpret_cast<PFN_wglCreateContextAttribsARB>(wglGetProcAddress("wglCreateContextAttribsARB"));
    if (createAttribs) {
        const int attribs[] = {kWGL_CONTEXT_MAJOR_VERSION_ARB,
                               3,
                               kWGL_CONTEXT_MINOR_VERSION_ARB,
                               3,
                               kWGL_CONTEXT_PROFILE_MASK_ARB,
                               kWGL_CONTEXT_CORE_PROFILE_BIT_ARB,
                               0};
        HGLRC core = createAttribs(dc, nullptr, attribs);
        if (core) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(legacy);
            wglMakeCurrent(dc, core);
            if (auto swapInterval =
                    reinterpret_cast<PFN_wglSwapIntervalEXT>(wglGetProcAddress("wglSwapIntervalEXT"))) {
                swapInterval(1);
            }
            return core;
        }
    }
    return legacy;
}

// ------------------------------------------------------------------- window
constexpr int kWindowWidth = 1120;
constexpr int kWindowHeight = 640;
constexpr float kTitleBar = 44.0f;
constexpr float kRailWidth = 200.0f;
constexpr float kSideWidth = 320.0f;
constexpr float kFooter = 44.0f;

enum class Phase { Idle, Scanning, Injecting, Done, Failed };

std::atomic<int> g_phase{static_cast<int>(Phase::Idle)};
std::mutex g_messageMutex;
std::string g_message = "ready when you are";
std::string g_processLine = "no java process detected yet";
std::wstring g_dllPath;
std::thread g_worker;
bool g_workerRunning = false;

void setMessage(const std::string& text) {
    std::lock_guard lock(g_messageMutex);
    g_message = text;
}

std::string message() {
    std::lock_guard lock(g_messageMutex);
    return g_message;
}

// ---------------------------------------------------------------- settings
// Loader preferences, kept apart from the client's config in loader.ini.
struct LoaderSettings {
    bool autoInject = false;        // inject as soon as a game is detected
    bool closeAfterInject = false;  // quit the loader after a successful injection
    bool animatedBackground = false; // the aurora shader; off by default (calm look, less GPU)
    std::wstring customDll;         // empty = the DLL next to the loader
    std::string key;                // licence key, stored now, verified later
};
LoaderSettings g_settings;

std::wstring vesperFolder() {
    wchar_t* localAppData = nullptr;
    std::wstring folder = L".";
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, reinterpret_cast<PWSTR*>(&localAppData)))) {
        folder = std::wstring(localAppData) + L"\\Vesper";
        CoTaskMemFree(localAppData);
    }
    CreateDirectoryW(folder.c_str(), nullptr);
    return folder;
}

std::string narrowPath(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size > 0 ? size - 1 : 0), '\0');
    if (size > 1) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(static_cast<size_t>(size > 0 ? size - 1 : 0), L'\0');
    if (size > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    return out;
}

void loadSettings() {
    std::ifstream file(std::filesystem::path(vesperFolder() + L"\\loader.ini"));
    std::string line;
    while (std::getline(file, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        if (key == "autoInject") g_settings.autoInject = value == "1";
        else if (key == "closeAfterInject") g_settings.closeAfterInject = value == "1";
        else if (key == "animatedBackground") g_settings.animatedBackground = value == "1";
        else if (key == "dll") g_settings.customDll = widen(value);
        else if (key == "key") g_settings.key = value;
    }
}

void saveSettings() {
    std::ofstream file(std::filesystem::path(vesperFolder() + L"\\loader.ini"));
    file << "autoInject=" << (g_settings.autoInject ? 1 : 0) << "\n";
    file << "closeAfterInject=" << (g_settings.closeAfterInject ? 1 : 0) << "\n";
    file << "animatedBackground=" << (g_settings.animatedBackground ? 1 : 0) << "\n";
    file << "dll=" << narrowPath(g_settings.customDll) << "\n";
    file << "key=" << g_settings.key << "\n";
}

std::wstring activeDll() { return g_settings.customDll.empty() ? g_dllPath : g_settings.customDll; }

bool fileExists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// "built 14:02, 24 Nov" from the DLL's last write time.
std::string fileStamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return "not found";
    FILETIME local{};
    SYSTEMTIME time{};
    FileTimeToLocalFileTime(&data.ftLastWriteTime, &local);
    FileTimeToSystemTime(&local, &time);
    static const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char text[48];
    snprintf(text, sizeof(text), "built %02d:%02d, %d %s", time.wHour, time.wMinute, time.wDay,
             kMonths[(time.wMonth + 11) % 12]);
    return text;
}

bool browseForDll(HWND owner) {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Client DLL (*.dll)\0*.dll\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) return false;
    g_settings.customDll = file;
    saveSettings();
    return true;
}

void openPath(const std::wstring& path) { ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

// ---------------------------------------------------------------- activity
std::deque<std::string> g_activity;  // newest first, guarded by g_messageMutex

void logActivity(const std::string& text) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char stamp[16];
    std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &local);
    std::lock_guard lock(g_messageMutex);
    g_activity.push_front(std::string(stamp) + "  " + text);
    while (g_activity.size() > 40) g_activity.pop_back();
}

std::vector<std::string> activity() {
    std::lock_guard lock(g_messageMutex);
    return {g_activity.begin(), g_activity.end()};
}

std::string lowerText(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

long long fileTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    ULARGE_INTEGER value{};
    value.LowPart = data.ftLastWriteTime.dwLowDateTime;
    value.HighPart = data.ftLastWriteTime.dwHighDateTime;
    return static_cast<long long>((value.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

std::string shortDate(long long when) {
    if (when <= 0) return "";
    const std::time_t t = static_cast<std::time_t>(when);
    std::tm local{};
    localtime_s(&local, &t);
    char text[32];
    std::strftime(text, sizeof(text), "%d %b, %H:%M", &local);
    return text;
}

std::wstring minecraftFolder() {
    wchar_t* roaming = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
        folder = std::wstring(roaming) + L"\\.minecraft";
        CoTaskMemFree(roaming);
    }
    return folder;
}

std::wstring downloadsFolder() {
    wchar_t* path = nullptr;
    std::wstring out;
    // {374DE290-123F-4565-9164-39C4925E467B} = FOLDERID_Downloads
    GUID id = {0x374DE290, 0x123F, 0x4565, {0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7B}};
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) {
        out = path;
        CoTaskMemFree(path);
    }
    return out;
}

// All mods folders worth checking: vanilla .minecraft/mods plus every per-
// profile mods folder under the (removed) strata layout, in case the user
// kept it. Returns absolute wide paths.
std::vector<std::wstring> modsFolders() {
    std::vector<std::wstring> dirs;
    const std::wstring mc = minecraftFolder();
    if (mc.empty()) return dirs;
    dirs.push_back(mc + L"\\mods");
    std::error_code ec;
    for (std::filesystem::directory_iterator it(mc + L"\\strata", ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec)) dirs.push_back(it->path().wstring() + L"\\mods");
    }
    return dirs;
}

// List every .jar in a folder (optional prefix filter). Returned newest-first.
std::vector<std::wstring> listJars(const std::wstring& dir, const wchar_t* prefix = nullptr) {
    std::vector<std::pair<long long, std::wstring>> found;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::wstring name = it->path().filename().wstring();
        if (prefix && name.rfind(prefix, 0) != 0) continue;
        if (name.size() < 4 || name.compare(name.size() - 4, 4, L".jar") != 0) continue;
        found.emplace_back(fileTime(it->path().wstring()), it->path().wstring());
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<std::wstring> out;
    for (auto& [t, path] : found) out.push_back(std::move(path));
    return out;
}

// ---------------------------------------------------------------- features
// Read-only view of the client's config.ini: the client owns that file, the
// loader never writes it.
struct ModuleInfo {
    const char* key;  // prefix in config.ini
    const char* name;
    const char* category;
    const char* description;
};
constexpr ModuleInfo kModules[] = {
    {"killaura", "KillAura", "Combat", "Attacks nearby players with snapped rotations"},
    {"aimassist", "AimAssist", "Combat", "Eases your view onto the nearest target in a cone"},
    {"reach", "Reach", "Combat", "Attacks past the client's 3.0 reach gate"},
    {"totem", "AutoTotem", "Combat", "Keeps a totem in the offhand"},
    {"spear", "SpearMacro", "Combat", "Holds your weapon slot while a target is in reach"},
    {"mace", "MaceSmash", "Combat", "Swaps to the mace and smashes on impact"},
    {"flight", "Flight", "Movement", "Hover; jump / sneak to rise and sink"},
    {"nofall", "NoFall", "Movement", "Cancels fall damage"},
    {"esp", "ESP", "Render", "Player boxes, health, names and tracers"},
    {"finder", "ItemFinder", "Render", "Finds drops, containers, frames and stands"},
    {"freecam", "Freecam", "Render", "Detached camera for recording"},
    {"hider", "NameProtect", "Render", "Covers nametags for streaming"},
    {"xray", "XRay", "Render", "Ores through walls, optional cave filter"},
    {"blockesp", "BlockESP", "Render", "Highlights chosen blocks through walls"},
    {"autotool", "AutoTool", "Player", "Switches to the fastest tool while mining"},
    {"fastplace", "FastPlace", "Player", "Place or use once per tick while held"},
    {"afk", "AntiAFK", "Player", "Swings, micro-rotates and hops to stay active"},
    {"autoarmor", "AutoArmor", "Player", "Equips the best armour in your inventory"},
    {"scaffold", "Scaffold", "World", "Places the held block under your feet"},
    {"schematic", "Schematic", "World", "Wireframe blueprint to build by hand"},
    {"basefinder", "BaseFinder", "World", "Scores chunks by player-placed evidence"},
    {"lightfinder", "LightFinder", "World", "Player-placed light underground"},
    {"spawnerfinder", "SpawnerFinder", "World", "Spawner piles through walls"},
    {"amethystfinder", "AmethystFinder", "World", "Amethyst clusters under bases"},
    {"signfinder", "SignFinder", "World", "Placed signs underground"},
    {"trackerfinder", "TrackerFinder", "World", "SignalSMP tracker structures"},
};
constexpr int kModuleCount = static_cast<int>(sizeof(kModules) / sizeof(kModules[0]));

struct ModuleState {
    bool known = false;
    bool enabled = false;
    int settings = 0;
    int bind = 0;
};
ModuleState g_moduleState[kModuleCount];
bool g_configFound = false;
long long g_configTime = 0;
double g_configRead = -100.0;

void readClientConfig() {
    for (auto& state : g_moduleState) state = ModuleState{};
    const std::wstring path = vesperFolder() + L"\\config.ini";
    std::ifstream file{std::filesystem::path(path)};
    g_configFound = file.good();
    g_configTime = fileTime(path);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        const size_t dot = line.find('.');
        if (eq == std::string::npos || dot == std::string::npos || dot > eq) continue;
        const std::string prefix = line.substr(0, dot);
        const std::string field = line.substr(dot + 1, eq - dot - 1);
        const std::string value = line.substr(eq + 1);
        for (int i = 0; i < kModuleCount; ++i) {
            if (prefix == "bind" && lowerText(field) == lowerText(kModules[i].name)) {
                g_moduleState[i].bind = std::atoi(value.c_str());
            } else if (prefix == kModules[i].key) {
                g_moduleState[i].known = true;
                if (field == "enabled") g_moduleState[i].enabled = value == "1";
                else ++g_moduleState[i].settings;
            }
        }
    }
}

// Rewrite one key=value in config.ini. If the key isn't present the line is
// appended. Caller passes the full key (e.g. "esp.enabled"). The running DLL
// polls mtime once a second and will pick the change up on its own.
bool writeConfigValue(const std::string& key, const std::string& value) {
    const std::wstring path = vesperFolder() + L"\\config.ini";
    std::ifstream in{std::filesystem::path(path)};
    std::vector<std::string> lines;
    std::string line;
    bool replaced = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq != std::string::npos && line.substr(0, eq) == key) {
            lines.push_back(key + "=" + value);
            replaced = true;
        } else {
            lines.push_back(line);
        }
    }
    in.close();
    if (!replaced) lines.push_back(key + "=" + value);
    std::ofstream out{std::filesystem::path(path), std::ios::binary | std::ios::trunc};
    if (!out) return false;
    for (const auto& l : lines) out << l << "\n";
    return true;
}

std::string keyName(int vk) {
    if (vk <= 0) return "";
    UINT scan = MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    switch (vk) {  // extended keys need the extended bit for a readable name
    case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME: case VK_INSERT: case VK_DELETE:
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: scan |= 0x100; break;
    default: break;
    }
    char name[64] = {};
    if (GetKeyNameTextA(static_cast<LONG>(scan << 16), name, sizeof(name)) > 0) return name;
    return "key " + std::to_string(vk);
}

// ---------------------------------------------------------------- update log
struct Change {
    int kind;  // 0 new, 1 fix, 2 ui
    const char* text;
};
struct Release {
    const char* version;
    const char* date;
    const char* title;
    std::vector<Change> changes;
};

const std::vector<Release>& releases() {
    static const std::vector<Release> list = {
        {"v2.1", "28 Nov", "Loader sections",
         {{0, "Features section: every module, on/off state, settings count and key bind from config.ini"},
          {0, "Update log section (this page)"},
          {0, "Audit log: JVM crash dumps, Minecraft crash reports and client errors with explanations"},
          {2, "Redesigned loader: stepper, status ring, keycap footer, cleaner cards"},
          {1, "Separators no longer show as garbled characters"}}},
        {"v2.0", "28 Nov", "Rotations and the loader splash",
         {{1, "Rotations converge on target; Reach uses the interaction manager"},
          {0, "Loader splash screen, licence key field and window icon"},
          {2, "Esper restyle; ESP focus caps"}}},
        {"v1.9", "27 Nov", "Freecam, finders and new movement",
         {{0, "NoFall module"},
          {0, "MaceSmash settings"},
          {0, "Freecam: mouse look, hidden stand, speed wheel, camera restore"},
          {0, "Finders: type-aware scoring, depth bonus, detailed labels"},
          {1, "Finders: withheld chunks read as unknown, not sparse"},
          {1, "NoFall reads velocity from resolved field ids"},
          {1, "SpearMacro: slot-scan locals freed, nearest enemy order fixed"},
          {1, "SpawnerFinder: balanced JNI frame per entity"},
          {2, "Menu key moved to PAGE UP for freecam; ClickGUI split highlight repaired"}}},
        {"v1.8", "26 Nov", "Combat and world finders",
         {{0, "KillAura with sorted targets and silent rotations"},
          {0, "AimAssist with FOV-gated smoothed lock"},
          {0, "AutoArmor, SpearMacro"},
          {0, "XRay with cave filter, BaseFinder with probability overlay"},
          {0, "Spawner, Light, Amethyst, Sign and Tracker finders"},
          {2, "ClickGUI taller rows; loader card depth and rail gradient"},
          {1, "Accent buttons: flat gradient and invisible sheen fixed"}}},
    };
    return list;
}

// ---------------------------------------------------------------- audit log
enum class Severity { Crash, Error, Warning };

struct AuditEntry {
    Severity severity = Severity::Error;
    long long when = 0;        // for sorting
    std::string stamp;         // what to show as the time
    std::string source;        // "JVM crash", "Crash report", "client.log"...
    std::string title;
    std::string detail;        // the line that says what failed
    std::string frame;         // where it failed, when known
    std::vector<std::string> trace;
    std::wstring file;
    int count = 1;

    // Context extracted from the crash report, when present.
    std::string jre;           // "JRE version: ..." line (first few words)
    std::string host;          // CPU, cores, RAM, OS build
    std::string gpu;           // first video driver DLL mentioned, with a "likely driver" guess
    std::string elapsed;       // how long the game had been running when it died
    std::string memory;        // -Xmx, java heap
    std::string thread;        // the thread name that crashed
    std::vector<std::string> mods;  // Fabric mods listed in a crash report
};

struct Explanation {
    const char* what;
    const char* why;
    const char* fix;
};

std::vector<AuditEntry> g_audit;
double g_auditScan = -100.0;

std::vector<std::wstring> newestFiles(const std::wstring& dir, const wchar_t* prefix, const wchar_t* ext, size_t limit) {
    std::vector<std::pair<long long, std::wstring>> found;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::wstring name = it->path().filename().wstring();
        if (name.rfind(prefix, 0) != 0 || name.size() < wcslen(ext) ||
            name.compare(name.size() - wcslen(ext), wcslen(ext), ext) != 0) {
            continue;
        }
        found.emplace_back(fileTime(it->path().wstring()), it->path().wstring());
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<std::wstring> out;
    for (size_t i = 0; i < found.size() && i < limit; ++i) out.push_back(found[i].second);
    return out;
}

std::string trimmed(std::string text) {
    while (!text.empty() && (text.back() == '\r' || text.back() == ' ' || text.back() == '\t')) text.pop_back();
    size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t' || text[start] == '#')) ++start;
    return text.substr(start);
}

// Best-effort "which driver is this DLL from" guess by substring match.
std::string driverVendor(const std::string& line) {
    const std::string lower = lowerText(line);
    if (lower.find("ig9icd") != std::string::npos || lower.find("ig75icd") != std::string::npos ||
        lower.find("ig7icd") != std::string::npos || lower.find("igxelpicd") != std::string::npos ||
        lower.find("igdrcl") != std::string::npos) return "Intel iGPU driver";
    if (lower.find("nvoglv") != std::string::npos || lower.find("nvwgf2") != std::string::npos ||
        lower.find("nvapi") != std::string::npos) return "NVIDIA driver";
    if (lower.find("atio6axx") != std::string::npos || lower.find("amdxc") != std::string::npos ||
        lower.find("amdvlk") != std::string::npos || lower.find("atidxx") != std::string::npos) return "AMD driver";
    if (lower.find("opengl32") != std::string::npos) return "Windows OpenGL dispatcher";
    return {};
}

// hs_err_pid*.log: written by the JVM itself when native code crashes the game.
void scanJvmCrash(const std::wstring& path) {
    std::ifstream file{std::filesystem::path(path)};
    AuditEntry entry;
    entry.severity = Severity::Crash;
    entry.source = "JVM crash";
    entry.file = path;
    entry.when = fileTime(path);
    entry.stamp = shortDate(entry.when);
    std::string line;
    bool frameNext = false;
    bool inFrames = false;
    for (int n = 0; n < 400 && std::getline(file, line); ++n) {
        const std::string clean = trimmed(line);
        if (frameNext && !clean.empty()) {
            entry.frame = clean;
            frameNext = false;
        } else if (entry.detail.empty() && line.rfind("#", 0) == 0 &&
                   (clean.find("EXCEPTION_") != std::string::npos || clean.find("SIG") == 0 ||
                    clean.find("insufficient memory") != std::string::npos ||
                    clean.find("Internal Error") != std::string::npos)) {
            entry.detail = clean;
        } else if (clean.rfind("Problematic frame:", 0) == 0) {
            frameNext = true;
        } else if (clean.rfind("JRE version:", 0) == 0) {
            entry.trace.push_back(clean);
            if (entry.jre.empty()) {
                // Just the build string, no decorations.
                const size_t open = clean.find('(');
                entry.jre = clean.substr(13, open == std::string::npos ? std::string::npos : open - 13);
                while (!entry.jre.empty() && entry.jre.back() == ' ') entry.jre.pop_back();
            }
        } else if (clean.rfind("Host:", 0) == 0 && entry.host.empty()) {
            entry.host = trimmed(clean.substr(5));
        } else if (clean.rfind("Current thread", 0) == 0 && entry.thread.empty()) {
            const size_t open = clean.find('"');
            const size_t close = open == std::string::npos ? std::string::npos : clean.find('"', open + 1);
            if (open != std::string::npos && close != std::string::npos) {
                entry.thread = clean.substr(open + 1, close - open - 1);
            }
        } else if (clean.rfind("elapsed time:", 0) != std::string::npos && entry.elapsed.empty()) {
            const size_t pos = clean.find("elapsed time:");
            entry.elapsed = trimmed(clean.substr(pos + 13));
        } else if (clean.rfind("Command Line:", 0) == 0 && entry.memory.empty()) {
            const size_t xmx = clean.find("-Xmx");
            if (xmx != std::string::npos) {
                const size_t end = clean.find(' ', xmx);
                entry.memory = clean.substr(xmx + 4, (end == std::string::npos ? clean.size() : end) - xmx - 4);
            }
        } else if (clean.rfind("Native frames:", 0) == 0 || clean.rfind("Java frames:", 0) == 0) {
            inFrames = true;
        } else if (inFrames) {
            if (clean.empty() || entry.trace.size() >= 10) inFrames = false;
            else entry.trace.push_back(clean);
        }
    }
    std::string module = "native code";
    const size_t open = entry.frame.find('[');
    const size_t plus = entry.frame.find_first_of("+]", open == std::string::npos ? 0 : open);
    if (open != std::string::npos && plus != std::string::npos) module = entry.frame.substr(open + 1, plus - open - 1);
    entry.title = "Game crashed in " + module;
    const std::string vendor = driverVendor(module);
    if (!vendor.empty()) entry.gpu = module + " (" + vendor + ")";
    if (entry.detail.empty()) entry.detail = "the JVM wrote a fatal error report";
    g_audit.push_back(entry);
}

// crash-reports/*.txt: written by Minecraft when Java code throws.
void scanCrashReport(const std::wstring& path) {
    std::ifstream file{std::filesystem::path(path)};
    AuditEntry entry;
    entry.severity = Severity::Crash;
    entry.source = "Crash report";
    entry.file = path;
    entry.when = fileTime(path);
    entry.stamp = shortDate(entry.when);
    std::string line;
    bool wantException = false;
    bool inModList = false;
    for (int n = 0; n < 600 && std::getline(file, line); ++n) {
        const std::string clean = trimmed(line);
        if (clean.rfind("Description:", 0) == 0) {
            entry.title = "Minecraft crashed: " + trimmed(clean.substr(12));
            wantException = true;
        } else if (wantException && !clean.empty()) {
            entry.detail = clean;
            wantException = false;
        } else if (clean.rfind("Java Version:", 0) == 0 && entry.jre.empty()) {
            entry.jre = trimmed(clean.substr(13));
        } else if (clean.rfind("Memory:", 0) == 0 && entry.memory.empty()) {
            entry.memory = trimmed(clean.substr(7));
        } else if (clean.rfind("Operating System:", 0) == 0 && entry.host.empty()) {
            entry.host = trimmed(clean.substr(17));
        } else if (clean.rfind("Graphics card", 0) == 0 && entry.gpu.empty()) {
            entry.gpu = trimmed(clean);
        } else if (clean.rfind("Fabric Mods:", 0) == 0 || clean.rfind("Mod List:", 0) == 0) {
            inModList = true;
        } else if (inModList && !clean.empty() && entry.mods.size() < 40) {
            if (clean.rfind("--", 0) == 0 || clean.rfind("Stacktrace", 0) == 0) inModList = false;
            else entry.mods.push_back(clean);
        } else if (clean.rfind("at ", 0) == 0 && entry.trace.size() < 10) {
            entry.trace.push_back(clean);
            if (entry.frame.empty()) entry.frame = clean;
        } else if (!entry.trace.empty() && clean.rfind("-- ", 0) == 0) {
            break;
        }
    }
    if (entry.title.empty()) return;
    // The first frame outside the game is the most likely culprit.
    for (const auto& at : entry.trace) {
        if (at.find("net.minecraft") == std::string::npos && at.find("java.") == std::string::npos) {
            entry.frame = at;
            break;
        }
    }
    g_audit.push_back(entry);
}

// Error-looking lines of the loader's and client's own logs, repeats folded.
void scanLog(const std::wstring& path, const char* source) {
    std::ifstream file{std::filesystem::path(path)};
    const long long when = fileTime(path);
    static const char* kWords[] = {"fail", "error", "exception", "crash", "denied", "could not", "couldn't",
                                   "missing", "not found", "retrying", "invalid", "isn't running", "no game"};
    std::vector<AuditEntry> found;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string lower = lowerText(line);
        bool hit = false;
        for (const char* word : kWords) hit = hit || lower.find(word) != std::string::npos;
        if (!hit) continue;
        std::string stamp;
        std::string text = line;
        if (line.size() > 10 && line[0] == '[') {  // "[15:01:20.063] text"
            const size_t close = line.find(']');
            if (close != std::string::npos) {
                stamp = line.substr(1, std::min<size_t>(8, close - 1));
                text = trimmed(line.substr(close + 1));
            }
        }
        bool merged = false;
        for (auto& entry : found) {
            if (entry.detail == text) {
                ++entry.count;
                entry.stamp = std::string(source) + "  " + stamp;
                merged = true;
            }
        }
        if (merged) continue;
        AuditEntry entry;
        entry.severity = lower.find("retrying") != std::string::npos ? Severity::Warning : Severity::Error;
        entry.source = source;
        entry.file = path;
        entry.when = when;
        entry.stamp = std::string(source) + "  " + stamp;
        entry.detail = text;
        entry.title = text.size() > 64 ? text.substr(0, 62) + "..." : text;
        found.push_back(entry);
    }
    // Newest lines last in the file, so show them first.
    for (auto it = found.rbegin(); it != found.rend() && it - found.rbegin() < 30; ++it) g_audit.push_back(*it);
}

void scanAudit() {
    g_audit.clear();
    std::vector<std::wstring> gameDirs;
    const std::wstring mc = minecraftFolder();
    if (!mc.empty()) {
        gameDirs.push_back(mc);
        std::error_code ec;
        for (std::filesystem::directory_iterator it(mc + L"\\strata", ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_directory(ec)) gameDirs.push_back(it->path().wstring());
        }
    }
    for (const auto& dir : gameDirs) {
        for (const auto& path : newestFiles(dir, L"hs_err_pid", L".log", 8)) scanJvmCrash(path);
        for (const auto& path : newestFiles(dir + L"\\crash-reports", L"crash-", L".txt", 8)) scanCrashReport(path);
    }
    scanLog(vesperFolder() + L"\\client.log", "client.log");
    scanLog(vesperFolder() + L"\\injector.log", "injector.log");
    std::stable_sort(g_audit.begin(), g_audit.end(), [](const AuditEntry& a, const AuditEntry& b) {
        if (a.severity != b.severity) return a.severity < b.severity;
        return a.when > b.when;
    });
}

Explanation explain(const AuditEntry& entry) {
    const std::string all = lowerText(entry.title + "\n" + entry.detail + "\n" + entry.frame);
    const auto has = [&](const char* text) { return all.find(text) != std::string::npos; };
    if (has("vesper-client")) {
        return {"The game crashed inside the Esper client DLL.",
                "The faulting instruction is in vesper-client.dll, so Esper's own code caused this, not Minecraft or a "
                "mod. A native crash in an injected DLL almost always means a module touched memory or a Java object "
                "that was no longer valid: a JNI reference kept after the world unloaded, a field id resolved against a "
                "different class layout, or a hook still running while the client unloaded (DELETE).",
                "Open the Features tab and note what was on, then check client.log for the module toggled last. Turn it "
                "off and inject again. If it repeats, keep this file with client.log: the +0x offset in the frame points "
                "at the exact function."};
    }
    if (has("ig9icd") || has("igxelpicd") || has("ig7icd") || has("ig75icd") || has("nvoglv") || has("atio6axx") ||
        has("amdxc") || has("opengl32")) {
        return {"The graphics driver crashed while the game was drawing.",
                "The faulting frame is inside the GPU driver's OpenGL code. Drivers crash when they get GL state they did "
                "not expect: a buffer or texture deleted mid-frame, a binding left changed by an overlay, or a context used "
                "from the wrong thread. Esper draws its overlay inside the game's frame, so a bad overlay state can surface "
                "here - but older Intel drivers also crash on vanilla 1.21 shaders.",
                "Update the GPU driver first. If it only happens with Esper injected, turn off the render module enabled "
                "last (ESP, XRay, BlockESP, finders), close the menu before changing worlds, and test with shader packs off."};
    }
    if (has("pc=0x0000000000000000")) {
        return {"Code jumped to address zero (a null function pointer).",
                "pc=0 means the CPU was told to run code at address 0. That happens when a function pointer or hook "
                "trampoline is called after it was cleared - typically a detour firing after the client unloaded, or a "
                "JNI table entry used before the JVM finished starting.",
                "Don't unload (DELETE) while a world is loading, and inject once the title screen is up. If it happens "
                "right at injection, wait a few seconds longer after the window appears."};
    }
    if (has("jvm.dll")) {
        return {"The Java virtual machine itself faulted.",
                "The crash is inside jvm.dll. The JVM rarely crashes on its own; under an injected client it is usually "
                "JNI misuse - too many local references in one frame, a jobject used after its frame was popped, or a "
                "call into Java from a thread the JVM was not attached to. Garbage collector crashes after running out "
                "of memory also land here.",
                "Inject with fewer modules on to find the trigger. If the dump mentions GC or heap, raise the game's "
                "memory. The 'Current thread' and 'Java frames' sections of the file show what was running."};
    }
    if (has("outofmemoryerror") || has("insufficient memory") || has("java heap space")) {
        return {"The game ran out of memory.",
                "Java gets a fixed heap at launch (-Xmx). When the world, mods, chunk caches and the client's scanners "
                "need more than that, allocation fails and the game stops. 'Insufficient memory' in a JVM dump means "
                "Windows itself could not hand the process more RAM or page file.",
                "Raise -Xmx in your launcher's JVM args (4096 MB is a sensible floor for Fabric 1.21), lower render distance, "
                "and close heavy apps. Finders with a large max distance keep more chunk data alive."};
    }
    if (has("stackoverflow") || has("stack_overflow")) {
        return {"A function kept calling itself until the stack ran out.",
                "Every call uses a bit of the thread's stack. Endless recursion - often two mods or hooks calling each "
                "other's code back and forth - fills it and the thread dies.",
                "The repeating 'at' lines in the trace show the loop. Remove or update the mod they belong to."};
    }
    if (has("noclassdeffounderror") || has("classnotfoundexception") || has("nosuchmethoderror") ||
        has("nosuchfielderror")) {
        return {"Something expected code that isn't in this game version.",
                "These errors mean a mod was built against a different Minecraft, Fabric API or dependency version, so "
                "the class, method or field it calls does not exist here. It is a version mismatch and happens every "
                "time, not at random.",
                "Check the installation's mods folder: every mod must target 1.21.11 and the matching Fabric API. "
                "Remove the mod named in the first 'at' line outside net.minecraft."};
    }
    if (has("mixin")) {
        return {"A mod failed to patch the game at startup.",
                "Fabric mods change game code with mixins when classes load. If the target method changed between "
                "versions, or two mods patch the same spot incompatibly, the mixin fails and the game stops loading.",
                "The mod id usually appears in the message or the first frames. Update or remove it."};
    }
    if (has("concurrentmodification")) {
        return {"A list was changed while something else was reading it.",
                "One thread (or a callback) modified a collection while another loop was iterating it. In Minecraft this "
                "usually means entity or chunk lists touched off the main game thread.",
                "Find the mod in the first non-Minecraft 'at' line. Client modules only act at the start of a game tick, "
                "so if the frame is Esper's, report it."};
    }
    if (has("nullpointerexception")) {
        return {"Code used an object that wasn't there.",
                "A NullPointerException means something read a field or called a method on a missing object - most often "
                "the world or player while a world is loading or closing, or a screen that already closed.",
                "Look at the first 'at' line: a mod package there points at that mod - update or remove it. If only "
                "net.minecraft frames show, an earlier mod action usually set it up; check the report's later sections."};
    }
    if (has("exception_access_violation") || has("0xc0000005") || has("sigsegv")) {
        return {"Native code read or wrote memory it doesn't own.",
                "0xC0000005 is Windows' access violation: native code followed a bad pointer. The frame tells you whose "
                "code: a .dll name points at that library, while j/J frames are JIT-compiled Java, which usually means a "
                "JVM or driver bug rather than a mod.",
                "Check WHERE below. Update GPU drivers if it names a graphics DLL; remove the mod if it names a mod's "
                "native library."};
    }
    if (has("access is denied") || has("error 5") || has("(5)")) {
        return {"Windows refused to let the loader open the game.",
                "Injecting needs full access to the game process. If the game or its launcher runs as administrator and "
                "the loader does not - or antivirus/anti-cheat protects the process - opening it fails with access denied.",
                "Run the loader with the same rights as the game (both normal or both as administrator) and allow it in "
                "your antivirus."};
    }
    if (has("dll missing") || has("dll not found") || has("loadlibrary") || has("(126)")) {
        return {"The client DLL (or something it needs) couldn't be loaded.",
                "Either the vesper-client.dll path is wrong, or Windows could not find a library the DLL depends on "
                "(error 126). The game's process looks for dependencies next to javaw.exe, not next to the loader.",
                "Check Settings > Client DLL shows 'built ...', not 'missing'. Rebuild with build.bat if needed."};
    }
    if (has("isn't running") || has("no game")) {
        return {"There was no game to inject into.",
                "The loader looks for a javaw.exe that owns a Minecraft window. None was running, or its window had not "
                "opened yet, when INJECT was pressed.",
                "Start Minecraft 1.21.11 (Fabric), wait for the title screen, then inject - or turn on Auto-inject."};
    }
    if (has("capability denied") || has("breakpoint capability")) {
        return {"The JVM refused one of the client's debugging capabilities.",
                "The client asks the JVM (through JVMTI) for a breakpoint at the start of each game tick so its actions "
                "run exactly there. Some JVM builds or launch flags don't grant that capability. The client then queues "
                "actions to the render thread instead - nothing crashes, but actions can land a frame later than the "
                "exact tick start.",
                "Nothing to fix for normal play. If timing matters, launch with a vanilla Java 21 JRE, which grants "
                "the capability more reliably than older or newer builds."};
    }
    if (has("missing:") || has("-> missing")) {
        return {"Some game classes or methods weren't found by name.",
                "On injection the client resolves the Minecraft classes, fields and methods each module needs. Names "
                "listed as missing don't exist in this exact build (renamed, moved, or not loaded yet). Modules that "
                "depend on them stay off or fall back to a simpler path; the rest work normally.",
                "Check the game is exactly 1.21.11 Fabric. If a module you use is affected, the name in the line tells "
                "you which lookup to update in the client's mappings."};
    }
    if (has("modules incomplete")) {
        return {"Some modules couldn't find the game code they need yet.",
                "After injection the client looks up Minecraft classes, fields and methods by their runtime names. Until "
                "a world is loaded some don't exist yet, so it retries every few seconds - a few of these while loading "
                "is normal. If they keep coming while you're in a world, the game version or mappings don't match what "
                "Esper was built for and the affected modules stay off.",
                "Join a world and wait. If it keeps repeating in-world, make sure the game is exactly 1.21.11 Fabric."};
    }
    if (has("gl_") || has("opengl") || has("invalid_operation")) {
        return {"An OpenGL call was rejected.",
                "The overlay asked the GPU for something the current GL state does not allow - for example drawing with "
                "a program or buffer that is not bound. Usually harmless once, but a flood of them can precede a driver "
                "crash.",
                "Update the GPU driver; if it keeps repeating, turn off render modules one at a time to find the cause."};
    }
    return {"Something went wrong.",
            "No known crash signature matched this entry, so there's no specific diagnosis. The exact line is shown "
            "below as it was written.",
            "Open the file and read the lines around it. Keep it together with client.log if you ask for help."};
}

std::string auditReport(const AuditEntry& entry) {
    const Explanation why = explain(entry);
    std::string text = entry.title + "\n" + entry.source + " - " + entry.stamp + "\n\nWhat happened: " + why.what +
                       "\nDetail: " + entry.detail + "\n";
    if (!entry.frame.empty()) text += "Where: " + entry.frame + "\n";
    text += std::string("\nWhy: ") + why.why + "\n\nWhat to do: " + why.fix + "\n";
    if (!entry.jre.empty() || !entry.host.empty() || !entry.gpu.empty() || !entry.memory.empty() ||
        !entry.elapsed.empty() || !entry.thread.empty()) {
        text += "\nContext:\n";
        if (!entry.jre.empty()) text += "  Java: " + entry.jre + "\n";
        if (!entry.host.empty()) text += "  Host: " + entry.host + "\n";
        if (!entry.gpu.empty()) text += "  Graphics: " + entry.gpu + "\n";
        if (!entry.memory.empty()) text += "  Memory: " + entry.memory + "\n";
        if (!entry.elapsed.empty()) text += "  Uptime: " + entry.elapsed + "\n";
        if (!entry.thread.empty()) text += "  Thread: " + entry.thread + "\n";
    }
    if (!entry.trace.empty()) {
        text += "\nTrace:\n";
        for (const auto& line : entry.trace) text += "  " + line + "\n";
    }
    if (!entry.mods.empty()) {
        text += "\nMods (" + std::to_string(entry.mods.size()) + "):\n";
        for (const auto& mod : entry.mods) text += "  " + mod + "\n";
    }
    text += "\nFile: " + narrowPath(entry.file) + "\n";
    return text;
}

// ---------------------------------------------------------------- sessions
std::vector<vp::TargetProcess> g_sessions;  // UI thread only
DWORD g_selectedPid = 0;
std::set<DWORD> g_injectedPids;             // guarded by g_messageMutex
DWORD g_attemptedPid = 0;                   // auto-inject tries each game once
double g_lastScan = -10.0;

void rescanSessions() {
    g_sessions = vp::findAllMinecraft();
    bool selectedAlive = false;
    for (const auto& session : g_sessions) selectedAlive |= session.pid == g_selectedPid;
    if (!selectedAlive) g_selectedPid = g_sessions.empty() ? 0 : g_sessions.front().pid;
}

bool wasInjected(DWORD pid) {
    std::lock_guard lock(g_messageMutex);
    return g_injectedPids.count(pid) != 0;
}

void startInjection() {
    if (g_workerRunning) {
        return;
    }
    vp::TargetProcess chosen;
    for (const auto& session : g_sessions) {
        if (session.pid == g_selectedPid) chosen = session;
    }
    g_attemptedPid = chosen.pid;
    g_phase = static_cast<int>(Phase::Scanning);
    setMessage("looking for a running JVM...");
    logActivity("inject requested");

    if (g_worker.joinable()) g_worker.join();
    g_workerRunning = true;
    const std::wstring dll = activeDll();
    g_worker = std::thread([chosen, dll] {
        vp::TargetProcess target = chosen.valid() ? chosen : vp::findMinecraft();
        Sleep(300);

        if (!target.valid()) {
            setMessage("Minecraft isn't running - start the game first");
            logActivity("no game found");
            g_phase = static_cast<int>(Phase::Failed);
            g_workerRunning = false;
            return;
        }
        if (!fileExists(dll)) {
            setMessage("client DLL not found - pick it in Settings");
            logActivity("dll missing");
            g_phase = static_cast<int>(Phase::Failed);
            g_workerRunning = false;
            return;
        }

        {
            std::lock_guard lock(g_messageMutex);
            g_processLine = target.exeName + "  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  pid " + std::to_string(target.pid);
        }

        g_phase = static_cast<int>(Phase::Injecting);
        setMessage("writing the client into the game...");

        const vp::InjectResult result = vp::injectDll(target, dll);
        Sleep(200);
        if (result.ok) {
            std::lock_guard lock(g_messageMutex);
            g_injectedPids.insert(target.pid);
        }
        logActivity(result.ok ? "injected into pid " + std::to_string(target.pid) : "failed: " + result.message);
        setMessage(result.ok ? "press PAGE DOWN in game to open the menu" : result.message);
        g_phase = static_cast<int>(result.ok ? Phase::Done : Phase::Failed);
        g_workerRunning = false;
    });
}

void openLogsFolder() { openPath(vesperFolder()); }

std::atomic<bool> g_enterPressed{false};

void flatCard(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, bool hovered = false);

// Clickable glass card: hover lift + press feedback. Returns true on click.
bool cardButton(const char* id, ImVec2 min, ImVec2 max, float rounding, bool selected = false) {
    ImGui::SetCursorScreenPos(min);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(max.x - min.x, max.y - min.y));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    flatCard(dl, min, max, std::min(rounding, 12.0f), hovered);
    if (selected) {
        dl->AddRect(min, max, alpha(kAccent, 0.75f), rounding, 0, 1.6f);
    } else if (hovered) {
        dl->AddRect(min, max, alpha(kAccentAlt, held ? 0.55f : 0.32f), rounding, 0, 1.2f);
    }
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return clicked;
}

// -------------------------------------------------------------------- icons
void iconHome(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float th) {
    dl->PathLineTo(ImVec2(c.x - s, c.y - 0.02f * s));
    dl->PathLineTo(ImVec2(c.x, c.y - 0.92f * s));
    dl->PathLineTo(ImVec2(c.x + s, c.y - 0.02f * s));
    dl->PathStroke(col, 0, th);
    dl->AddRect(ImVec2(c.x - 0.60f * s, c.y - 0.04f * s), ImVec2(c.x + 0.60f * s, c.y + 0.88f * s), col, 2.5f, 0,
                th);
}

void iconGrid(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float th) {
    (void)th;
    const float q = 0.60f * s;
    const float gap = 0.18f * s;
    for (int i = 0; i < 4; ++i) {
        const float x = c.x + ((i % 2) ? gap : -gap - q);
        const float y = c.y + ((i / 2) ? gap : -gap - q);
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + q, y + q), col, 2.5f);
    }
}

void iconGear(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float th) {
    dl->AddCircle(c, 0.34f * s, col, 0, th * 1.2f);
    dl->AddCircleFilled(c, 0.10f * s, col, 12);
    for (int i = 0; i < 8; ++i) {
        const float a = i * 0.7853981f;
        dl->AddLine(ImVec2(c.x + std::cos(a) * 0.52f * s, c.y + std::sin(a) * 0.52f * s),
                    ImVec2(c.x + std::cos(a) * 0.86f * s, c.y + std::sin(a) * 0.86f * s), col, th * 2.0f);
    }
}

void iconSliders(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float th) {
    for (int i = 0; i < 3; ++i) {
        const float y = c.y + (i - 1) * 0.62f * s;
        dl->AddLine(ImVec2(c.x - s, y), ImVec2(c.x + s, y), col, th);
        const float knob = c.x + ((i == 1) ? 0.30f : -0.34f) * s;
        dl->AddCircleFilled(ImVec2(knob, y), 0.20f * s, col, 12);
    }
}

void iconAvatar(ImDrawList* dl, ImVec2 c, float r, float time) {
    vp::theme::drawGlowDot(dl, c, r, alpha(kAccent, 0.9f));
    dl->AddCircleFilled(c, r, alpha(vp::theme::kPanelSoft, 0.95f), 32);
    dl->AddCircle(c, r, alpha(kAccent, 0.55f + 0.15f * std::sin(time * 1.7f)), 32, 1.2f);
    dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.22f), r * 0.30f, alpha(kText, 0.85f), 16);
    dl->PathClear();
    dl->PathArcTo(ImVec2(c.x, c.y + r * 0.62f), r * 0.52f, 3.4f, 6.05f, 20);
    dl->PathStroke(alpha(kText, 0.85f), 0, 3.0f);
}

void iconGlyph(ImDrawList* dl, int kind, ImVec2 c, float s, ImU32 col, float th) {
    switch (kind) {
    case 0:
        iconHome(dl, c, s, col, th);
        break;
    case 1:
        iconGrid(dl, c, s, col, th);
        break;
    case 2:
        iconSliders(dl, c, s, col, th);
        break;
    case 4: // update log: clock
        dl->AddCircle(c, 0.92f * s, col, 24, th);
        dl->AddLine(c, ImVec2(c.x, c.y - 0.55f * s), col, th);
        dl->AddLine(c, ImVec2(c.x + 0.45f * s, c.y + 0.2f * s), col, th);
        break;
    case 5: // audit: warning triangle
        dl->AddTriangle(ImVec2(c.x, c.y - s), ImVec2(c.x + s, c.y + 0.8f * s), ImVec2(c.x - s, c.y + 0.8f * s), col, th);
        dl->AddLine(ImVec2(c.x, c.y - 0.35f * s), ImVec2(c.x, c.y + 0.2f * s), col, th);
        dl->AddCircleFilled(ImVec2(c.x, c.y + 0.5f * s), th * 0.8f, col, 8);
        break;
    default:
        iconGear(dl, c, s, col, th);
        break;
    }
}

// -------------------------------------------------------------------- pieces
constexpr ImU32 kSurface = IM_COL32(19, 18, 23, 255);
constexpr ImU32 kSurfaceTop = IM_COL32(24, 22, 28, 255);
constexpr ImU32 kSurfaceHover = IM_COL32(28, 25, 32, 255);
constexpr ImU32 kInset = IM_COL32(12, 11, 15, 255);
constexpr ImU32 kBorder = IM_COL32(255, 255, 255, 16);
constexpr ImU32 kBorderStrong = IM_COL32(255, 92, 138, 72);
constexpr const char* kDot = "  \xC2\xB7  "; // U+00B7, inside the default Latin-1 glyph range

// Rounded rect filled with a gradient along a direction (colour alpha included).
// Recolours the rect's own vertices; the anti-aliased fringe keeps its fade.
void gradientFill(ImDrawList* dl, ImVec2 min, ImVec2 max, ImU32 from, ImU32 to, float rounding, bool horizontal,
                  float opacity = 1.0f, ImDrawFlags flags = 0) {
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(min, max, IM_COL32_WHITE, rounding, flags);
    const float span = horizontal ? max.x - min.x : max.y - min.y;
    for (int i = first; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float t = span > 0.0f ? ((horizontal ? v.pos.x - min.x : v.pos.y - min.y) / span) : 0.0f;
        const float edge = ((v.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
        v.col = alpha(vp::theme::mix(from, to, t), edge * opacity);
    }
}

void flatCard(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, bool hovered) {
    dl->AddRectFilled(ImVec2(min.x, min.y + 4.0f), ImVec2(max.x, max.y + 6.0f), IM_COL32(0, 0, 0, 70), rounding + 2.0f);
    gradientFill(dl, min, max, hovered ? kSurfaceHover : kSurfaceTop, kSurface, rounding, false);
    dl->AddLine(ImVec2(min.x + rounding, min.y + 0.5f), ImVec2(max.x - rounding, min.y + 0.5f),
                alpha(IM_COL32_WHITE, hovered ? 0.12f : 0.07f), 1.0f);
    dl->AddRect(min, max, hovered ? kBorderStrong : kBorder, rounding, 0, 1.0f);
}

void chevron(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
    dl->AddLine(ImVec2(c.x - s * 0.5f, c.y - s), ImVec2(c.x + s * 0.5f, c.y), col, 1.6f);
    dl->AddLine(ImVec2(c.x + s * 0.5f, c.y), ImVec2(c.x - s * 0.5f, c.y + s), col, 1.6f);
}

void checkMark(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float th) {
    dl->AddLine(ImVec2(c.x - s, c.y), ImVec2(c.x - s * 0.3f, c.y + s * 0.7f), col, th);
    dl->AddLine(ImVec2(c.x - s * 0.3f, c.y + s * 0.7f), ImVec2(c.x + s, c.y - s * 0.7f), col, th);
}

void spinner(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float time, float th) {
    const float start = time * 6.0f;
    dl->PathClear();
    dl->PathArcTo(c, r, start, start + 4.2f, 24);
    dl->PathStroke(col, 0, th);
}

// Small pill label ("injected", "v2"), sized from its text.
float tag(ImDrawList* dl, ImVec2 pos, const char* label, ImU32 color, bool dot = true) {
    const float textW = vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, label).x;
    const float w = textW + (dot ? 28.0f : 16.0f);
    const ImVec2 max(pos.x + w, pos.y + 22.0f);
    dl->AddRectFilled(pos, max, alpha(color, 0.12f), 11.0f);
    dl->AddRect(pos, max, alpha(color, 0.30f), 11.0f);
    if (dot) dl->AddCircleFilled(ImVec2(pos.x + 11.0f, pos.y + 11.0f), 2.8f, color, 12);
    dl->AddText(vp::fonts().smallFont, 12.0f, ImVec2(pos.x + (dot ? 19.0f : 8.0f), pos.y + 4.0f), alpha(color, 0.95f),
                label);
    return w;
}

// Primary call-to-action: horizontal gradient, soft coloured glow, press scale.
bool primaryButton(const char* id, const char* label, ImVec2 pos, ImVec2 size, ImU32 from, ImU32 to, int glyph,
                   float time) {
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered() && !ImGui::GetCurrentContext()->DisabledStackSize;
    const bool held = ImGui::IsItemActive();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float inset = held ? 1.5f : 0.0f;
    const ImVec2 min(pos.x + inset, pos.y + inset);
    const ImVec2 max(pos.x + size.x - inset, pos.y + size.y - inset);
    const float rounding = 14.0f;
    vp::theme::drawShadow(dl, min, max, rounding, alpha(from, hovered ? 0.85f : 0.55f), hovered ? 16.0f : 11.0f, 8);
    gradientFill(dl, min, max, hovered ? vp::theme::mix(from, IM_COL32_WHITE, 0.08f) : from,
                 hovered ? vp::theme::mix(to, IM_COL32_WHITE, 0.08f) : to, rounding, true);
    gradientFill(dl, min, ImVec2(max.x, min.y + size.y * 0.5f), IM_COL32_WHITE, IM_COL32_WHITE, rounding, false, 0.07f,
                 ImDrawFlags_RoundCornersTop);
    dl->AddRect(min, max, alpha(IM_COL32_WHITE, 0.16f), rounding, 0, 1.0f);

    ImFont* font = vp::fonts().bold;
    const float fontSize = 17.0f;
    const ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label);
    const float glyphW = 22.0f;
    const float x = (min.x + max.x - textSize.x - glyphW) * 0.5f;
    const float cy = (min.y + max.y) * 0.5f;
    const ImU32 ink = IM_COL32(255, 255, 255, 250);
    if (glyph == 0) chevron(dl, ImVec2(x + 6.0f, cy), 5.0f, ink);
    else if (glyph == 1) spinner(dl, ImVec2(x + 7.0f, cy), 6.5f, ink, time, 2.0f);
    else checkMark(dl, ImVec2(x + 7.0f, cy), 5.5f, ink, 2.0f);
    dl->AddText(font, fontSize, ImVec2(x + glyphW, cy - textSize.y * 0.5f), ink, label);
    return clicked;
}

// Card whose height follows its content: content is drawn on channel 1, the
// card body goes behind it on channel 0 once the bottom is known.
struct DynamicCard {
    ImDrawList* dl;
    ImVec2 start;
    float width;
};

DynamicCard beginCard(float width) {
    DynamicCard card{ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), width};
    card.dl->ChannelsSplit(2);
    card.dl->ChannelsSetCurrent(1);
    return card;
}

void endCard(const DynamicCard& card, float bottom, bool hovered, ImU32 stripe = 0) {
    card.dl->ChannelsSetCurrent(0);
    const ImVec2 max(card.start.x + card.width, bottom);
    flatCard(card.dl, card.start, max, 12.0f, hovered);
    if (stripe) card.dl->AddRectFilled(ImVec2(card.start.x, card.start.y + 12.0f), ImVec2(card.start.x + 3.0f, bottom - 12.0f), stripe, 2.0f);
    card.dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(ImVec2(card.start.x, bottom + 10.0f));
    ImGui::Dummy(ImVec2(card.width, 0.0f));
}

// Wrapped text at a screen position; returns the y just below it.
float wrappedText(ImVec2 pos, float right, ImU32 color, const std::string& text, ImFont* font = nullptr) {
    ImGui::SetCursorScreenPos(pos);
    ImGui::PushFont(font ? font : vp::fonts().smallFont);
    ImGui::PushStyleColor(ImGuiCol_Text, vp::theme::vec4(color));
    ImGui::PushTextWrapPos(right - ImGui::GetWindowPos().x);  // wrap position is window-local
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
    return ImGui::GetCursorScreenPos().y;
}

// Row of filter chips; returns true when the selection changed.
bool filterChips(const char* id, const char* const* labels, int count, int* selected, ImVec2 pos) {
    bool changed = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float x = pos.x;
    for (int i = 0; i < count; ++i) {
        const float w = vp::fonts().smallFont->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, labels[i]).x + 24.0f;
        ImGui::PushID(id);
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(ImVec2(x, pos.y));
        if (ImGui::InvisibleButton("##chip", ImVec2(w, 26.0f))) {
            *selected = i;
            changed = true;
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        ImGui::PopID();
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool on = *selected == i;
        const ImVec2 max(x + w, pos.y + 26.0f);
        dl->AddRectFilled(ImVec2(x, pos.y), max, on ? alpha(kAccent, 0.28f) : alpha(IM_COL32_WHITE, hovered ? 0.07f : 0.035f), 13.0f);
        dl->AddRect(ImVec2(x, pos.y), max, on ? alpha(kAccentAlt, 0.45f) : kBorder, 13.0f);
        dl->AddText(vp::fonts().smallFont, 13.0f, ImVec2(x + 12.0f, pos.y + 5.0f), on ? kText : alpha(kTextDim, 0.9f),
                    labels[i]);
        x += w + 6.0f;
    }
    return changed;
}

// Text-only link button that keeps ImGui's button behaviour.
bool linkButton(const char* label, ImVec2 pos, ImU32 color) {
    ImFont* font = vp::fonts().smallFont;
    const ImVec2 textSize = font->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, label);
    const ImVec2 size(textSize.x + 22.0f, 24.0f);
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered) dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), alpha(color, 0.12f), 8.0f);
    dl->AddText(font, 13.0f, ImVec2(pos.x + 6.0f, pos.y + 4.0f), alpha(color, hovered ? 1.0f : 0.85f), label);
    chevron(dl, ImVec2(pos.x + size.x - 9.0f, pos.y + 12.0f), 3.5f, alpha(color, hovered ? 1.0f : 0.7f));
    return clicked;
}

void flatGlass(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, ImU32, ImU32, float) {
    flatCard(dl, min, max, std::min(rounding, 12.0f));
}

void smallText(ImVec2 pos, ImU32 color, const char* text) {
    ImGui::GetWindowDrawList()->AddText(vp::fonts().smallFont, 13.0f, pos, vp::theme::mix(color, kText, 0.18f), text);
}

void regText(ImVec2 pos, ImU32 color, const char* text) {
    ImGui::GetWindowDrawList()->AddText(vp::fonts().regular, 14.0f, pos, color, text);
}

void boldText(ImVec2 pos, float size, ImU32 color, const char* text) {
    ImGui::GetWindowDrawList()->AddText(vp::fonts().bold, size, pos, color, text);
}

bool windowControl(const char* id, ImVec2 pos, bool close, float time) {
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(26.0f, 26.0f));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 c(pos.x + 13.0f, pos.y + 13.0f);

    if (hovered) {
        dl->AddCircleFilled(c, 13.0f, close ? alpha(kDanger, 0.20f + 0.05f * std::sin(time * 6.0f))
                                           : alpha(IM_COL32(255, 255, 255, 255), 0.08f),
                            24);
    }
    const ImU32 col = close ? (hovered ? kDanger : kTextDim) : (hovered ? kText : kTextDim);
    if (close) {
        dl->AddLine(ImVec2(c.x - 4.0f, c.y - 4.0f), ImVec2(c.x + 4.0f, c.y + 4.0f), col, 1.5f);
        dl->AddLine(ImVec2(c.x + 4.0f, c.y - 4.0f), ImVec2(c.x - 4.0f, c.y + 4.0f), col, 1.5f);
    } else {
        dl->AddLine(ImVec2(c.x - 4.5f, c.y), ImVec2(c.x + 4.5f, c.y), col, 1.5f);
    }
    return clicked;
}

bool railItem(const char* id, int index, int* active, float railX, float y, int kind, const char* tip,
              float time) {
    const ImVec2 pos(railX + 12.0f, y);
    const ImVec2 size(kRailWidth - 24.0f, 38.0f);
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool selected = *active == index;
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 min = pos;
    const ImVec2 max(min.x + size.x, min.y + size.y);
    if (selected) {
        gradientFill(dl, min, max, alpha(kAccent, 0.30f), alpha(kAccent, 0.04f), 10.0f, true);
        dl->AddRect(min, max, alpha(kAccentAlt, 0.18f), 10.0f);
        dl->AddRectFilled(ImVec2(min.x - 12.0f, min.y + 10.0f), ImVec2(min.x - 9.0f, max.y - 10.0f), kAccentAlt, 2.0f);
    } else if (hovered) {
        dl->AddRectFilled(min, max, IM_COL32(255, 255, 255, 10), 10.0f);
    }
    const ImU32 iconColor = selected ? kAccentAlt : (hovered ? kText : alpha(kTextDim, 0.75f));
    iconGlyph(dl, kind, ImVec2(min.x + 22.0f, min.y + size.y * 0.5f), 7.5f, iconColor, 1.6f);
    dl->AddText(vp::fonts().medium ? vp::fonts().medium : vp::fonts().regular, 14.5f,
                ImVec2(min.x + 42.0f, min.y + 11.0f), selected ? kText : iconColor, tip);
    (void)time;
    if (clicked) {
        *active = index;
    }
    return clicked;
}

// One step of the injection stepper: numbered node, label underneath, and the
// connector to the next step filled once this one is done.
void stagePill(ImDrawList* dl, ImVec2 pos, const char* label, bool done, bool active, float time, int number,
               float spacing) {
    const float r = 11.0f;
    const ImVec2 c(pos.x + r, pos.y + r);
    const float pulse = active ? 0.55f + 0.45f * std::sin(time * 5.0f) : 1.0f;

    if (spacing > 0.0f) {
        const ImVec2 a(c.x + r + 6.0f, c.y);
        const ImVec2 b(c.x + spacing - r - 6.0f, c.y);
        dl->AddLine(a, b, alpha(IM_COL32_WHITE, 0.08f), 2.0f);
        if (done) dl->AddLine(a, b, alpha(kAccentMint, 0.75f), 2.0f);
    }

    if (done) {
        dl->AddCircleFilled(c, r, alpha(kAccentMint, 0.18f), 24);
        dl->AddCircle(c, r, alpha(kAccentMint, 0.75f), 24, 1.4f);
        checkMark(dl, c, 4.0f, kAccentMint, 1.7f);
    } else if (active) {
        dl->AddCircleFilled(c, r + 4.0f * pulse, alpha(kAccentAlt, 0.10f * pulse), 24);
        dl->AddCircleFilled(c, r, alpha(kAccentAlt, 0.16f), 24);
        spinner(dl, c, r, kAccentAlt, time, 1.8f);
    } else {
        dl->AddCircle(c, r, alpha(IM_COL32_WHITE, 0.14f), 24, 1.2f);
    }
    if (!done) {
        char digit[2] = {static_cast<char>('0' + number), 0};
        const ImVec2 ds = vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, digit);
        dl->AddText(vp::fonts().smallFont, 12.0f, ImVec2(c.x - ds.x * 0.5f, c.y - ds.y * 0.5f),
                    active ? kText : alpha(kTextFaint, 0.95f), digit);
    }
    const ImVec2 ls = vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, label);
    dl->AddText(vp::fonts().smallFont, 12.0f, ImVec2(c.x - ls.x * 0.5f, c.y + r + 6.0f),
                done ? alpha(kText, 0.9f) : (active ? kText : alpha(kTextFaint, 0.95f)), label);
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam)) {
        return true;
    }

    switch (message) {
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(window, &point);
        if (point.y < static_cast<LONG>(kTitleBar) && point.x < kWindowWidth - 96) {
            return HTCAPTION;
        }
        break;
    }
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            PostQuitMessage(0);
        } else if (wParam == VK_RETURN) {
            g_enterPressed = true;
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void applyRoundedWindow(HWND window) {
    // Windows 11 rounded corners; harmless on older builds.
    constexpr DWORD kCornerPreference = 33; // DWMWA_WINDOW_CORNER_PREFERENCE
    constexpr int kRound = 2;               // DWMWCP_ROUND
    DwmSetWindowAttribute(window, kCornerPreference, &kRound, sizeof(kRound));
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    vp::logOpen("injector");
    vp::logf("[injector] starting up");
    g_dllPath = vp::defaultDllPath();
    loadSettings();
    logActivity("loader started");

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_OWNDC;
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = L"VesperInjector";
    RegisterClassExW(&windowClass);

    RECT rect{0, 0, kWindowWidth, kWindowHeight};
    AdjustWindowRectEx(&rect, WS_POPUP, FALSE, WS_EX_APPWINDOW);
    HWND window = CreateWindowExW(WS_EX_APPWINDOW, windowClass.lpszClassName, L"Esper", WS_POPUP | WS_VISIBLE,
                                  80, 80, rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr,
                                  instance, nullptr);
    if (!window) {
        vp::logf("[injector] window creation failed (%lu)", GetLastError());
        return 1;
    }
    applyRoundedWindow(window);
    {
        // Icon from assets/esper.ico when it ships next to the loader.
        wchar_t modulePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
        std::wstring iconPath(modulePath);
        const size_t slash = iconPath.find_last_of(L"\\/");
        if (slash != std::wstring::npos) iconPath.resize(slash + 1);
        iconPath += L"assets\\esper.ico";
        const std::wstring iconW(iconPath.begin(), iconPath.end());
        HICON big = static_cast<HICON>(LoadImageW(nullptr, iconW.c_str(), IMAGE_ICON, 32, 32, LR_LOADFROMFILE));
        HICON smallIcon = static_cast<HICON>(LoadImageW(nullptr, iconW.c_str(), IMAGE_ICON, 16, 16, LR_LOADFROMFILE));
        if (!big) big = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
        if (!smallIcon) smallIcon = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
        SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
        SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));
    }

    HGLRC context = createContext(window);
    if (!context) {
        MessageBoxW(window, L"Could not create an OpenGL context.", L"Vesper", MB_ICONERROR);
        return 1;
    }
    vp::gl::init();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    vp::theme::applyStyle();
    vp::fonts().load();
    ImGui_ImplWin32_Init(window);
    ImGui_ImplOpenGL3_Init("#version 150");

    vp::Aurora aurora;
    aurora.init();

    vp::theme::Spring progress;
    vp::theme::Spring glow;
    int activeTab = 0;
    // Drawing-only override for screenshots, like VESPER_FORCE_PHASE.
    if (const char* tab = std::getenv("VESPER_FORCE_TAB")) activeTab = std::clamp(std::atoi(tab), 0, 4);
    bool visible = true;

    while (visible) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                visible = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!visible) {
            break;
        }

        RECT client{};
        GetClientRect(window, &client);
        const int width = client.right - client.left;
        const int height = client.bottom - client.top;
        if (width <= 0 || height <= 0) {
            continue;
        }

        const float time = static_cast<float>(ImGui::GetTime());
        const float dt = io.DeltaTime > 0.0f ? io.DeltaTime : 1.0f / 60.0f;

        // Live session list, refreshed every 2 s; auto-inject and Enter act on it.
        if (time - g_lastScan > 2.0) {
            rescanSessions();
            g_lastScan = time;
        }
        const bool idleOrFailed = g_phase.load() == static_cast<int>(Phase::Idle) ||
                                  g_phase.load() == static_cast<int>(Phase::Failed) ||
                                  g_phase.load() == static_cast<int>(Phase::Done);
        if (g_settings.autoInject && idleOrFailed && !g_workerRunning && g_selectedPid != 0 &&
            g_selectedPid != g_attemptedPid && !wasInjected(g_selectedPid)) {
            logActivity("auto-inject: game detected");
            startInjection();
        }
        if (g_enterPressed.exchange(false) && !g_workerRunning) {
            startInjection();
        }
        static double doneAt = -1.0;
        if (g_phase.load() == static_cast<int>(Phase::Done)) {
            if (doneAt < 0.0) doneAt = time;
            if (g_settings.closeAfterInject && time - doneAt > 1.6) PostQuitMessage(0);
        } else {
            doneAt = -1.0;
        }


        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->Pos);
        ImGui::SetNextWindowSize(viewport->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##vesper", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = viewport->Pos;
        const ImVec2 size = viewport->Size;

        // ---------------------------------------------------------- background
        // Near-black with two soft crimson glows (top left, bottom right of the
        // content) so the cards have something to sit on.
        dl->AddRectFilledMultiColor(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(14, 12, 16, 255),
                                    IM_COL32(11, 10, 13, 255), IM_COL32(7, 7, 9, 255), IM_COL32(9, 8, 11, 255));
        for (int i = 0; i < 10; ++i) {
            const float t = static_cast<float>(i) / 10.0f;
            dl->AddCircleFilled(ImVec2(origin.x + kRailWidth + 140.0f, origin.y + 40.0f), 420.0f * (1.0f - t),
                                alpha(kAccent, 0.012f), 64);
            dl->AddCircleFilled(ImVec2(origin.x + size.x - 180.0f, origin.y + size.y + 60.0f), 360.0f * (1.0f - t),
                                alpha(kAccentAlt, 0.007f), 64);
        }

        // ---------------------------------------------------------- title bar
        dl->AddLine(ImVec2(origin.x, origin.y + kTitleBar), ImVec2(origin.x + size.x, origin.y + kTitleBar), kPanelLine,
                    1.0f);
        {
            // Logo tile + wordmark + version tag, vertically centred in the bar.
            const ImVec2 logo(origin.x + 18.0f, origin.y + 10.0f);
            const ImVec2 logoMax(logo.x + 24.0f, logo.y + 24.0f);
            vp::theme::drawShadow(dl, logo, logoMax, 7.0f, alpha(kAccent, 0.6f), 6.0f, 5);
            gradientFill(dl, logo, logoMax, kAccent, kAccentAlt, 7.0f, true);
            dl->AddRect(logo, logoMax, alpha(IM_COL32_WHITE, 0.22f), 7.0f);
            const ImU32 ink = IM_COL32(255, 255, 255, 245);
            dl->AddRectFilled(ImVec2(logo.x + 7.0f, logo.y + 6.0f), ImVec2(logo.x + 9.5f, logo.y + 18.0f), ink, 1.0f);
            for (int i = 0; i < 3; ++i) {
                const float y = logo.y + 6.0f + i * 4.75f;
                dl->AddRectFilled(ImVec2(logo.x + 7.0f, y), ImVec2(logo.x + (i == 1 ? 15.0f : 17.0f), y + 2.5f), ink, 1.0f);
            }
            boldText(ImVec2(logo.x + 34.0f, origin.y + 11.0f), 18.0f, kText, "ESPER");
            const float markW = vp::fonts().bold->CalcTextSizeA(18.0f, FLT_MAX, 0.0f, "ESPER").x;
            tag(dl, ImVec2(logo.x + 44.0f + markW, origin.y + 11.0f), "loader v2", kAccentAlt, false);
        }

        const bool closeClicked =
            windowControl("##close", ImVec2(origin.x + size.x - 42.0f, origin.y + 9.0f), true, time);
        const bool minClicked =
            windowControl("##min", ImVec2(origin.x + size.x - 76.0f, origin.y + 9.0f), false, time);
        if (closeClicked) {
            PostQuitMessage(0);
        }
        if (minClicked) {
            ShowWindow(window, SW_MINIMIZE);
        }

        // ---------------------------------------------------------- nav rail
        dl->AddRectFilledMultiColor(ImVec2(origin.x, origin.y + kTitleBar), ImVec2(origin.x + kRailWidth, origin.y + size.y),
                                    IM_COL32(12, 11, 14, 230), IM_COL32(12, 11, 14, 200), IM_COL32(8, 8, 10, 200),
                                    IM_COL32(8, 8, 10, 230));
        dl->AddLine(ImVec2(origin.x + kRailWidth, origin.y + kTitleBar),
                    ImVec2(origin.x + kRailWidth, origin.y + size.y), kPanelLine, 1.0f);
        smallText(ImVec2(origin.x + 24.0f, origin.y + 66.0f), alpha(kTextFaint, 0.8f), "MENU");
        const float railTop = origin.y + 88.0f;
        // Config and crash files are re-read every few seconds; cheap, small files.
        if (time - g_configRead > 2.0) {
            readClientConfig();
            g_configRead = time;
        }
        if (time - g_auditScan > 15.0) {
            scanAudit();
            g_auditScan = time;
        }
        int crashCount = 0;
        for (const auto& entry : g_audit) crashCount += entry.severity == Severity::Crash ? 1 : 0;

        railItem("##tab0", 0, &activeTab, origin.x, railTop, 0, "Home", time);
        railItem("##tab2", 2, &activeTab, origin.x, railTop + 44.0f, 1, "Features", time);
        railItem("##tab3", 3, &activeTab, origin.x, railTop + 88.0f, 4, "Update log", time);
        railItem("##tab4", 4, &activeTab, origin.x, railTop + 132.0f, 5, "Audit log", time);
        railItem("##tab1", 1, &activeTab, origin.x, railTop + 176.0f, 3, "Settings", time);
        {
            char badge[8];
            snprintf(badge, sizeof(badge), "%d", static_cast<int>(g_audit.size()));
            if (!g_audit.empty()) {
                tag(dl, ImVec2(origin.x + kRailWidth - 30.0f - vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, badge).x,
                               railTop + 140.0f),
                    badge, crashCount > 0 ? kDanger : kTextDim, false);
            }
            snprintf(badge, sizeof(badge), "%d", [] {
                int on = 0;
                for (const auto& state : g_moduleState) on += state.enabled ? 1 : 0;
                return on;
            }());
            tag(dl, ImVec2(origin.x + kRailWidth - 30.0f - vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, badge).x,
                           railTop + 52.0f),
                badge, kAccentMint, false);
        }

        // Sidebar footer: version card + a quick link to the logs.
        {
            const ImVec2 cardMin(origin.x + 12.0f, origin.y + size.y - 98.0f);
            const ImVec2 cardMax(origin.x + kRailWidth - 12.0f, origin.y + size.y - 14.0f);
            dl->AddRectFilled(cardMin, cardMax, alpha(IM_COL32_WHITE, 0.025f), 12.0f);
            dl->AddRect(cardMin, cardMax, kBorder, 12.0f);
            boldText(ImVec2(cardMin.x + 14.0f, cardMin.y + 12.0f), 14.0f, alpha(kText, 0.9f), "Vesper 1.0");
            smallText(ImVec2(cardMin.x + 14.0f, cardMin.y + 32.0f), alpha(kTextFaint, 0.9f), "Fabric 1.21.11");
            if (linkButton("Open logs", ImVec2(cardMin.x + 8.0f, cardMax.y - 30.0f), kAccentAlt)) openLogsFolder();
        }

        // ---------------------------------------------------------- geometry
        const float contentX = origin.x + kRailWidth + 26.0f;
        const float contentW = size.x - kRailWidth - kSideWidth - 40.0f;
        const float topY = origin.y + 66.0f;

        int forcedPhase = 0;
        const char* forcedMessage = nullptr;
        if (const char* env = std::getenv("VESPER_FORCE_PHASE")) {
            forcedPhase = std::atoi(env);
            switch (forcedPhase) {
            case 1: forcedMessage = "checking files and mapping the JVM"; break;
            case 2: forcedMessage = "writing the client into the game..."; break;
            case 3: forcedMessage = "press PAGE DOWN in game to open the menu"; break;
            case 4: forcedMessage = "Minecraft isn't running - start the game first"; break;
            default: break;
            }
        }
        const int phase = forcedPhase > 0 ? forcedPhase : g_phase.load();
        const bool busy =
            phase == static_cast<int>(Phase::Scanning) || phase == static_cast<int>(Phase::Injecting);
        const bool done = phase == static_cast<int>(Phase::Done);

        // ---------------------------------------------------------- hero card
        if (activeTab == 0) {
            const ImVec2 heroMin(contentX, topY);
            const ImVec2 heroMax(contentX + contentW, topY + 196.0f);

            flatCard(dl, heroMin, heroMax, 18.0f, false);
            // Crimson wash fading out from the wordmark side.
            gradientFill(dl, heroMin, heroMax, alpha(kAccent, 0.16f), alpha(kAccent, 0.0f), 18.0f, true);
            dl->AddRect(heroMin, heroMax, kBorder, 18.0f);

            tag(dl, ImVec2(heroMin.x + 26.0f, heroMin.y + 22.0f), "MINECRAFT 1.21.11", kAccentAlt);

            // 40px ~ the display atlas' native raster size, so it stays crisp.
            ImGui::PushFont(vp::fonts().display); // drawGradientText measures with the current font
            vp::theme::drawGradientText(dl, vp::fonts().display, 40.0f, ImVec2(heroMin.x + 24.0f, heroMin.y + 52.0f),
                                        "ESPER", kText, kAccentAlt);
            ImGui::PopFont();
            const std::string subtitle = std::string("Fabric client") + kDot + "pick a game below and inject";
            regText(ImVec2(heroMin.x + 27.0f, heroMin.y + 100.0f), alpha(kTextDim, 0.95f), subtitle.c_str());

            // Status ring: fills as the injection advances.
            {
                const float ringR = 32.0f;
                const ImVec2 ring(heroMax.x - 66.0f, heroMin.y + 62.0f);
                float ringValue = 0.0f;
                if (phase == static_cast<int>(Phase::Scanning)) ringValue = 0.35f;
                else if (phase == static_cast<int>(Phase::Injecting)) ringValue = 0.7f;
                else if (done) ringValue = 1.0f;
                const bool failed = phase == static_cast<int>(Phase::Failed);
                const ImU32 ringColor = failed ? kDanger : (done ? kAccentMint : kAccentAlt);
                dl->AddCircleFilled(ring, ringR + 6.0f, alpha(kInset, 0.85f), 48);
                dl->AddCircle(ring, ringR, IM_COL32(255, 255, 255, 16), 64, 5.0f);
                if (ringValue > 0.0f) {
                    vp::ui::ProgressRing(dl, ring, ringR, ringValue, ringColor, 5.0f);
                } else if (failed) {
                    dl->AddCircle(ring, ringR, alpha(kDanger, 0.8f), 64, 5.0f);
                }
                if (done) checkMark(dl, ImVec2(ring.x, ring.y - 6.0f), 7.0f, kAccentMint, 2.4f);
                else if (busy) spinner(dl, ImVec2(ring.x, ring.y - 6.0f), 7.0f, kAccentAlt, time, 2.0f);
                else if (failed) {
                    dl->AddLine(ImVec2(ring.x - 5.0f, ring.y - 11.0f), ImVec2(ring.x + 5.0f, ring.y - 1.0f), kDanger, 2.2f);
                    dl->AddLine(ImVec2(ring.x + 5.0f, ring.y - 11.0f), ImVec2(ring.x - 5.0f, ring.y - 1.0f), kDanger, 2.2f);
                } else {
                    dl->AddCircleFilled(ImVec2(ring.x, ring.y - 6.0f), 3.5f, alpha(kTextFaint, 0.9f), 12);
                }
                const char* ringLabel = done ? "ready" : (busy ? "working" : (failed ? "failed" : "idle"));
                const ImVec2 labelSize = vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, ringLabel);
                dl->AddText(vp::fonts().smallFont, 12.0f, ImVec2(ring.x - labelSize.x * 0.5f, ring.y + 6.0f),
                            done ? kAccentMint : (failed ? kDanger : kTextDim), ringLabel);
            }

            // Stage pills.
            float stage = 0.0f;
            if (phase == static_cast<int>(Phase::Scanning)) {
                stage = 0.30f;
            } else if (phase == static_cast<int>(Phase::Injecting)) {
                stage = 0.62f;
            } else if (done) {
                stage = 1.0f;
            }

            // Stepper across the bottom of the card, on an inset strip.
            const ImVec2 stripMin(heroMin.x + 14.0f, heroMin.y + 130.0f);
            const ImVec2 stripMax(heroMax.x - 14.0f, heroMax.y - 12.0f);
            dl->AddRectFilled(stripMin, stripMax, alpha(kInset, 0.75f), 12.0f);
            dl->AddRect(stripMin, stripMax, alpha(IM_COL32_WHITE, 0.04f), 12.0f);
            const float stepSpacing = (stripMax.x - stripMin.x - 80.0f) / 3.0f;
            const float stepX = stripMin.x + 40.0f - 11.0f;
            const float stepY = stripMin.y + 9.0f;
            stagePill(dl, ImVec2(stepX, stepY), "locate jvm", stage >= 0.15f, busy && stage < 0.15f, time, 1,
                      stepSpacing);
            stagePill(dl, ImVec2(stepX + stepSpacing, stepY), "attach", stage >= 0.45f,
                      busy && stage >= 0.15f && stage < 0.45f, time, 2, stepSpacing);
            stagePill(dl, ImVec2(stepX + stepSpacing * 2.0f, stepY), "resolve", stage >= 0.80f,
                      busy && stage >= 0.45f && stage < 0.80f, time, 3, stepSpacing);
            stagePill(dl, ImVec2(stepX + stepSpacing * 3.0f, stepY), "loaded", done, false, time, 4, 0.0f);

            // ------------------------------------------------------ sessions
            boldText(ImVec2(contentX + 2.0f, topY + 212.0f), 15.0f, alpha(kText, 0.92f), "Sessions");
            {
                char count[16];
                snprintf(count, sizeof(count), "%d", static_cast<int>(g_sessions.size()));
                const float labelW = vp::fonts().bold->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, "Sessions").x;
                tag(dl, ImVec2(contentX + labelW + 12.0f, topY + 211.0f), count,
                    g_sessions.empty() ? kTextFaint : kAccentMint, false);
                if (linkButton("rescan", ImVec2(contentX + contentW - 74.0f, topY + 209.0f), kAccentAlt)) {
                    rescanSessions();
                    g_lastScan = time;
                    logActivity(std::to_string(g_sessions.size()) + " game(s) found");
                }
            }

            const float rowY = topY + 240.0f;
            const float rowH = 62.0f;
            if (g_sessions.empty()) {
                // Fills the space two session rows would take, so nothing jumps
                // when a game appears.
                const ImVec2 min(contentX, rowY);
                const ImVec2 max(min.x + contentW, min.y + rowH * 2.0f + 10.0f);
                flatCard(dl, min, max, 14.0f, false);
                const ImVec2 c(min.x + 52.0f, (min.y + max.y) * 0.5f);
                for (int ring = 0; ring < 2; ++ring) {
                    const float p = std::fmod(time * 0.6f + ring * 0.5f, 1.0f);
                    dl->AddCircle(c, 8.0f + p * 22.0f, alpha(kAccentAlt, 0.5f * (1.0f - p)), 32, 1.4f);
                }
                dl->AddCircleFilled(c, 14.0f, alpha(kAccent, 0.22f), 24);
                dl->AddCircleFilled(c, 5.0f, kAccentAlt, 16);
                boldText(ImVec2(min.x + 96.0f, c.y - 22.0f), 16.0f, alpha(kText, 0.95f), "Waiting for Minecraft");
                const std::string hint = std::string("start 1.21.11 (Fabric)") + kDot + "it shows up here on its own";
                smallText(ImVec2(min.x + 96.0f, c.y + 4.0f), alpha(kTextFaint, 0.95f), hint.c_str());
            }
            const int shown = static_cast<int>(std::min<size_t>(g_sessions.size(), 2));
            for (int i = 0; i < shown; ++i) {
                const vp::TargetProcess& session = g_sessions[static_cast<size_t>(i)];
                const ImVec2 min(contentX, rowY + i * (rowH + 10.0f));
                const ImVec2 max(min.x + contentW, min.y + rowH);
                const bool selected = session.pid == g_selectedPid;
                const bool injected = wasInjected(session.pid);
                ImGui::PushID(static_cast<int>(session.pid));
                if (cardButton("##session", min, max, 16.0f, selected)) {
                    g_selectedPid = session.pid;
                }
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !g_workerRunning) {
                    g_selectedPid = session.pid;
                    startInjection();
                }
                ImGui::PopID();

                const ImVec2 tile(min.x + 14.0f, min.y + 13.0f);
                const ImVec2 tileMax(tile.x + 36.0f, tile.y + 36.0f);
                gradientFill(dl, tile, tileMax, alpha(kAccent, selected ? 0.85f : 0.35f),
                             alpha(kAccentAlt, selected ? 0.70f : 0.22f), 10.0f, false);
                dl->AddRect(tile, tileMax, alpha(IM_COL32(255, 255, 255, 255), 0.16f), 10.0f);
                // Little grass-block glyph instead of a letter.
                dl->AddRectFilled(ImVec2(tile.x + 10.0f, tile.y + 10.0f), ImVec2(tileMax.x - 10.0f, tileMax.y - 10.0f),
                                  alpha(kText, 0.25f), 3.0f);
                dl->AddRectFilled(ImVec2(tile.x + 10.0f, tile.y + 10.0f), ImVec2(tileMax.x - 10.0f, tile.y + 16.0f),
                                  alpha(kText, 0.85f), 3.0f, ImDrawFlags_RoundCornersTop);

                std::string title = session.title.empty() ? std::string("Minecraft") : session.title;
                if (title.size() > 38) title = title.substr(0, 36) + "...";
                boldText(ImVec2(min.x + 62.0f, min.y + 12.0f), 15.0f, kText, title.c_str());
                const std::string sub = (session.exeName.empty() ? std::string("java") : session.exeName) + kDot + "pid " +
                                        std::to_string(session.pid) + (selected ? std::string(kDot) + "double-click to inject" : "");
                smallText(ImVec2(min.x + 62.0f, min.y + 34.0f), alpha(kTextFaint, 0.95f), sub.c_str());

                const char* chip = injected ? "injected" : (selected ? "selected" : "detected");
                const ImU32 chipColor = injected ? kAccentMint : (selected ? kAccentAlt : kTextDim);
                const float chipW = vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, chip).x + 28.0f;
                tag(dl, ImVec2(max.x - chipW - 18.0f, min.y + 20.0f), chip, chipColor);
            }
            if (g_sessions.size() > 2) {
                char more[48];
                snprintf(more, sizeof(more), "+%d more running", static_cast<int>(g_sessions.size() - 2));
                smallText(ImVec2(contentX + contentW - 110.0f, topY + 216.0f), alpha(kTextFaint, 0.9f), more);
            }

            // Quick actions: real shortcuts, all clickable.
            boldText(ImVec2(contentX + 2.0f, topY + 394.0f), 15.0f, alpha(kText, 0.92f), "Quick actions");
            // Scan mods and Downloads every two seconds for the Mods tile.
            static double modScan = -10.0;
            static int installedCount = 0;
            static std::wstring installedIn;
            static std::vector<std::wstring> stagedJars;  // jars in Downloads waiting to copy over
            if (time - modScan > 2.0) {
                modScan = time;
                installedCount = 0; installedIn.clear(); stagedJars.clear();
                for (const auto& dir : modsFolders()) {
                    const auto jars = listJars(dir);
                    if (!jars.empty()) { installedCount = static_cast<int>(jars.size()); installedIn = dir; break; }
                }
                if (installedIn.empty() && !modsFolders().empty()) installedIn = modsFolders().front();
                const std::wstring dl = downloadsFolder();
                if (!dl.empty()) {
                    for (const auto& j : listJars(dl)) {
                        const std::wstring name = std::filesystem::path(j).filename().wstring();
                        const std::wstring lower = [&] {
                            std::wstring r; r.reserve(name.size());
                            for (wchar_t c : name) r.push_back(static_cast<wchar_t>(std::towlower(c)));
                            return r;
                        }();
                        if (lower.find(L"fabric") != std::wstring::npos || lower.find(L"mc1.21") != std::wstring::npos ||
                            lower.find(L"1.21.11") != std::wstring::npos) stagedJars.push_back(j);
                        if (stagedJars.size() >= 6) break;
                    }
                }
            }
            struct Action {
                const char* title;
                std::string hint;
                int icon;
                ImU32 tint;
                int kind;  // 0 logs, 1 config, 2 mc folder, 3 freecam
            };
            // Mods tile: shows installed count, or "N in Downloads - click to install"
            // when nothing is installed but there are candidate jars waiting.
            char modHint[64];
            if (installedCount > 0) {
                snprintf(modHint, sizeof(modHint), "%d installed%s", installedCount,
                         stagedJars.empty() ? "" : " - click for Downloads");
            } else if (!stagedJars.empty()) {
                snprintf(modHint, sizeof(modHint), "%zu in Downloads - click to install",
                         stagedJars.size());
            } else {
                snprintf(modHint, sizeof(modHint), "drop a .jar in Downloads");
            }
            const ImU32 modTint = installedCount > 0 ? kAccentMint
                                   : (!stagedJars.empty() ? vp::theme::kAccentAmber : kTextFaint);
            const Action actions[4] = {
                {"Logs", "open the log folder", 1, kAccentAlt, 0},
                {"Client config", "edit config.ini", 2, kAccentPink, 1},
                {"Minecraft folder", "open .minecraft", 0, kAccentMint, 2},
                {"Mods", std::string(modHint), 3, modTint, 3}};
            const float tipGap = 10.0f;
            const float tipW = (contentW - tipGap * 3.0f) / 4.0f;
            for (int i = 0; i < 4; ++i) {
                const ImVec2 min(contentX + i * (tipW + tipGap), topY + 420.0f);
                const ImVec2 max(min.x + tipW, min.y + 62.0f);
                ImGui::PushID(i);
                if (cardButton("##action", min, max, 14.0f)) {
                    switch (actions[i].kind) {
                    case 0: openLogsFolder(); break;
                    case 1: {
                        const std::wstring config = vesperFolder() + L"\\config.ini";
                        if (!fileExists(config)) std::ofstream(std::filesystem::path(config)).flush();
                        openPath(config);
                        break;
                    }
                    case 2: {
                        const std::wstring mc = minecraftFolder();
                        if (!mc.empty()) openPath(mc);
                        break;
                    }
                    case 3:
                        // Click behaviour: if there are staged jars waiting, install
                        // them all. Otherwise open the mods folder (or Downloads if
                        // no mods folder exists yet) so the user can drop files in.
                        if (!stagedJars.empty() && !installedIn.empty()) {
                            std::error_code ec;
                            std::filesystem::create_directories(installedIn, ec);
                            int installed = 0;
                            for (const auto& src : stagedJars) {
                                const std::wstring dest = installedIn + L"\\" + std::filesystem::path(src).filename().wstring();
                                std::filesystem::copy_file(src, dest,
                                                           std::filesystem::copy_options::overwrite_existing, ec);
                                if (!ec) ++installed;
                            }
                            char msg[96];
                            snprintf(msg, sizeof(msg), "installed %d mod(s) to %s", installed,
                                     narrowPath(installedIn).c_str());
                            logActivity(msg);
                            stagedJars.clear();
                            installedCount += installed;
                        } else if (!installedIn.empty()) {
                            openPath(installedIn);
                        } else {
                            const std::wstring dl = downloadsFolder();
                            if (!dl.empty()) openPath(dl);
                        }
                        break;
                    }
                    logActivity(std::string("opened ") + actions[i].title);
                }
                const bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();
                const ImU32 tint = actions[i].tint;
                const ImVec2 iconC(min.x + 31.0f, min.y + 31.0f);
                dl->AddRectFilled(ImVec2(iconC.x - 15.0f, iconC.y - 15.0f), ImVec2(iconC.x + 15.0f, iconC.y + 15.0f),
                                  alpha(tint, hovered ? 0.22f : 0.12f), 9.0f);
                iconGlyph(dl, actions[i].icon, iconC, 6.5f, tint, 1.5f);
                boldText(ImVec2(min.x + 56.0f, min.y + 13.0f), 14.0f, alpha(kText, 0.95f), actions[i].title);
                smallText(ImVec2(min.x + 56.0f, min.y + 33.0f), alpha(kTextFaint, 0.95f), actions[i].hint.c_str());
                chevron(dl, ImVec2(max.x - 18.0f + (hovered ? 2.0f : 0.0f), min.y + 31.0f), 4.0f,
                        alpha(kTextDim, hovered ? 0.95f : 0.4f));
            }
        }

        // ---------------------------------------------------------- settings tab
        if (activeTab == 1) {
            boldText(ImVec2(contentX, topY + 4.0f), 30.0f, kText, "Settings");
            smallText(ImVec2(contentX + 2.0f, topY + 44.0f), alpha(kTextDim, 0.95f),
                      "saved to %LOCALAPPDATA%\\Vesper\\loader.ini");

            // Behaviour toggles.
            const ImVec2 toggleMin(contentX, topY + 74.0f);
            const ImVec2 toggleMax(contentX + contentW, topY + 74.0f + 3 * 50.0f + 16.0f);
            flatGlass(dl, toggleMin, toggleMax, 18.0f, alpha(vp::theme::kPanelSoft, 0.68f),
                                 alpha(vp::theme::kPanel, 0.84f), 0.5f);
            struct Row {
                const char* title;
                const char* hint;
                bool* value;
            };
            Row rows[3] = {{"Auto-inject", "inject as soon as a game is detected", &g_settings.autoInject},
                           {"Close after inject", "quit the loader once the client is in", &g_settings.closeAfterInject},
                           {"Animated background", "turn off to save GPU on weaker PCs", &g_settings.animatedBackground}};
            for (int i = 0; i < 3; ++i) {
                const float y = toggleMin.y + 10.0f + i * 50.0f;
                regText(ImVec2(toggleMin.x + 22.0f, y + 6.0f), kText, rows[i].title);
                smallText(ImVec2(toggleMin.x + 22.0f, y + 26.0f), alpha(kTextFaint, 0.95f), rows[i].hint);
                ImGui::SetCursorScreenPos(ImVec2(toggleMax.x - 72.0f, y + 10.0f));
                ImGui::PushID(i);
                if (vp::ui::Toggle("##toggle", rows[i].value, kAccent)) {
                    saveSettings();
                    logActivity(std::string(rows[i].title) + (*rows[i].value ? " on" : " off"));
                }
                ImGui::PopID();
            }

            // Client DLL.
            const ImVec2 dllMin(contentX, toggleMax.y + 12.0f);
            const ImVec2 dllMax(contentX + contentW, dllMin.y + 112.0f);
            flatGlass(dl, dllMin, dllMax, 18.0f, alpha(vp::theme::kPanelSoft, 0.68f),
                                 alpha(vp::theme::kPanel, 0.84f), 0.5f);
            const std::wstring dll = activeDll();
            const bool dllFound = fileExists(dll);
            smallText(ImVec2(dllMin.x + 22.0f, dllMin.y + 16.0f), alpha(kTextFaint, 1.0f),
                      (std::string("CLIENT DLL") + kDot + (g_settings.customDll.empty() ? "default" : "custom")).c_str());
            ImGui::PushFont(vp::fonts().smallFont);
            ImGui::PushStyleColor(ImGuiCol_Text, vp::theme::vec4(dllFound ? kTextDim : kDanger, 0.95f));
            ImGui::SetCursorScreenPos(ImVec2(dllMin.x + 22.0f, dllMin.y + 34.0f));
            ImGui::PushTextWrapPos(dllMax.x - 22.0f);
            ImGui::TextUnformatted((narrowPath(dll) + kDot + (dllFound ? fileStamp(dll) : std::string("missing"))).c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::SetCursorScreenPos(ImVec2(dllMin.x + 22.0f, dllMax.y - 40.0f));
            if (vp::ui::GhostButton("##browse", "browse...", ImVec2(110.0f, 28.0f)) && browseForDll(GetActiveWindow())) {
                logActivity("dll set to custom file");
            }
            ImGui::SetCursorScreenPos(ImVec2(dllMin.x + 142.0f, dllMax.y - 40.0f));
            if (vp::ui::GhostButton("##resetdll", "use default", ImVec2(110.0f, 28.0f))) {
                g_settings.customDll.clear();
                saveSettings();
                logActivity("dll reset to default");
            }
            ImGui::SetCursorScreenPos(ImVec2(dllMin.x + 262.0f, dllMax.y - 40.0f));
            if (vp::ui::GhostButton("##openlogs", "open logs", ImVec2(110.0f, 28.0f))) {
                openLogsFolder();
            }

            // Keys.
            const ImVec2 keyMin(contentX, dllMax.y + 12.0f);
            ImGui::SetCursorScreenPos(ImVec2(keyMin.x + 4.0f, keyMin.y + 6.0f));
            vp::ui::KeyHint("page down", "menu in game", kAccent);
            ImGui::SetCursorScreenPos(ImVec2(keyMin.x + 200.0f, keyMin.y + 6.0f));
            vp::ui::KeyHint("delete", "unload client", kAccentPink);
            ImGui::SetCursorScreenPos(ImVec2(keyMin.x + 380.0f, keyMin.y + 6.0f));
            vp::ui::KeyHint("enter", "inject", kAccentAlt);

            const ImVec2 keyCardMin(contentX, keyMin.y + 40.0f);
            const ImVec2 keyCardMax(contentX + contentW, keyCardMin.y + 92.0f);
            flatGlass(dl, keyCardMin, keyCardMax, 18.0f, alpha(vp::theme::kPanelSoft, 0.68f),
                                 alpha(vp::theme::kPanel, 0.84f), 0.5f);
            smallText(ImVec2(keyCardMin.x + 22.0f, keyCardMin.y + 14.0f), alpha(kTextFaint, 1.0f), "LICENCE KEY");
            static char keyBuffer[96] = {};
            static bool keyLoaded = false;
            if (!keyLoaded) { snprintf(keyBuffer, sizeof(keyBuffer), "%s", g_settings.key.c_str()); keyLoaded = true; }
            ImGui::PushFont(vp::fonts().smallFont);
            ImGui::SetCursorScreenPos(ImVec2(keyCardMin.x + 22.0f, keyCardMin.y + 36.0f));
            ImGui::SetNextItemWidth(keyCardMax.x - keyCardMin.x - 150.0f);
            if (ImGui::InputTextWithHint("##key", "ESPER-XXXX-XXXX", keyBuffer, sizeof(keyBuffer))) {
                g_settings.key = keyBuffer;
                saveSettings();
            }
            ImGui::PopFont();
            ImGui::SetCursorScreenPos(ImVec2(keyCardMax.x - 116.0f, keyCardMin.y + 34.0f));
            if (vp::ui::GhostButton("##verify", "verify", ImVec2(94.0f, 28.0f))) {
                logActivity(g_settings.key.empty() ? "no key entered" : "key stored - not wired yet");
            }
            smallText(ImVec2(keyCardMin.x + 22.0f, keyCardMin.y + 68.0f), alpha(kTextFaint, 0.85f),
                      g_settings.key.empty() ? "no key set" : "stored locally, checked later");
        }

        const float listBottom = origin.y + size.y - kFooter - 12.0f;
        const auto categoryColor = [](const char* category) {
            if (std::strcmp(category, "Combat") == 0) return kAccentAlt;
            if (std::strcmp(category, "Movement") == 0) return kAccentPink;
            if (std::strcmp(category, "Render") == 0) return IM_COL32(140, 170, 255, 255);
            if (std::strcmp(category, "Player") == 0) return kAccentMint;
            return vp::theme::kAccentAmber;
        };

        // ---------------------------------------------------------- features tab
        if (activeTab == 2) {
            int enabledCount = 0;
            for (const auto& state : g_moduleState) enabledCount += state.enabled ? 1 : 0;
            boldText(ImVec2(contentX, topY + 4.0f), 30.0f, kText, "Features");
            char summary[64];
            snprintf(summary, sizeof(summary), "%d of %d modules on", enabledCount, kModuleCount);
            smallText(ImVec2(contentX + 2.0f, topY + 44.0f), alpha(kTextDim, 0.95f),
                      g_configFound ? (std::string(summary) + kDot + "click a card's ON/OFF chip to toggle - the running DLL picks it up live").c_str()
                                    : "config.ini not found yet - inject once to create it");

            static int featureFilter = 0;
            const char* filters[] = {"All", "On", "Combat", "Movement", "Render", "Player", "World"};
            filterChips("features", filters, 7, &featureFilter, ImVec2(contentX, topY + 70.0f));

            const float listTop = topY + 108.0f;
            ImGui::SetCursorScreenPos(ImVec2(contentX, listTop));
            ImGui::BeginChild("##features", ImVec2(contentW + 10.0f, listBottom - listTop), false,
                              ImGuiWindowFlags_NoBackground);
            {
                ImDrawList* cdl = ImGui::GetWindowDrawList();
                const ImVec2 base = ImGui::GetCursorScreenPos();
                const float gap = 10.0f;
                const float cardW = (contentW - gap) * 0.5f;
                const float cardH = 104.0f;
                int shownCount = 0;
                for (int i = 0; i < kModuleCount; ++i) {
                    const ModuleInfo& info = kModules[i];
                    const ModuleState& state = g_moduleState[i];
                    if (featureFilter == 1 && !state.enabled) continue;
                    if (featureFilter >= 2 && std::strcmp(info.category, filters[featureFilter]) != 0) continue;
                    const ImVec2 min(base.x + (shownCount % 2) * (cardW + gap), base.y + (shownCount / 2) * (cardH + gap));
                    const ImVec2 max(min.x + cardW, min.y + cardH);
                    ++shownCount;

                    flatCard(cdl, min, max, 12.0f, false);
                    if (state.enabled) {
                        gradientFill(cdl, min, max, alpha(kAccentMint, 0.07f), alpha(kAccentMint, 0.0f), 12.0f, false);
                        cdl->AddRect(min, max, alpha(kAccentMint, 0.30f), 12.0f);
                    }
                    boldText(ImVec2(min.x + 16.0f, min.y + 13.0f), 15.0f, kText, info.name);
                    const char* stateLabel = !state.known ? "SET" : (state.enabled ? "ON" : "OFF");
                    const float stateW = vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, stateLabel).x + 28.0f;
                    const ImVec2 togglePos(max.x - stateW - 12.0f, min.y + 12.0f);
                    ImGui::PushID(i);
                    ImGui::SetCursorScreenPos(togglePos);
                    if (ImGui::InvisibleButton("##toggle", ImVec2(stateW, 22.0f))) {
                        const std::string key = std::string(info.key) + ".enabled";
                        const bool next = !state.enabled;
                        if (writeConfigValue(key, next ? "1" : "0")) {
                            g_moduleState[i].enabled = next;
                            g_moduleState[i].known = true;
                            g_configRead = -100.0;  // force rescan next frame
                            logActivity(std::string(info.name) + (next ? " on" : " off"));
                        }
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::PopID();
                    tag(cdl, togglePos, stateLabel, state.enabled ? kAccentMint : kTextFaint);

                    cdl->PushClipRect(min, max, true);
                    wrappedText(ImVec2(min.x + 16.0f, min.y + 37.0f), max.x - 16.0f, alpha(kTextDim, 0.9f), info.description);
                    const float tagW = tag(cdl, ImVec2(min.x + 14.0f, max.y - 32.0f), info.category,
                                           categoryColor(info.category), false);
                    std::string meta = std::to_string(state.settings) + (state.settings == 1 ? " setting" : " settings");
                    if (state.bind > 0) meta += std::string(kDot) + "key " + keyName(state.bind);
                    smallText(ImVec2(min.x + 24.0f + tagW, max.y - 29.0f), alpha(kTextFaint, 0.95f), meta.c_str());
                    cdl->PopClipRect();
                }
                if (shownCount == 0) {
                    smallText(ImVec2(base.x + 4.0f, base.y + 6.0f), alpha(kTextFaint, 0.95f),
                              featureFilter == 1 ? "no modules are on right now" : "nothing in this category");
                }
                ImGui::SetCursorScreenPos(base);
                ImGui::Dummy(ImVec2(contentW, ((shownCount + 1) / 2) * (cardH + gap)));
            }
            ImGui::EndChild();
        }

        // ---------------------------------------------------------- update log tab
        if (activeTab == 3) {
            boldText(ImVec2(contentX, topY + 4.0f), 30.0f, kText, "Update log");
            smallText(ImVec2(contentX + 2.0f, topY + 44.0f), alpha(kTextDim, 0.95f),
                      "what changed in the client and the loader, newest first");
            const float listTop = topY + 74.0f;
            ImGui::SetCursorScreenPos(ImVec2(contentX, listTop));
            ImGui::BeginChild("##updates", ImVec2(contentW + 10.0f, listBottom - listTop), false,
                              ImGuiWindowFlags_NoBackground);
            {
                const char* kinds[] = {"NEW", "FIX", "UI"};
                const ImU32 kindColors[] = {kAccentMint, vp::theme::kAccentAmber, kAccentPink};
                const auto& list = releases();
                for (size_t r = 0; r < list.size(); ++r) {
                    const Release& release = list[r];
                    const DynamicCard card = beginCard(contentW);
                    const float x = card.start.x + 20.0f;
                    const float right = card.start.x + contentW - 20.0f;
                    float y = card.start.y + 16.0f;
                    const float versionW = tag(card.dl, ImVec2(x, y), release.version, r == 0 ? kAccentAlt : kTextDim, false);
                    boldText(ImVec2(x + versionW + 10.0f, y + 1.0f), 16.0f, kText, release.title);
                    const float dateW = vp::fonts().smallFont->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, release.date).x;
                    smallText(ImVec2(right - dateW, y + 3.0f), alpha(kTextFaint, 0.95f), release.date);
                    if (r == 0) tag(card.dl, ImVec2(right - dateW - 72.0f, y), "latest", kAccentMint);
                    y += 36.0f;
                    for (const Change& change : release.changes) {
                        const ImU32 color = kindColors[change.kind];
                        card.dl->AddRectFilled(ImVec2(x, y + 1.0f), ImVec2(x + 38.0f, y + 17.0f), alpha(color, 0.14f), 5.0f);
                        const float kw = vp::fonts().smallFont->CalcTextSizeA(11.0f, FLT_MAX, 0.0f, kinds[change.kind]).x;
                        card.dl->AddText(vp::fonts().smallFont, 11.0f, ImVec2(x + 19.0f - kw * 0.5f, y + 3.0f), color,
                                         kinds[change.kind]);
                        y = wrappedText(ImVec2(x + 50.0f, y), right, alpha(kText, 0.88f), change.text) + 6.0f;
                    }
                    endCard(card, y + 8.0f, false, r == 0 ? kAccentAlt : 0);
                }
            }
            ImGui::EndChild();
        }

        // ---------------------------------------------------------- audit log tab
        if (activeTab == 4) {
            int counts[3] = {0, 0, 0};
            for (const auto& entry : g_audit) ++counts[static_cast<int>(entry.severity)];
            boldText(ImVec2(contentX, topY + 4.0f), 30.0f, kText, "Audit log");
            char summary[96];
            snprintf(summary, sizeof(summary), "%d crash%s, %d error%s, %d warning%s", counts[0], counts[0] == 1 ? "" : "es",
                     counts[1], counts[1] == 1 ? "" : "s", counts[2], counts[2] == 1 ? "" : "s");
            smallText(ImVec2(contentX + 2.0f, topY + 44.0f), alpha(kTextDim, 0.95f),
                      (std::string(summary) + kDot + "JVM dumps, crash reports and client logs").c_str());
            if (linkButton("refresh", ImVec2(contentX + contentW - 76.0f, topY + 10.0f), kAccentAlt)) {
                scanAudit();
                g_auditScan = time;
                logActivity("audit log rescanned");
            }

            static int auditFilter = 0;
            static std::string openKey;
            const char* filters[] = {"All", "Crashes", "Errors", "Warnings"};
            filterChips("audit", filters, 4, &auditFilter, ImVec2(contentX, topY + 70.0f));

            const float listTop = topY + 108.0f;
            ImGui::SetCursorScreenPos(ImVec2(contentX, listTop));
            ImGui::BeginChild("##audit", ImVec2(contentW + 10.0f, listBottom - listTop), false,
                              ImGuiWindowFlags_NoBackground);
            {
                int shownCount = 0;
                for (size_t idx = 0; idx < g_audit.size(); ++idx) {
                    const AuditEntry& entry = g_audit[idx];
                    if (auditFilter > 0 && static_cast<int>(entry.severity) != auditFilter - 1) continue;
                    ++shownCount;
                    const std::string key = entry.source + entry.title + entry.detail;
                    const bool open = key == openKey;
                    const ImU32 sevColor = entry.severity == Severity::Crash   ? kDanger
                                           : entry.severity == Severity::Error ? vp::theme::kAccentAmber
                                                                               : kTextDim;
                    const char* sevLabel = entry.severity == Severity::Crash   ? "CRASH"
                                           : entry.severity == Severity::Error ? "ERROR"
                                                                               : "WARNING";
                    ImGui::PushID(static_cast<int>(idx));
                    const DynamicCard card = beginCard(contentW);
                    ImGui::SetCursorScreenPos(card.start);
                    if (ImGui::InvisibleButton("##row", ImVec2(contentW, 58.0f))) openKey = open ? std::string() : key;
                    const bool hovered = ImGui::IsItemHovered();
                    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

                    const ImVec2 iconC(card.start.x + 30.0f, card.start.y + 29.0f);
                    card.dl->AddCircleFilled(iconC, 15.0f, alpha(sevColor, 0.15f), 24);
                    iconGlyph(card.dl, entry.severity == Severity::Warning ? 4 : 5, iconC, 7.0f, sevColor, 1.5f);

                    const float sevW = vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, sevLabel).x + 28.0f;
                    const float textRight = card.start.x + contentW - sevW - 46.0f;
                    card.dl->PushClipRect(card.start, ImVec2(textRight, card.start.y + 58.0f), true);
                    boldText(ImVec2(card.start.x + 56.0f, card.start.y + 11.0f), 14.0f, kText, entry.title.c_str());
                    std::string sub = entry.stamp;
                    if (entry.count > 1) sub += std::string(kDot) + "seen " + std::to_string(entry.count) + " times";
                    smallText(ImVec2(card.start.x + 56.0f, card.start.y + 33.0f), alpha(kTextFaint, 0.95f), sub.c_str());
                    card.dl->PopClipRect();
                    tag(card.dl, ImVec2(card.start.x + contentW - sevW - 40.0f, card.start.y + 18.0f), sevLabel, sevColor);
                    const ImVec2 chev(card.start.x + contentW - 20.0f, card.start.y + 29.0f);
                    if (open) {
                        card.dl->AddLine(ImVec2(chev.x - 4.0f, chev.y - 2.0f), ImVec2(chev.x, chev.y + 2.0f), kTextDim, 1.6f);
                        card.dl->AddLine(ImVec2(chev.x, chev.y + 2.0f), ImVec2(chev.x + 4.0f, chev.y - 2.0f), kTextDim, 1.6f);
                    } else {
                        chevron(card.dl, chev, 4.0f, alpha(kTextDim, hovered ? 0.95f : 0.5f));
                    }

                    float y = card.start.y + 58.0f;
                    if (open) {
                        const Explanation why = explain(entry);
                        const float x = card.start.x + 22.0f;
                        const float right = card.start.x + contentW - 22.0f;
                        card.dl->AddLine(ImVec2(x, y), ImVec2(right, y), kPanelLine, 1.0f);
                        y += 14.0f;
                        const auto section = [&](const char* label, const std::string& body, ImU32 color, ImFont* font) {
                            smallText(ImVec2(x, y), alpha(kTextFaint, 0.95f), label);
                            y = wrappedText(ImVec2(x, y + 18.0f), right, color, body, font) + 12.0f;
                        };
                        section("WHAT HAPPENED", why.what, kText, vp::fonts().regular);
                        section("DETAIL", entry.detail, alpha(sevColor == kTextDim ? kText : sevColor, 0.95f), nullptr);
                        if (!entry.frame.empty()) section("WHERE", entry.frame, alpha(kTextDim, 0.95f), nullptr);
                        section("WHY IT HAPPENS", why.why, alpha(kText, 0.85f), nullptr);
                        section("WHAT TO DO", why.fix, alpha(kAccentMint, 0.95f), nullptr);
                        // Environment: dense key-value rows, two columns on each line.
                        struct KV { const char* k; const std::string* v; };
                        const KV env[] = {
                            {"Java",     &entry.jre},
                            {"Host",     &entry.host},
                            {"Graphics", &entry.gpu},
                            {"Memory",   &entry.memory},
                            {"Uptime",   &entry.elapsed},
                            {"Thread",   &entry.thread},
                        };
                        bool anyCtx = false;
                        for (const auto& kv : env) anyCtx = anyCtx || !kv.v->empty();
                        if (anyCtx) {
                            smallText(ImVec2(x, y), alpha(kTextFaint, 0.95f), "CONTEXT");
                            y += 18.0f;
                            for (const auto& kv : env) {
                                if (kv.v->empty()) continue;
                                card.dl->AddText(vp::fonts().smallFont, 12.0f, ImVec2(x, y), alpha(kTextDim, 0.9f), kv.k);
                                y = wrappedText(ImVec2(x + 70.0f, y - 1.0f), right, alpha(kText, 0.9f), *kv.v) + 2.0f;
                            }
                            y += 12.0f;
                        }
                        if (!entry.mods.empty()) {
                            char label[64];
                            snprintf(label, sizeof(label), "MODS (%d)", static_cast<int>(entry.mods.size()));
                            smallText(ImVec2(x, y), alpha(kTextFaint, 0.95f), label);
                            y += 18.0f;
                            // Two-column grid to keep this compact; the full list is in copy report.
                            const float col = (right - x) * 0.5f;
                            size_t shown = std::min<size_t>(entry.mods.size(), 20);
                            for (size_t i = 0; i < shown; ++i) {
                                const ImVec2 pos(x + (i % 2 == 0 ? 0.0f : col), y + static_cast<float>(i / 2) * 16.0f);
                                card.dl->AddText(vp::fonts().smallFont, 12.0f, pos, alpha(kTextDim, 0.85f),
                                                 entry.mods[i].c_str());
                            }
                            y += ((shown + 1) / 2) * 16.0f + 10.0f;
                            if (entry.mods.size() > shown) {
                                char more[48];
                                snprintf(more, sizeof(more), "+%d more in copy report",
                                         static_cast<int>(entry.mods.size() - shown));
                                smallText(ImVec2(x, y), alpha(kTextFaint, 0.85f), more);
                                y += 16.0f;
                            }
                        }
                        if (!entry.trace.empty()) {
                            std::string trace;
                            for (const auto& line : entry.trace) trace += line + "\n";
                            trace.pop_back();
                            smallText(ImVec2(x, y), alpha(kTextFaint, 0.95f), "TRACE");
                            const float traceTop = y + 18.0f;
                            y = wrappedText(ImVec2(x + 12.0f, traceTop), right, alpha(kTextDim, 0.85f), trace) + 12.0f;
                            card.dl->AddLine(ImVec2(x + 2.0f, traceTop), ImVec2(x + 2.0f, y - 12.0f), alpha(sevColor, 0.5f), 2.0f);
                        }
                        if (linkButton("open file", ImVec2(x - 6.0f, y), kAccentAlt)) openPath(entry.file);
                        if (linkButton("copy report", ImVec2(x + 90.0f, y), kAccentAlt)) {
                            ImGui::SetClipboardText(auditReport(entry).c_str());
                            logActivity("copied audit report");
                        }
                        y += 34.0f;
                    }
                    endCard(card, y, hovered && !open, entry.severity == Severity::Crash ? kDanger : 0);
                    ImGui::PopID();
                }
                if (shownCount == 0) {
                    const DynamicCard card = beginCard(contentW);
                    const ImVec2 c(card.start.x + 34.0f, card.start.y + 36.0f);
                    card.dl->AddCircleFilled(c, 16.0f, alpha(kAccentMint, 0.15f), 24);
                    checkMark(card.dl, c, 6.0f, kAccentMint, 2.0f);
                    boldText(ImVec2(card.start.x + 64.0f, card.start.y + 16.0f), 15.0f, kText, "Nothing to report");
                    smallText(ImVec2(card.start.x + 64.0f, card.start.y + 38.0f), alpha(kTextFaint, 0.95f),
                              "no crash dumps, crash reports or logged errors found");
                    endCard(card, card.start.y + 72.0f, false);
                }
            }
            ImGui::EndChild();
        }

        // ---------------------------------------------------------- side panel
        {
            const ImVec2 panelMin(origin.x + size.x - kSideWidth + 14.0f, topY);
            const ImVec2 panelMax(origin.x + size.x - 18.0f, origin.y + size.y - kFooter - 12.0f);

            flatCard(dl, panelMin, panelMax, 18.0f, false);

            smallText(ImVec2(panelMin.x + 22.0f, panelMin.y + 20.0f), alpha(kTextFaint, 1.0f), "CLIENT");
            boldText(ImVec2(panelMin.x + 22.0f, panelMin.y + 36.0f), 22.0f, kText, "Esper");
            smallText(ImVec2(panelMin.x + 22.0f, panelMin.y + 64.0f), alpha(kTextFaint, 0.95f),
                      (std::string("1.21.11") + kDot + "fabric" + kDot + "injected dll").c_str());

            // Status block on an inset plate: dot + state, message, progress.
            const float statusY = panelMin.y + 104.0f;
            dl->AddRectFilled(ImVec2(panelMin.x + 12.0f, statusY - 14.0f), ImVec2(panelMax.x - 12.0f, statusY + 92.0f),
                              alpha(kInset, 0.8f), 12.0f);
            dl->AddRect(ImVec2(panelMin.x + 12.0f, statusY - 14.0f), ImVec2(panelMax.x - 12.0f, statusY + 92.0f),
                        alpha(IM_COL32_WHITE, 0.04f), 12.0f);
            const ImU32 statusColor = phase == static_cast<int>(Phase::Failed) ? kDanger
                                       : done                               ? kAccentMint
                                       : busy                               ? kAccentAlt
                                                                            : kTextFaint;
            const char* statusText = phase == static_cast<int>(Phase::Failed) ? "injection failed"
                                      : done                                 ? "client loaded"
                                      : phase == static_cast<int>(Phase::Scanning) ? "scanning"
                                      : phase == static_cast<int>(Phase::Injecting) ? "injecting"
                                                                                    : "idle";
            const float pulse = busy ? 0.55f + 0.45f * std::sin(time * 6.0f) : 1.0f;
            dl->AddCircleFilled(ImVec2(panelMin.x + 26.0f, statusY + 6.0f), 4.0f, alpha(statusColor, pulse), 14);
            dl->AddCircle(ImVec2(panelMin.x + 26.0f, statusY + 6.0f), 8.0f, alpha(statusColor, 0.20f * pulse), 18,
                          1.0f);
            regText(ImVec2(panelMin.x + 40.0f, statusY - 3.0f), alpha(kText, 0.95f), statusText);

            // Message.
            ImGui::PushFont(vp::fonts().smallFont);
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  vp::theme::vec4(phase == static_cast<int>(Phase::Failed) ? kDanger : kTextDim,
                                                  0.92f));
            ImGui::SetCursorScreenPos(ImVec2(panelMin.x + 22.0f, statusY + 24.0f));
            ImGui::PushTextWrapPos(panelMax.x - 22.0f);
            ImGui::TextUnformatted(forcedMessage ? forcedMessage : message().c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ImGui::PopFont();

            // Activity bar.
            progress.target = busy ? (phase == static_cast<int>(Phase::Scanning) ? 0.45f : 0.82f)
                                   : (done ? 1.0f : 0.0f);
            progress.step(dt, 40.0f, 12.0f);

            const ImVec2 barMin(panelMin.x + 22.0f, panelMin.y + 180.0f);
            const ImVec2 barMax(panelMax.x - 22.0f, barMin.y + 6.0f);
            dl->AddRectFilled(barMin, barMax, alpha(IM_COL32(255, 255, 255, 255), 0.06f), 3.0f);
            if (progress.value > 0.02f) {
                const ImVec2 fillMax(barMin.x + (barMax.x - barMin.x) * std::min(progress.value, 1.0f), barMax.y);
                const bool okFill = done && phase != static_cast<int>(Phase::Failed);
                dl->AddRectFilled(ImVec2(barMin.x, barMin.y - 2.0f), ImVec2(fillMax.x, fillMax.y + 2.0f),
                                  alpha(okFill ? kAccentMint : kAccentAlt, 0.12f), 5.0f);
                gradientFill(dl, barMin, fillMax, okFill ? kAccentMint : kAccent, okFill ? kAccentMint : kAccentAlt, 3.0f,
                             true);
            }

            // Real status rows: the DLL that will be injected, and the target.
            {
                const std::wstring dll = activeDll();
                const bool dllFound = fileExists(dll);
                std::string target = "no game selected";
                for (const auto& session : g_sessions) {
                    if (session.pid == g_selectedPid) target = "pid " + std::to_string(session.pid);
                }
                const char* statNames[2] = {"client dll", "target"};
                const std::string statValues[2] = {dllFound ? fileStamp(dll) : std::string("missing"), target};
                const ImU32 statColors[2] = {dllFound ? kAccentMint : kDanger,
                                             g_selectedPid != 0 ? kAccentMint : kTextFaint};
                for (int i = 0; i < 2; ++i) {
                    const float rowY = barMin.y + 34.0f + i * 30.0f;
                    if (i > 0) {
                        dl->AddLine(ImVec2(barMin.x, rowY - 8.0f), ImVec2(barMax.x, rowY - 8.0f), kPanelLine, 1.0f);
                    }
                    dl->AddCircleFilled(ImVec2(barMin.x + 4.0f, rowY + 7.0f), 3.0f, alpha(statColors[i], 0.9f), 12);
                    smallText(ImVec2(barMin.x + 16.0f, rowY), alpha(kTextDim, 0.95f), statNames[i]);
                    ImGui::PushFont(vp::fonts().smallFont);
                    const float valueWidth = ImGui::CalcTextSize(statValues[i].c_str()).x;
                    ImGui::PopFont();
                    smallText(ImVec2(barMax.x - valueWidth, rowY), alpha(kText, 0.8f), statValues[i].c_str());
                }
            }

            // Activity log, newest first: timestamp dimmed, text brighter.
            smallText(ImVec2(barMin.x, barMin.y + 100.0f), alpha(kTextFaint, 0.85f), "ACTIVITY");
            {
                const float logTop = barMin.y + 120.0f;
                const float logBottom = panelMax.y - 54.0f - 58.0f - 14.0f;
                dl->AddRectFilled(ImVec2(panelMin.x + 12.0f, logTop - 6.0f), ImVec2(panelMax.x - 12.0f, logBottom),
                                  alpha(kInset, 0.6f), 10.0f);
                const std::vector<std::string> lines = activity();
                dl->PushClipRect(ImVec2(panelMin.x + 12.0f, logTop - 6.0f), ImVec2(panelMax.x - 16.0f, logBottom), true);
                const size_t fit = static_cast<size_t>(std::max(0.0f, (logBottom - logTop - 4.0f) / 18.0f));
                for (size_t i = 0; i < lines.size() && i < fit; ++i) {
                    const float ly = logTop + i * 18.0f;
                    const float fadeOut = 1.0f - 0.12f * static_cast<float>(i);
                    const std::string& line = lines[i];
                    const size_t gap = line.find("  ");
                    const std::string stamp = gap == std::string::npos ? std::string() : line.substr(0, gap);
                    const std::string body = gap == std::string::npos ? line : line.substr(gap + 2);
                    dl->AddText(vp::fonts().smallFont, 12.0f, ImVec2(barMin.x, ly + 1.0f), alpha(kTextFaint, 0.8f * fadeOut),
                                stamp.c_str());
                    smallText(ImVec2(barMin.x + 52.0f, ly), alpha(i == 0 ? kText : kTextDim, 0.95f * fadeOut),
                              body.c_str());
                }
                dl->PopClipRect();
            }

            // Inject button.
            const ImVec2 buttonSize(panelMax.x - panelMin.x - 44.0f, 54.0f);
            ImGui::SetCursorScreenPos(
                ImVec2(panelMin.x + 22.0f, panelMax.y - buttonSize.y - 58.0f));

            ImU32 from = kAccent;
            ImU32 to = kAccentAlt;
            const char* label = "INJECT";
            if (busy) {
                label = "INJECTING";
                to = kAccentPink;
            } else if (done) {
                label = "INJECTED";
                from = IM_COL32(46, 160, 118, 255);
                to = kAccentMint;
            } else if (phase == static_cast<int>(Phase::Failed)) {
                label = "RETRY";
                from = kAccentPink;
                to = kDanger;
            }

            glow.target = busy ? 1.0f : 0.0f;
            glow.step(dt, 30.0f, 10.0f);
            ImGui::BeginDisabled(busy);
            if (primaryButton("##inject", label, ImVec2(panelMin.x + 22.0f, panelMax.y - buttonSize.y - 58.0f),
                              buttonSize, from, to, busy ? 1 : (done ? 2 : 0), time)) {
                startInjection();
            }
            ImGui::EndDisabled();

            // Shine sweep across the button while injecting.
            if (busy) {
                const ImVec2 bmin(panelMin.x + 22.0f, panelMax.y - buttonSize.y - 58.0f);
                const ImVec2 bmax(bmin.x + buttonSize.x, bmin.y + buttonSize.y);
                const float sweep = bmin.x + std::fmod(time * 220.0f, buttonSize.x + 120.0f) - 60.0f;
                dl->PushClipRect(bmin, bmax, true);
                dl->AddRectFilledMultiColor(ImVec2(sweep, bmin.y), ImVec2(sweep + 54.0f, bmax.y),
                                            alpha(kText, 0.0f), alpha(kText, 0.10f), alpha(kText, 0.10f),
                                            alpha(kText, 0.0f));
                dl->PopClipRect();
            }

            ImGui::SetCursorScreenPos(ImVec2(panelMin.x + 22.0f, panelMax.y - 44.0f));
            vp::ui::KeyHint("page down", "menu", kAccentAlt);
            ImGui::SetCursorScreenPos(ImVec2(panelMin.x + 150.0f, panelMax.y - 44.0f));
            vp::ui::KeyHint("delete", "unload", kAccentPink);
        }

        // ---------------------------------------------------------- footer
        dl->AddLine(ImVec2(origin.x + kRailWidth, origin.y + size.y - kFooter),
                    ImVec2(origin.x + size.x, origin.y + size.y - kFooter), kPanelLine, 1.0f);
        {
            // Keyboard hints as little keycaps.
            float fx = origin.x + kRailWidth + 26.0f;
            const float fy = origin.y + size.y - 32.0f;
            const char* keys[3][2] = {{"esc", "close"}, {"enter", "inject"}, {"drag", "top bar to move"}};
            for (const auto& key : keys) {
                const float kw = vp::fonts().smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, key[0]).x + 14.0f;
                dl->AddRectFilled(ImVec2(fx, fy), ImVec2(fx + kw, fy + 20.0f), alpha(IM_COL32_WHITE, 0.05f), 5.0f);
                dl->AddRect(ImVec2(fx, fy), ImVec2(fx + kw, fy + 20.0f), alpha(IM_COL32_WHITE, 0.10f), 5.0f);
                dl->AddText(vp::fonts().smallFont, 12.0f, ImVec2(fx + 7.0f, fy + 3.0f), alpha(kTextDim, 0.9f), key[0]);
                smallText(ImVec2(fx + kw + 7.0f, fy + 2.0f), alpha(kTextFaint, 0.8f), key[1]);
                fx += kw + 7.0f + vp::fonts().smallFont->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, key[1]).x + 20.0f;
            }
            const char* scope = "single player + servers";
            const float sw = vp::fonts().smallFont->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, scope).x;
            smallText(ImVec2(origin.x + size.x - sw - 22.0f, fy + 2.0f), alpha(kTextFaint, 0.7f), scope);
        }

        // ---------------------------------------------------------- splash
        {
            constexpr float kSplash = 1.15f;
            if (time < kSplash) {
                const float fade = time > 0.9f ? std::clamp(1.0f - (time - 0.9f) / 0.25f, 0.0f, 1.0f) : 1.0f;
                dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y),
                                  alpha(IM_COL32(8, 7, 9, 255), fade));
                dl->AddRectFilledMultiColor(origin, ImVec2(origin.x + size.x, origin.y + 200.0f),
                                            alpha(kAccent, 0.12f * fade), alpha(kAccent, 0.12f * fade),
                                            alpha(kAccent, 0.0f), alpha(kAccent, 0.0f));
                ImFont* mark = vp::fonts().bold;
                const ImVec2 markSize = mark->CalcTextSizeA(52.0f, FLT_MAX, 0.0f, "ESPER");
                const ImVec2 markPos(origin.x + (size.x - markSize.x) * 0.5f, origin.y + size.y * 0.5f - 46.0f);
                vp::theme::drawGradientText(dl, mark, 52.0f, markPos, "ESPER", alpha(kAccent, fade),
                                            alpha(kAccentAlt, fade));
                const ImVec2 lineMin(origin.x + size.x * 0.5f - 60.0f, markPos.y + 74.0f);
                dl->AddRectFilled(lineMin, ImVec2(lineMin.x + 120.0f, lineMin.y + 2.0f),
                                  alpha(IM_COL32(255, 255, 255, 255), 0.10f * fade), 1.0f);
                dl->AddRectFilled(lineMin, ImVec2(lineMin.x + 120.0f * std::clamp(time / kSplash, 0.0f, 1.0f),
                                                  lineMin.y + 2.0f), alpha(kAccentAlt, 0.9f * fade), 1.0f);
            }
        }

        ImGui::End();
        ImGui::PopStyleVar();

        ImGui::Render();
        glViewport(0, 0, width, height);
        glClearColor(0.03f, 0.02f, 0.05f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SwapBuffers(GetDC(window));
    }

    if (g_worker.joinable()) {
        g_worker.join();
    }
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    aurora.shutdown();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(context);
    vp::logf("[injector] exit");
    return 0;
}

