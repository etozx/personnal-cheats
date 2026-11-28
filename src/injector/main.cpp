#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <commdlg.h>

#include <atomic>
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
    default:
        iconGear(dl, c, s, col, th);
        break;
    }
}

// -------------------------------------------------------------------- pieces
constexpr ImU32 kSurface = IM_COL32(17, 17, 21, 255);
constexpr ImU32 kSurfaceHover = IM_COL32(24, 24, 29, 255);
constexpr ImU32 kBorder = IM_COL32(255, 255, 255, 14);
constexpr ImU32 kBorderStrong = IM_COL32(255, 92, 138, 64);

void flatCard(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, bool hovered) {
    dl->AddRectFilled(ImVec2(min.x - 1.0f, min.y + 2.0f), ImVec2(max.x + 1.0f, max.y + 3.0f),
                      alpha(IM_COL32(0, 0, 0, 255), 0.28f), rounding + 1.5f);
    dl->AddRectFilled(min, max, hovered ? kSurfaceHover : kSurface, rounding);
    dl->AddRectFilled(min, ImVec2(max.x, min.y + 1.0f),
                      alpha(IM_COL32(255, 255, 255, 255), hovered ? 0.11f : 0.06f), rounding,
                      ImDrawFlags_RoundCornersTop);
    dl->AddRect(min, max, hovered ? kBorderStrong : kBorder, rounding, 0, 1.0f);
}

void flatGlass(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, ImU32, ImU32, float) {
    flatCard(dl, min, max, std::min(rounding, 12.0f));
}

void noShadow(ImDrawList*, ImVec2, ImVec2, float, ImU32, float, int) {}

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
        dl->AddRectFilled(min, max, alpha(kAccent, 0.14f), 8.0f);
        dl->AddRectFilled(ImVec2(min.x, min.y + 9.0f), ImVec2(min.x + 3.0f, max.y - 9.0f), kAccent, 2.0f);
    } else if (hovered) {
        dl->AddRectFilled(min, max, IM_COL32(255, 255, 255, 12), 8.0f);
    }
    const ImU32 iconColor = selected ? kText : (hovered ? kTextDim : alpha(kTextDim, 0.75f));
    iconGlyph(dl, kind, ImVec2(min.x + 22.0f, min.y + size.y * 0.5f), 7.5f, iconColor, 1.6f);
    dl->AddText(vp::fonts().medium ? vp::fonts().medium : vp::fonts().regular, 14.5f,
                ImVec2(min.x + 42.0f, min.y + 11.0f), selected ? kText : iconColor, tip);
    (void)time;
    if (clicked) {
        *active = index;
    }
    return clicked;
}

void stagePill(ImDrawList* dl, ImVec2 pos, const char* label, bool done, bool active, float time) {
    const float width = 86.0f;
    const ImVec2 min = pos;
    const ImVec2 max(pos.x + width, pos.y + 24.0f);
    const float pulse = active ? 0.55f + 0.45f * std::sin(time * 5.0f) : 1.0f;

    if (done || active) {
        dl->AddRectFilled(ImVec2(min.x - 2.0f, min.y - 1.0f), ImVec2(max.x + 2.0f, max.y + 2.0f),
                          alpha(done ? kAccentMint : kAccentAlt, 0.10f * pulse), 14.0f);
    }
    if (done) {
        dl->AddRectFilled(min, max, alpha(kAccentMint, 0.14f), 12.0f);
        dl->AddRect(min, max, alpha(kAccentMint, 0.42f), 12.0f);
    } else if (active) {
        dl->AddRectFilled(min, max, alpha(kAccentAlt, 0.10f * pulse), 12.0f);
        dl->AddRect(min, max, alpha(kAccentAlt, 0.34f * pulse), 12.0f);
    } else {
        dl->AddRectFilled(min, max, alpha(IM_COL32(255, 255, 255, 255), 0.03f), 12.0f);
        dl->AddRect(min, max, alpha(IM_COL32(255, 255, 255, 255), 0.07f), 12.0f);
    }

    const ImU32 dot = done ? kAccentMint : (active ? kAccentAlt : alpha(kTextFaint, 0.8f));
    dl->AddCircleFilled(ImVec2(min.x + 13.0f, min.y + 12.0f), 3.0f, dot, 12);
    ImGui::GetWindowDrawList()->AddText(vp::fonts().smallFont, 12.0f, ImVec2(min.x + 23.0f, min.y + 6.0f),
                                        done ? alpha(kText, 0.95f)
                                             : (active ? alpha(kText, 0.9f) : alpha(kTextFaint, 0.95f)),
                                        label);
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
        // Flat editorial background: near-black with one faint crimson wash.
        dl->AddRectFilledMultiColor(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(13, 13, 16, 255),
                                    IM_COL32(13, 13, 16, 255), IM_COL32(7, 7, 9, 255), IM_COL32(7, 7, 9, 255));
        dl->AddRectFilledMultiColor(origin, ImVec2(origin.x + size.x, origin.y + 220.0f), alpha(kAccent, 0.09f),
                                    alpha(kAccent, 0.09f), alpha(kAccent, 0.0f), alpha(kAccent, 0.0f));

        // ---------------------------------------------------------- title bar
        // Soft top scrim first, so the wordmark and controls sit above it.
        dl->AddRectFilledMultiColor(ImVec2(origin.x, origin.y), ImVec2(origin.x + size.x, origin.y + kTitleBar),
                                    alpha(vp::theme::kVoid, 0.62f), alpha(vp::theme::kVoid, 0.62f),
                                    alpha(vp::theme::kVoid, 0.0f), alpha(vp::theme::kVoid, 0.0f));

        // Wordmark: bare ESPER in blood to rose, soft crimson wash behind it.
        {
            dl->AddRectFilled(ImVec2(origin.x + 12.0f, origin.y + 2.0f), ImVec2(origin.x + 132.0f, origin.y + 42.0f),
                              alpha(kAccent, 0.10f), 12.0f);
            vp::theme::drawGradientText(dl, vp::fonts().bold, 21.0f, ImVec2(origin.x + 20.0f, origin.y + 8.0f),
                                        "ESPER", kAccent, kAccentAlt);
            smallText(ImVec2(origin.x + 21.0f, origin.y + 30.0f), alpha(kAccentAlt, 0.75f), "loader v2 - 1.21.11");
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

        // Left rail separator.
        dl->AddLine(ImVec2(origin.x + kRailWidth, origin.y + kTitleBar),
                    ImVec2(origin.x + kRailWidth, origin.y + size.y), kPanelLine, 1.0f);

        // ---------------------------------------------------------- nav rail
        // Sidebar surface + labelled navigation.
        dl->AddRectFilled(ImVec2(origin.x, origin.y + kTitleBar), ImVec2(origin.x + kRailWidth, origin.y + size.y),
                          IM_COL32(10, 10, 12, 235));
        smallText(ImVec2(origin.x + 24.0f, origin.y + 66.0f), alpha(kTextFaint, 0.9f), "MENU");
        const float railTop = origin.y + 88.0f;
        railItem("##tab0", 0, &activeTab, origin.x, railTop, 0, "Home", time);
        railItem("##tab1", 1, &activeTab, origin.x, railTop + 44.0f, 3, "Settings", time);

        // Sidebar footer: version + a quick link to the logs.
        smallText(ImVec2(origin.x + 24.0f, origin.y + size.y - kFooter - 46.0f), alpha(kTextFaint, 0.9f),
                  "Vesper 1.0  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  1.21.11");
        ImGui::SetCursorScreenPos(ImVec2(origin.x + 20.0f, origin.y + size.y - kFooter - 26.0f));
        ImGui::PushFont(vp::fonts().smallFont);
        ImGui::PushStyleColor(ImGuiCol_Button, vp::theme::vec4(kAccent, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vp::theme::vec4(kAccent, 0.14f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, vp::theme::vec4(kAccent, 0.24f));
        ImGui::PushStyleColor(ImGuiCol_Text, vp::theme::vec4(kAccentAlt, 0.95f));
        if (ImGui::Button("Open logs  >", ImVec2(110.0f, 20.0f))) openLogsFolder();
        ImGui::PopStyleColor(4);
        ImGui::PopFont();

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

            noShadow(dl, heroMin, heroMax, 24.0f, alpha(kAccent, 0.30f), 22.0f, 8);
            flatGlass(dl, heroMin, heroMax, 24.0f, alpha(vp::theme::kPanelSoft, 0.80f),
                                 alpha(vp::theme::kPanel, 0.92f), 0.7f);

            smallText(ImVec2(heroMin.x + 26.0f, heroMin.y + 22.0f), alpha(kAccentAlt, 0.9f), "HOME");

            ImGui::PushFont(vp::fonts().display);
            vp::theme::drawGradientText(dl, vp::fonts().display, 54.0f, ImVec2(heroMin.x + 24.0f, heroMin.y + 38.0f),
                                        "ESPER", kAccent, alpha(kAccentAlt, 0.95f));
            ImGui::PopFont();

            smallText(ImVec2(heroMin.x + 27.0f, heroMin.y + 106.0f), alpha(kTextDim, 0.95f),
                      "Minecraft 1.21.11 (Fabric) client  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  pick a game below and inject");

            // Status ring: fills as the injection advances.
            {
                const ImVec2 ring(heroMax.x - 84.0f, heroMin.y + 92.0f);
                float ringValue = 0.0f;
                if (phase == static_cast<int>(Phase::Scanning)) ringValue = 0.35f;
                else if (phase == static_cast<int>(Phase::Injecting)) ringValue = 0.7f;
                else if (done) ringValue = 1.0f;
                dl->AddCircle(ring, 38.0f, IM_COL32(255, 255, 255, 18), 64, 6.0f);
                const ImU32 ringColor = phase == static_cast<int>(Phase::Failed) ? kDanger : (done ? kAccentMint : kAccent);
                if (ringValue > 0.0f) {
                    vp::ui::ProgressRing(dl, ring, 38.0f, ringValue, ringColor, 6.0f);
                } else if (phase == static_cast<int>(Phase::Failed)) {
                    dl->AddCircle(ring, 38.0f, alpha(kDanger, 0.8f), 64, 6.0f);
                }
                const char* ringLabel = done ? "ready" : (busy ? "working" : (phase == static_cast<int>(Phase::Failed) ? "failed" : "idle"));
                const ImVec2 labelSize = vp::fonts().smallFont->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, ringLabel);
                dl->AddText(vp::fonts().smallFont, 13.0f, ImVec2(ring.x - labelSize.x * 0.5f, ring.y - 7.0f),
                            done ? kAccentMint : kTextDim, ringLabel);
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

            const float pillY = heroMin.y + 146.0f;
            stagePill(dl, ImVec2(heroMin.x + 26.0f, pillY), "locate jvm", stage >= 0.15f, busy && stage < 0.15f, time);
            stagePill(dl, ImVec2(heroMin.x + 120.0f, pillY), "attach", stage >= 0.45f,
                      busy && stage >= 0.15f && stage < 0.45f, time);
            stagePill(dl, ImVec2(heroMin.x + 214.0f, pillY), "resolve", stage >= 0.80f,
                      busy && stage >= 0.45f && stage < 0.80f, time);
            stagePill(dl, ImVec2(heroMin.x + 308.0f, pillY), "loaded", done, false, time);

            // ------------------------------------------------------ sessions
            smallText(ImVec2(contentX + 4.0f, topY + 216.0f), alpha(kTextFaint, 1.0f), "SESSIONS");
            {
                ImGui::SetCursorScreenPos(ImVec2(contentX + contentW - 70.0f, topY + 211.0f));
                ImGui::PushFont(vp::fonts().smallFont);
                ImGui::PushStyleColor(ImGuiCol_Button, vp::theme::vec4(kAccent, 0.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vp::theme::vec4(kAccent, 0.18f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, vp::theme::vec4(kAccent, 0.30f));
                ImGui::PushStyleColor(ImGuiCol_Text, vp::theme::vec4(kAccentAlt, 0.95f));
                if (ImGui::Button("rescan", ImVec2(66.0f, 20.0f))) {
                    rescanSessions();
                    g_lastScan = time;
                    logActivity(std::to_string(g_sessions.size()) + " game(s) found");
                }
                ImGui::PopStyleColor(4);
                ImGui::PopFont();
            }

            const float rowY = topY + 240.0f;
            const float rowH = 62.0f;
            if (g_sessions.empty()) {
                const ImVec2 min(contentX, rowY);
                const ImVec2 max(min.x + contentW, min.y + rowH);
                flatGlass(dl, min, max, 16.0f, alpha(vp::theme::kPanelSoft, 0.50f),
                                     alpha(vp::theme::kPanel, 0.72f), 0.35f);
                const float pulse = 0.5f + 0.5f * std::sin(time * 2.2f);
                dl->AddCircle(ImVec2(min.x + 32.0f, min.y + rowH * 0.5f), 9.0f + pulse * 5.0f,
                              alpha(kAccentAlt, 0.45f * (1.0f - pulse)), 24, 1.4f);
                dl->AddCircleFilled(ImVec2(min.x + 32.0f, min.y + rowH * 0.5f), 4.0f, alpha(kAccentAlt, 0.8f), 12);
                boldText(ImVec2(min.x + 62.0f, min.y + 13.0f), 14.0f, alpha(kText, 0.9f), "Waiting for Minecraft");
                smallText(ImVec2(min.x + 62.0f, min.y + 34.0f), alpha(kTextFaint, 0.95f),
                          "start 1.21.11 (Fabric) - it shows up here on its own");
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
                vp::theme::gradientRect(dl, tile, tileMax, alpha(kAccent, selected ? 0.60f : 0.30f),
                                        alpha(kAccentAlt, selected ? 0.45f : 0.20f), 10.0f);
                dl->AddRect(tile, tileMax, alpha(IM_COL32(255, 255, 255, 255), 0.14f), 10.0f);
                boldText(ImVec2(tile.x + 11.0f, tile.y + 9.0f), 16.0f, alpha(kText, 0.85f), "M");

                std::string title = session.title.empty() ? std::string("Minecraft") : session.title;
                if (title.size() > 38) title = title.substr(0, 36) + "...";
                boldText(ImVec2(min.x + 62.0f, min.y + 13.0f), 14.0f, kText, title.c_str());
                const std::string sub = (session.exeName.empty() ? std::string("java") : session.exeName) + "  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  pid " +
                                        std::to_string(session.pid) + (selected ? "  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  double-click to inject" : "");
                smallText(ImVec2(min.x + 62.0f, min.y + 34.0f), alpha(kTextFaint, 0.95f), sub.c_str());

                const char* chip = injected ? "injected" : (selected ? "selected" : "detected");
                const ImU32 chipColor = injected ? kAccentMint : (selected ? kAccent : kAccentAlt);
                const float chipW = 30.0f + static_cast<float>(std::strlen(chip)) * 6.0f;
                const ImVec2 chipMin(max.x - chipW - 18.0f, min.y + 20.0f);
                dl->AddRectFilled(chipMin, ImVec2(chipMin.x + chipW, chipMin.y + 22.0f), alpha(chipColor, 0.13f), 11.0f);
                dl->AddRect(chipMin, ImVec2(chipMin.x + chipW, chipMin.y + 22.0f), alpha(chipColor, 0.34f), 11.0f);
                dl->AddCircleFilled(ImVec2(chipMin.x + 12.0f, chipMin.y + 11.0f), 2.6f, chipColor, 12);
                smallText(ImVec2(chipMin.x + 20.0f, chipMin.y + 5.0f), alpha(chipColor, 0.95f), chip);
            }
            if (g_sessions.size() > 2) {
                char more[48];
                snprintf(more, sizeof(more), "+%d more running", static_cast<int>(g_sessions.size() - 2));
                smallText(ImVec2(contentX + contentW - 110.0f, topY + 216.0f), alpha(kTextFaint, 0.9f), more);
            }

            // Quick actions: real shortcuts, all clickable.
            smallText(ImVec2(contentX + 4.0f, topY + 398.0f), alpha(kTextFaint, 1.0f), "QUICK ACTIONS");
            struct Action {
                const char* title;
                const char* hint;
                int icon;
            };
            const Action actions[3] = {{"Logs", "open the log folder", 1},
                                       {"Client config", "edit config.ini", 2},
                                       {"Minecraft folder", "open .minecraft", 0}};
            const float tipGap = 10.0f;
            const float tipW = (contentW - tipGap * 2.0f) / 3.0f;
            for (int i = 0; i < 3; ++i) {
                const ImVec2 min(contentX + i * (tipW + tipGap), topY + 420.0f);
                const ImVec2 max(min.x + tipW, min.y + 62.0f);
                ImGui::PushID(i);
                if (cardButton("##action", min, max, 14.0f)) {
                    if (i == 0) {
                        openLogsFolder();
                    } else if (i == 1) {
                        const std::wstring config = vesperFolder() + L"\\config.ini";
                        if (!fileExists(config)) std::ofstream(std::filesystem::path(config)).flush();
                        openPath(config);
                    } else {
                        wchar_t* roaming = nullptr;
                        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
                            openPath(std::wstring(roaming) + L"\\.minecraft");
                            CoTaskMemFree(roaming);
                        }
                    }
                    logActivity(std::string("opened ") + actions[i].title);
                }
                const bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();
                iconGlyph(dl, actions[i].icon, ImVec2(min.x + 22.0f, min.y + 22.0f), 7.0f,
                          hovered ? kText : alpha(vp::theme::accentFor(i + 1), 0.95f), 1.5f);
                smallText(ImVec2(min.x + 38.0f, min.y + 15.0f), alpha(kText, 0.95f), actions[i].title);
                smallText(ImVec2(min.x + 16.0f, min.y + 38.0f), alpha(kTextFaint, 0.95f), actions[i].hint);
                dl->AddText(vp::fonts().smallFont, 14.0f, ImVec2(max.x - 22.0f, min.y + 13.0f),
                            alpha(kTextFaint, hovered ? 0.95f : 0.45f), ">");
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
                      g_settings.customDll.empty() ? "CLIENT DLL  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  default" : "CLIENT DLL  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  custom");
            ImGui::PushFont(vp::fonts().smallFont);
            ImGui::PushStyleColor(ImGuiCol_Text, vp::theme::vec4(dllFound ? kTextDim : kDanger, 0.95f));
            ImGui::SetCursorScreenPos(ImVec2(dllMin.x + 22.0f, dllMin.y + 34.0f));
            ImGui::PushTextWrapPos(dllMax.x - 22.0f);
            ImGui::TextUnformatted((narrowPath(dll) + (dllFound ? "  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  " + fileStamp(dll) : "  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  missing")).c_str());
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

        // ---------------------------------------------------------- side panel
        {
            const ImVec2 panelMin(origin.x + size.x - kSideWidth + 14.0f, topY);
            const ImVec2 panelMax(origin.x + size.x - 18.0f, origin.y + size.y - kFooter - 12.0f);

            noShadow(dl, panelMin, panelMax, 24.0f, alpha(kAccentPink, 0.20f), 20.0f, 7);
            flatGlass(dl, panelMin, panelMax, 24.0f, alpha(vp::theme::kPanelSoft, 0.86f),
                                 alpha(vp::theme::kPanel, 0.94f), 0.8f);

            smallText(ImVec2(panelMin.x + 22.0f, panelMin.y + 22.0f), alpha(kTextFaint, 1.0f), "CLIENT");
            boldText(ImVec2(panelMin.x + 22.0f, panelMin.y + 38.0f), 22.0f, kAccentAlt, "Esper");
            smallText(ImVec2(panelMin.x + 22.0f, panelMin.y + 68.0f), alpha(kTextFaint, 0.95f),
                      "1.21.11 ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â· fabric ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â· injected dll");

            // Status row.
            const float statusY = panelMin.y + 104.0f;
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

            const ImVec2 barMin(panelMin.x + 22.0f, panelMin.y + 186.0f);
            const ImVec2 barMax(panelMax.x - 22.0f, barMin.y + 5.0f);
            dl->AddRectFilled(barMin, barMax, alpha(IM_COL32(255, 255, 255, 255), 0.06f), 3.0f);
            if (progress.value > 0.001f) {
                dl->AddRectFilled(barMin, ImVec2(barMin.x + (barMax.x - barMin.x) * progress.value, barMax.y),
                                  alpha(kAccentAlt, 0.9f), 3.0f);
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
                    dl->AddCircleFilled(ImVec2(barMin.x + 4.0f, rowY + 6.0f), 2.6f, alpha(statColors[i], 0.85f), 12);
                    smallText(ImVec2(barMin.x + 14.0f, rowY), alpha(kTextDim, 0.9f), statNames[i]);
                    ImGui::PushFont(vp::fonts().smallFont);
                    const float valueWidth = ImGui::CalcTextSize(statValues[i].c_str()).x;
                    ImGui::PopFont();
                    smallText(ImVec2(barMax.x - valueWidth, rowY), alpha(kTextFaint, 0.9f), statValues[i].c_str());
                }
            }

            // Activity log, newest first.
            smallText(ImVec2(barMin.x, barMin.y + 100.0f), alpha(kTextFaint, 0.85f), "ACTIVITY");
            {
                const std::vector<std::string> lines = activity();
                for (size_t i = 0; i < lines.size() && i < 6; ++i) {
                    smallText(ImVec2(barMin.x, barMin.y + 118.0f + i * 17.0f),
                              alpha(i == 0 ? kTextDim : kTextFaint, i == 0 ? 0.95f : 0.75f), lines[i].c_str());
                }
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
                from = kAccentMint;
            } else if (phase == static_cast<int>(Phase::Failed)) {
                label = "RETRY";
                from = kAccentPink;
                to = kDanger;
            }

            glow.target = busy ? 1.0f : 0.0f;
            glow.step(dt, 30.0f, 10.0f);
            ImGui::BeginDisabled(busy);
            if (vp::ui::AccentButton("##inject", label, buttonSize, from, to, 16.0f)) {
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
        dl->AddLine(ImVec2(origin.x, origin.y + size.y - kFooter),
                    ImVec2(origin.x + size.x, origin.y + size.y - kFooter), kPanelLine, 1.0f);
        smallText(ImVec2(origin.x + kRailWidth + 26.0f, origin.y + size.y - 27.0f), alpha(kTextFaint, 0.55f),
                  "esc to close  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  enter to inject  ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  drag the top bar to move");
        smallText(ImVec2(origin.x + size.x - 120.0f, origin.y + size.y - 27.0f), alpha(kTextFaint, 0.55f),
                  "single player + servers");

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

