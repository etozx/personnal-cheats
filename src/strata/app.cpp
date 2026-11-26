#include <windows.h>
#include <windowsx.h>
#include <GL/gl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <psapi.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_win32.h"

#include "strata/app.h"
#include "strata/auth.h"
#include "strata/mc.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

// ------------------------------------------------------------------ palette
// Near-black surfaces with a single saturated orange, the way a modern client
// launcher reads at a glance.
constexpr ImU32 kBg = IM_COL32(10, 10, 12, 255);
constexpr ImU32 kSurface = IM_COL32(20, 20, 23, 255);
constexpr ImU32 kSurface2 = IM_COL32(26, 26, 30, 255);
constexpr ImU32 kRail = IM_COL32(14, 14, 16, 255);
constexpr ImU32 kInput = IM_COL32(24, 24, 27, 255);
constexpr ImU32 kBorder = IM_COL32(44, 44, 50, 255);
constexpr ImU32 kBorderSoft = IM_COL32(33, 33, 38, 255);
ImU32 kText = IM_COL32(245, 245, 247, 255);
constexpr ImU32 kMuted = IM_COL32(161, 161, 170, 255);
constexpr ImU32 kFaint = IM_COL32(107, 107, 117, 255);
constexpr ImU32 kPrimary = IM_COL32(249, 115, 22, 255);
constexpr ImU32 kPrimaryEdge = IM_COL32(154, 52, 18, 255);
constexpr ImU32 kPrimaryHover = IM_COL32(251, 146, 60, 255);
constexpr ImU32 kBlossom = IM_COL32(233, 166, 181, 255);
constexpr ImU32 kGreen = IM_COL32(34, 197, 94, 255);
constexpr ImU32 kGreenEdge = IM_COL32(20, 116, 57, 255);
constexpr ImU32 kGreenHover = IM_COL32(52, 211, 118, 255);
constexpr ImU32 kGold = IM_COL32(245, 190, 79, 255);
constexpr ImU32 kDanger = IM_COL32(180, 52, 52, 255);
constexpr ImU32 kDangerEdge = IM_COL32(112, 32, 32, 255);
constexpr ImU32 kDangerHover = IM_COL32(204, 66, 66, 255);
constexpr ImU32 kWarning = IM_COL32(217, 162, 63, 255);
constexpr ImU32 kLink = IM_COL32(111, 184, 255, 255);
constexpr ImU32 kFocus = IM_COL32(249, 115, 22, 255);

// ------------------------------------------------------------------ geometry
constexpr float kWidth = 1280.0f;
constexpr float kHeight = 800.0f;
constexpr float kRailW = 88.0f;
constexpr float kTopH = 88.0f;
constexpr float kBottomH = 0.0f;
constexpr float kPad = 28.0f;
constexpr float kSideW = 360.0f;
enum class Screen { Play, Installations, Console, Settings };
enum class Launch { Idle, Preparing, Starting, Injecting, Running, Failed };

std::atomic<int> g_state{static_cast<int>(Launch::Idle)};
std::mutex g_mutex;
std::string g_status = "";
std::string g_error = "";
std::atomic<DWORD> g_pid{0};

// ------------------------------------------------------------------- console
// Every launch stage and every line the game writes to its stdout ends up
// here, so the startup is readable in the launcher instead of only on disk.
enum class LogKind { Host, Game };
struct LogEntry {
    std::string time;
    LogKind kind;
    std::string text;
};
std::mutex g_logMutex;
std::vector<LogEntry> g_log;
std::vector<LogEntry> g_logFrozen;
std::string g_consolePath;
long g_gameLogOffset = 0;
std::string g_gameLogPending;
std::chrono::steady_clock::time_point g_lastLogPoll;
std::chrono::steady_clock::time_point g_launchStarted;
bool g_launchTimed = false;
double g_playSeconds = 0.0;
int g_logFilter = 0;
char g_logSearch[64] = "";
bool g_logPause = false;
bool g_logAutoscroll = true;
DWORD g_cpuPid = 0;
unsigned long long g_cpuLast = 0;
unsigned long long g_cpuTick = 0;
double g_cpuPercent = 0.0;

std::vector<st::Installation> g_installations;
int g_active = 0;
Screen g_screen = Screen::Play;
bool g_dropdownOpen = false;

GLuint g_heroTex = 0;
GLuint g_thumbTex[4] = {0, 0, 0, 0};
ImFont* g_font = nullptr;
ImFont* g_fontBold = nullptr;
ImFont* g_fontTitle = nullptr;
ImFont* g_fontMono = nullptr;

std::string g_exeDir;

enum class Sign { Idle, Requesting, Waiting, Success, Failed };
std::atomic<int> g_sign{static_cast<int>(Sign::Idle)};
std::mutex g_signMutex;
std::string g_signCode;
std::string g_signUri = "https://microsoft.com/link";
std::string g_signMsg;

void setSignMessage(const std::string& text) {
    std::lock_guard lock(g_signMutex);
    g_signMsg = text;
}

std::string signMessage() {
    std::lock_guard lock(g_signMutex);
    return g_signMsg;
}

bool signedIn() {
    return !st::settings().accessToken.empty() && st::settings().sessionKind == "microsoft";
}

char g_userBuf[64] = "";
char g_javaBuf[520] = "";
char g_clientBuf[80] = "";
int g_memory = 4096;
bool g_inject = true;

void setStatus(const std::string& text) {
    std::lock_guard lock(g_mutex);
    g_status = text;
}

std::string status() {
    std::lock_guard lock(g_mutex);
    return g_status;
}

std::string errorText() {
    std::lock_guard lock(g_mutex);
    return g_error;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return "";
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

// ------------------------------------------------------------------- console
std::string consolePath() {
    if (g_consolePath.empty()) g_consolePath = st::appDataDir() + "\\console.log";
    return g_consolePath;
}

// One line of the launch feed. HOST lines come from the launcher itself, GAME
// lines are the game's own output (stdout is redirected to game.log).
void consoleLog(LogKind kind, const std::string& text) {
    std::string clean = text;
    for (char& c : clean) {
        if (c == '\n' || c == '\r') c = ' ';
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char stamp[16];
    std::snprintf(stamp, sizeof(stamp), "%02d:%02d:%02d", now.wHour, now.wMinute, now.wSecond);
    {
        std::lock_guard lock(g_logMutex);
        g_log.push_back({stamp, kind, clean});
        if (g_log.size() > 1500) g_log.erase(g_log.begin(), g_log.begin() + 300);
    }
    if (FILE* f = std::fopen(consolePath().c_str(), "a")) {
        std::fprintf(f, "%s|%c|%s\n", stamp, kind == LogKind::Host ? 'H' : 'P', clean.c_str());
        std::fclose(f);
    }
}

// Reload the tail of the previous session so a restart still shows the last
// startup, the way a console panel is expected to behave.
void loadConsoleLog() {
    FILE* f = std::fopen(consolePath().c_str(), "rb");
    if (!f) return;
    std::vector<std::string> lines;
    char buf[4096];
    while (std::fgets(buf, sizeof(buf), f)) {
        std::string line(buf);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        if (!line.empty()) lines.push_back(line);
    }
    std::fclose(f);
    const size_t first = lines.size() > 220 ? lines.size() - 220 : 0;
    {
        std::lock_guard lock(g_logMutex);
        for (size_t i = first; i < lines.size(); ++i) {
            const std::string& line = lines[i];
            const size_t bar = line.find('|');
            if (bar == std::string::npos || line.size() < bar + 3) continue;
            g_log.push_back({line.substr(0, bar), line[bar + 1] == 'H' ? LogKind::Host : LogKind::Game,
                             line.substr(bar + 3)});
        }
    }
    if (first > 0) {
        FILE* out = std::fopen(consolePath().c_str(), "wb");
        if (out) {
            for (size_t i = first; i < lines.size(); ++i) std::fprintf(out, "%s\n", lines[i].c_str());
            std::fclose(out);
        }
    }
}

void pollGameLog() {
    const auto now = std::chrono::steady_clock::now();
    if (g_lastLogPoll.time_since_epoch().count() != 0 && now - g_lastLogPoll < std::chrono::milliseconds(400)) return;
    g_lastLogPoll = now;

    FILE* f = std::fopen(st::logPath().c_str(), "rb");
    if (!f) return;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    if (size < g_gameLogOffset) { // a new launch truncated the log
        g_gameLogOffset = 0;
        g_gameLogPending.clear();
    }
    if (size <= g_gameLogOffset) {
        std::fclose(f);
        return;
    }
    std::fseek(f, g_gameLogOffset, SEEK_SET);
    std::string chunk((size_t)(size - g_gameLogOffset), 0);
    const size_t got = std::fread(chunk.data(), 1, chunk.size(), f);
    chunk.resize(got);
    g_gameLogOffset += (long)got;
    std::fclose(f);

    g_gameLogPending += chunk;
    size_t cut;
    while ((cut = g_gameLogPending.find('\n')) != std::string::npos) {
        std::string line = g_gameLogPending.substr(0, cut);
        g_gameLogPending.erase(0, cut + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        consoleLog(LogKind::Game, line);
    }
    if (g_gameLogPending.size() > 8192) {
        consoleLog(LogKind::Game, g_gameLogPending);
        g_gameLogPending.clear();
    }
}

void exportConsole() {
    const std::string path = st::appDataDir() + "\\console-export.log";
    std::vector<LogEntry> copy;
    {
        std::lock_guard lock(g_logMutex);
        copy = g_log;
    }
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        consoleLog(LogKind::Host, "Could not write " + path);
        return;
    }
    for (const auto& entry : copy) {
        std::fprintf(f, "%s  %s  %s\n", entry.time.c_str(), entry.kind == LogKind::Host ? "HOST" : "GAME",
                     entry.text.c_str());
    }
    std::fclose(f);
    consoleLog(LogKind::Host, "Exported " + std::to_string(copy.size()) + " lines to " + path);
    ShellExecuteW(nullptr, L"open", widen(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::string lowerCase(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// CPU and private memory of the game process, sampled once per frame.
void sampleProcess(DWORD pid, double& memoryMb) {
    memoryMb = 0.0;
    if (pid == 0) {
        g_cpuPercent = 0.0;
        g_cpuPid = 0;
        return;
    }
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(h, &counters, sizeof(counters))) memoryMb = counters.WorkingSetSize / (1024.0 * 1024.0);

    FILETIME created, exited, kernel, user;
    const unsigned long long tick = GetTickCount64();
    if (GetProcessTimes(h, &created, &exited, &kernel, &user)) {
        const unsigned long long total = (((unsigned long long)kernel.dwHighDateTime << 32) | kernel.dwLowDateTime) +
                                        (((unsigned long long)user.dwHighDateTime << 32) | user.dwLowDateTime);
        if (g_cpuPid == pid && g_cpuTick != 0 && tick > g_cpuTick && total >= g_cpuLast) {
            g_cpuPercent = (double)(total - g_cpuLast) / 10000.0 / (double)(tick - g_cpuTick) * 100.0;
        }
        g_cpuLast = total;
        g_cpuTick = tick;
        g_cpuPid = pid;
    }
    CloseHandle(h);
}

// ------------------------------------------------------------------- texture
GLuint loadBmp(const std::string& path) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return 0;
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    if (std::fread(&fh, sizeof(fh), 1, file) != 1 || std::fread(&ih, sizeof(ih), 1, file) != 1) {
        std::fclose(file);
        return 0;
    }
    if (ih.biBitCount != 24 && ih.biBitCount != 32) {
        std::fclose(file);
        return 0;
    }
    const int width = ih.biWidth;
    const int height = std::abs(ih.biHeight);
    const int bpp = ih.biBitCount / 8;
    const int stride = ((width * bpp + 3) / 4) * 4;
    std::vector<unsigned char> pixels((size_t)stride * height);
    std::fseek(file, fh.bfOffBits, SEEK_SET);
    std::fread(pixels.data(), 1, pixels.size(), file);
    std::fclose(file);

    std::vector<unsigned char> rgba((size_t)width * height * 4);
    for (int y = 0; y < height; ++y) {
        const int srcRow = ih.biHeight > 0 ? height - 1 - y : y;
        const unsigned char* row = pixels.data() + (size_t)srcRow * stride;
        for (int x = 0; x < width; ++x) {
            const unsigned char* px = row + (size_t)x * bpp;
            unsigned char* out = rgba.data() + ((size_t)y * width + x) * 4;
            out[0] = px[2];
            out[1] = px[1];
            out[2] = px[0];
            out[3] = 255;
        }
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    return tex;
}

void drawCover(ImDrawList* dl, GLuint tex, ImVec2 min, ImVec2 max, float aspect, ImU32 tint = IM_COL32_WHITE) {
    ImVec2 uv0(0, 0), uv1(1, 1);
    const float area = (max.x - min.x) / (max.y - min.y);
    if (area > aspect) {
        const float s = aspect / area;
        uv0.y = (1.0f - s) * 0.5f;
        uv1.y = 1.0f - uv0.y;
    } else {
        const float s = area / aspect;
        uv0.x = (1.0f - s) * 0.5f;
        uv1.x = 1.0f - uv0.x;
    }
    if (tex) dl->AddImage((ImTextureID)(intptr_t)tex, min, max, uv0, uv1, tint);
    else dl->AddRectFilled(min, max, IM_COL32(28, 34, 26, 255));
}

// -------------------------------------------------------------------- fonts
void loadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    const char* regular = "C:\\Windows\\Fonts\\segoeui.ttf";
    const char* bold = "C:\\Windows\\Fonts\\segoeuib.ttf";
    const char* mono = "C:\\Windows\\Fonts\\consola.ttf";
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    g_font = io.Fonts->AddFontFromFileTTF(regular, 17.0f, &cfg);
    g_fontBold = io.Fonts->AddFontFromFileTTF(bold, 17.0f, &cfg);
    g_fontTitle = io.Fonts->AddFontFromFileTTF(bold, 30.0f, &cfg);
    g_fontMono = io.Fonts->AddFontFromFileTTF(mono, 15.0f, &cfg);
    if (!g_font) g_font = io.Fonts->AddFontDefault();
    if (!g_fontBold) g_fontBold = g_font;
    if (!g_fontTitle) g_fontTitle = g_fontBold;
    if (!g_fontMono) g_fontMono = g_font;
    io.FontDefault = g_font;
}

void applyStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0;
    s.ChildRounding = 10;
    s.FrameRounding = 10;
    s.PopupRounding = 10;
    s.ScrollbarRounding = 8;
    s.GrabRounding = 8;
    s.TabRounding = 8;
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 1;
    s.FrameBorderSize = 1;
    s.WindowPadding = ImVec2(0, 0);
    s.FramePadding = ImVec2(12, 10);
    s.ItemSpacing = ImVec2(12, 10);
    s.Colors[ImGuiCol_Text] = ImVec4(1, 1, 1, 1);
    s.Colors[ImGuiCol_TextDisabled] = ImVec4(0.66f, 0.66f, 0.66f, 1);
    s.Colors[ImGuiCol_WindowBg] = ImVec4(0.118f, 0.118f, 0.118f, 1);
    s.Colors[ImGuiCol_ChildBg] = ImVec4(0.118f, 0.118f, 0.118f, 1);
    s.Colors[ImGuiCol_PopupBg] = ImVec4(0.149f, 0.149f, 0.149f, 1);
    s.Colors[ImGuiCol_Border] = ImVec4(0.2f, 0.2f, 0.2f, 1);
    s.Colors[ImGuiCol_FrameBg] = ImVec4(0.102f, 0.102f, 0.102f, 1);
    s.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.16f, 0.16f, 0.16f, 1);
    s.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.18f, 0.18f, 0.18f, 1);
    s.Colors[ImGuiCol_Button] = ImVec4(0.149f, 0.149f, 0.149f, 1);
    s.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.2f, 0.2f, 0.2f, 1);
    s.Colors[ImGuiCol_ButtonActive] = ImVec4(0.24f, 0.24f, 0.24f, 1);
    s.Colors[ImGuiCol_SliderGrab] = ImVec4(0.976f, 0.451f, 0.086f, 1);
    s.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.984f, 0.573f, 0.235f, 1);
    s.Colors[ImGuiCol_CheckMark] = ImVec4(0.976f, 0.451f, 0.086f, 1);
    s.Colors[ImGuiCol_Separator] = ImVec4(0.2f, 0.2f, 0.2f, 1);
    s.Colors[ImGuiCol_NavHighlight] = ImVec4(0.435f, 0.722f, 1.0f, 1);
    s.Colors[ImGuiCol_TextSelectedBg] = ImVec4(0.976f, 0.451f, 0.086f, 0.35f);
}

// ------------------------------------------------------------------ widgets
void text(ImFont* font, float size, ImVec2 pos, ImU32 color, const std::string& s) {
    ImGui::GetWindowDrawList()->AddText(font, size, pos, color, s.c_str());
}

float textWidth(ImFont* font, float size, const std::string& s) {
    return font->CalcTextSizeA(size, FLT_MAX, 0.0f, s.c_str()).x;
}

std::string ellipsize(ImFont* font, float size, const std::string& s, float maxW) {
    if (maxW <= 0.0f || textWidth(font, size, s) <= maxW) return s;
    std::string out = s;
    while (!out.empty() && textWidth(font, size, out + "...") > maxW) out.pop_back();
    return out + "...";
}

bool blockButton(const char* id, const std::string& label, ImVec2 size, ImU32 fill, ImU32 edge, bool enabled = true) {
    ImGui::SetNextItemAllowOverlap();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered() && enabled;
    const bool held = ImGui::IsItemActive() && enabled;
    const bool clicked = ImGui::IsItemClicked() && enabled;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImU32 face = fill;
    if (!enabled) face = IM_COL32(46, 46, 46, 255);
    else if (held) face = edge;
    else if (hovered) {
        face = (fill == kPrimary) ? kPrimaryHover : (fill == kDanger ? kDangerHover : IM_COL32(58, 58, 58, 255));
    }

    const ImVec2 edgeMin(pos.x, pos.y + size.y - 4.0f);
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), edge);
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y - 4.0f), face);
    if (hovered && enabled) dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), kFocus, 0, 0, 1.5f);

    const ImU32 labelColor = enabled ? IM_COL32(255, 255, 255, 255) : kFaint;
    const float w = textWidth(g_fontBold, 17.0f, label);
    text(g_fontBold, 17.0f, ImVec2(pos.x + (size.x - w) * 0.5f, pos.y + (size.y - 4.0f - 17.0f) * 0.5f + 1.0f),
         labelColor, label);
    return clicked;
}

bool ghostButton(const char* id, const std::string& label, ImVec2 size) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), hovered ? IM_COL32(34, 34, 39, 255) : kSurface, 10.0f);
    dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), hovered ? kPrimary : kBorderSoft, 10.0f);
    if (hovered) dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), kFocus, 0, 0, 1.5f);
    const float w = textWidth(g_font, 16.0f, label);
    text(g_font, 16.0f, ImVec2(pos.x + (size.x - w) * 0.5f, pos.y + (size.y - 16.0f) * 0.5f + 1.0f), kText, label);
    return clicked;
}

void chip(ImDrawList* dl, ImVec2 pos, const std::string& label, ImU32 color) {
    const float w = textWidth(g_font, 14.0f, label) + 26.0f;
    const ImVec2 max(pos.x + w, pos.y + 24.0f);
    dl->AddRectFilled(pos, max, IM_COL32((color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF, 34));
    dl->AddRect(pos, max, IM_COL32((color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF, 110));
    dl->AddCircleFilled(ImVec2(pos.x + 12.0f, pos.y + 12.0f), 3.0f, color, 12);
    text(g_font, 14.0f, ImVec2(pos.x + 20.0f, pos.y + 4.0f), color, label);
}

// ------------------------------------------------------------------- launch
std::string installationName() {
    if (g_installations.empty()) return "No installation";
    return g_installations[(size_t)g_active].display;
}

void startSignIn() {
    const int state = g_sign.load();
    if (state == (int)Sign::Requesting || state == (int)Sign::Waiting) return;
    g_sign = (int)Sign::Requesting;
    setSignMessage("contacting Microsoft...");

    std::thread([] {
        st::DeviceCode code;
        std::string err;
        if (!st::startDeviceCode(code, err)) {
            setSignMessage(err);
            g_sign = (int)Sign::Failed;
            return;
        }
        {
            std::lock_guard lock(g_signMutex);
            g_signCode = code.userCode;
            g_signUri = code.verificationUri;
        }
        g_sign = (int)Sign::Waiting;
        setSignMessage("enter the code in your browser, then come back");
        ShellExecuteW(nullptr, L"open", widen(code.verificationUri).c_str(), nullptr, nullptr, SW_SHOWNORMAL);

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(code.expiresIn);
        int interval = code.interval > 0 ? code.interval : 5;
        while (std::chrono::steady_clock::now() < deadline && g_sign.load() == (int)Sign::Waiting) {
            Sleep(static_cast<DWORD>(interval) * 1000);
            if (g_sign.load() != (int)Sign::Waiting) return;
            std::string msToken;
            std::string pollErr;
            const st::PollResult result = st::pollDeviceCode(code, msToken, pollErr);
            if (result == st::PollResult::Success) {
                std::string finishErr;
                if (st::finishSignIn(msToken, finishErr)) {
                    std::snprintf(g_userBuf, sizeof(g_userBuf), "%s", st::settings().userName.c_str());
                    g_sign = (int)Sign::Success;
                    setSignMessage("signed in as " + st::settings().userName);
                } else {
                    setSignMessage(finishErr);
                    g_sign = (int)Sign::Failed;
                }
                return;
            }
            if (result == st::PollResult::Pending) continue;
            if (result == st::PollResult::SlowDown) {
                interval += 5;
                continue;
            }
            setSignMessage(pollErr);
            g_sign = (int)Sign::Failed;
            return;
        }
        if (g_sign.load() == (int)Sign::Waiting) {
            setSignMessage("the code expired - start again");
            g_sign = (int)Sign::Failed;
        }
    }).detach();
}

void signOut() {
    st::settings().accessToken.clear();
    st::settings().tokenExpiry = 0;
    st::settings().sessionKind = "offline";
    st::saveSettings();
    g_sign = (int)Sign::Idle;
    setSignMessage("");
}

// Each launch gets a generation number. A launch thread only writes the shared
// state while it is still the current launch, so an older thread finishing
// (after STOP, or after the previous game closed) cannot reset a newer launch
// back to Idle and let a second game start on top of it.
std::atomic<unsigned> g_launchGen{0};

void setLaunchState(unsigned gen, Launch state) {
    if (gen == g_launchGen.load()) g_state = (int)state;
}

void startLaunch() {
    if (g_installations.empty()) return;
    const int current = g_state.load();
    if (current == (int)Launch::Preparing || current == (int)Launch::Starting ||
        current == (int)Launch::Injecting || current == (int)Launch::Running || g_pid != 0)
        return;

    // A real Microsoft account is required: no offline sessions. Without one the
    // game ran under the name/UUID copied from the official launcher with a "0"
    // token, which is why every Mojang call answered 401.
    if (!signedIn() || !st::hasLiveSession()) {
        g_screen = Screen::Settings;
        if (st::settings().clientId.empty()) {
            setStatus("sign in with Microsoft first - add your Azure client ID in Settings");
            consoleLog(LogKind::Host, "Launch blocked: Microsoft sign-in required (no client ID set in Settings).");
        } else {
            setStatus("sign in with Microsoft first - enter the code shown in Settings");
            consoleLog(LogKind::Host, "Launch blocked: Microsoft sign-in required, starting sign-in.");
            startSignIn();
        }
        return;
    }

    st::Installation ins = g_installations[(size_t)g_active];
    const unsigned gen = ++g_launchGen;
    g_state = (int)Launch::Preparing;
    setStatus("checking files");
    g_launchStarted = std::chrono::steady_clock::now();
    g_launchTimed = true;
    consoleLog(LogKind::Host, "PreparingProfile: creating the profile folders and Minecraft options.");
    consoleLog(LogKind::Host, "ResolvingRuntime: checking Minecraft version files and libraries.");

    std::thread([ins, gen] {
        st::Settings& s = st::settings();
        s.memoryMb = g_memory;
        {
            std::string source;
            if (st::detectJava(source).empty()) {
                setStatus("downloading Java 21 for the game");
                consoleLog(LogKind::Host, "DownloadingContent: fetching the Java 21 runtime (Temurin) into %APPDATA%\\Strata\\jre - first run only.");
                std::string runtimeErr;
                if (!st::ensureRuntime(runtimeErr)) {
                    consoleLog(LogKind::Host, "ResolvingRuntime failed: " + runtimeErr);
                    {
                        std::lock_guard lock(g_mutex);
                        g_error = runtimeErr;
                    }
                    setLaunchState(gen, Launch::Failed);
                    return;
                }
                consoleLog(LogKind::Host, "DownloadingContent: Java 21 runtime downloaded and unpacked.");
            }
        }
        consoleLog(LogKind::Host, "ResolvingRuntime: Minecraft runtime is ready.");
        s.userName = g_userBuf;
        s.injectClient = g_inject;
        st::saveSettings();

        if (!ins.loader.empty()) {
            consoleLog(LogKind::Host, "InstallingLoader: preparing " + ins.loader + " for " + ins.mcVersion + ".");
        }
        consoleLog(LogKind::Host, "BuildingCommand: assembling the Minecraft classpath and arguments.");
        g_lastLogPoll = std::chrono::steady_clock::time_point{};
        g_gameLogOffset = 0;
        g_gameLogPending.clear();

        st::LaunchPlan plan;
        std::string err;
        if (!st::buildPlan(ins, plan, err)) {
            consoleLog(LogKind::Host, "BuildingCommand failed: " + err);
            {
                std::lock_guard lock(g_mutex);
                g_error = err;
            }
            setLaunchState(gen, Launch::Failed);
            return;
        }
        consoleLog(LogKind::Host, "BuildingCommand: " + std::to_string(plan.libraryCount) + " libraries on the classpath, main class " + plan.mainClass + ".");
        consoleLog(LogKind::Host, "Launch command: " + plan.javaPath + " -Xmx" + std::to_string(s.memoryMb) + "M " + plan.mainClass + " (" + ins.id + ")");
        for (const auto& warning : plan.warnings) consoleLog(LogKind::Host, "Warning: " + warning);

        setLaunchState(gen, Launch::Starting);
        setStatus("starting the game");
        consoleLog(LogKind::Host, "StartingProcess: starting the Minecraft process.");

        DWORD pid = 0;
        if (!st::spawnGame(ins, plan, pid, err)) {
            consoleLog(LogKind::Host, "StartingProcess failed: " + err);
            {
                std::lock_guard lock(g_mutex);
                g_error = err;
            }
            setLaunchState(gen, Launch::Failed);
            return;
        }
        g_pid = pid;
        consoleLog(LogKind::Host, "StartingProcess: Minecraft process started in external-window mode (pid " + std::to_string(pid) + ").");
        consoleLog(LogKind::Host, "Game output is mirrored below and written to " + st::logPath());

        setLaunchState(gen, Launch::Injecting);
        setStatus("waiting for the game window");

        if (st::settings().injectClient) {
            std::string injectErr;
            bool injected = false;
            // Inject only once the game has created its own window. A fixed delay
            // used to inject while Fabric was still bootstrapping, which left the
            // JVM hung before the window ever appeared.
            bool windowUp = false;
            for (int i = 0; i < 360 && st::gameRunning(pid); ++i) {  // up to 3 minutes
                if (st::gameWindowReady(pid)) {
                    windowUp = true;
                    break;
                }
                Sleep(500);
            }
            if (windowUp) {
                consoleLog(LogKind::Host, "Injecting: game window is up, injecting the client.");
                Sleep(3000);  // let the first frames render before mapping the DLL
                for (int i = 0; i < 6 && st::gameRunning(pid); ++i) {
                    if (st::injectClient(pid, injectErr)) {
                        injected = true;
                        break;
                    }
                    Sleep(1000);
                }
            } else if (st::gameRunning(pid)) {
                injectErr = "the game window never appeared (waited 3 minutes)";
            }
            if (!injected && !injectErr.empty()) {
                consoleLog(LogKind::Host, "Injection failed: " + injectErr);
                setStatus("game running without the client: " + injectErr);
            } else if (injected) {
                consoleLog(LogKind::Host, "Injected vesper-client.dll - press PAGE DOWN in game for the menu.");
                setStatus("in game - press PAGE DOWN for the menu");
            }
        } else {
            consoleLog(LogKind::Host, "Client injection is off - starting vanilla only.");
            setStatus("in game (client injection off)");
        }

        setLaunchState(gen, Launch::Running);
        consoleLog(LogKind::Host, "Running: Minecraft running - Minecraft is running in its own window.");
        while (st::gameRunning(pid)) {
            Sleep(700);
        }
        g_playSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_launchStarted).count();
        consoleLog(LogKind::Host, "Minecraft closed.");
        if (gen == g_launchGen.load()) {
            g_pid = 0;
            setStatus("");
        }
        setLaunchState(gen, Launch::Idle);
    }).detach();
}

void stopGame() {
    const DWORD pid = g_pid;
    if (pid) {
        st::stopGame(pid);
    }
    ++g_launchGen;  // the stopped launch's thread must not touch state any more
    g_pid = 0;
    setStatus("");
    g_state = (int)Launch::Idle;
}

void recreateInstallations() {
    g_installations = st::strataInstallations();
    if (g_active >= (int)g_installations.size()) g_active = (int)g_installations.size() - 1;
    if (g_active < 0) g_active = 0;
}

void createInstallation() {
    st::Installation created;
    std::string err;
    if (st::createInstallation(st::pickBaseVersion(), created, err)) {
        recreateInstallations();
        for (size_t i = 0; i < g_installations.size(); ++i) {
            if (g_installations[i].id == created.id) g_active = (int)i;
        }
        setStatus("created " + created.display);
        consoleLog(LogKind::Host, "PreparingProfile: created " + created.display + " in " + st::gameDirFor(created));
    } else {
        consoleLog(LogKind::Host, "PreparingProfile failed: " + err);
        std::lock_guard lock(g_mutex);
        g_error = err;
        g_state = (int)Launch::Failed;
    }
}

void openPath(const std::string& path) {
    ShellExecuteW(nullptr, L"open", widen(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// --------------------------------------------------------------------- chrome
// --------------------------------------------------------------------- chrome
ImU32 fade(ImU32 color, float t) {
    const float a = ((color >> 24) & 0xFF) / 255.0f;
    return (color & 0x00FFFFFF) | ((ImU32)(a * t * 255.0f) << 24);
}

ImU32 blend(ImU32 from, ImU32 to, float t) {
    const int r = (int)(((from >> 0) & 0xFF) * (1 - t) + ((to >> 0) & 0xFF) * t);
    const int g = (int)(((from >> 8) & 0xFF) * (1 - t) + ((to >> 8) & 0xFF) * t);
    const int b = (int)(((from >> 16) & 0xFF) * (1 - t) + ((to >> 16) & 0xFF) * t);
    const int a = (int)(((from >> 24) & 0xFF) * (1 - t) + ((to >> 24) & 0xFF) * t);
    return IM_COL32(r, g, b, a);
}

// Flat rounded pill with a hover tint and an optional label.
bool pill(const char* id, const std::string& label, ImVec2 min, ImVec2 size, ImU32 base, ImU32 hover,
          ImU32 labelColor = IM_COL32(255, 255, 255, 255), float rounding = 14.0f, ImFont* font = nullptr,
          float fontSize = 16.0f) {
    ImGui::SetCursorScreenPos(min);
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    const bool clicked = ImGui::IsItemClicked();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 fill = held ? blend(hover, IM_COL32(0, 0, 0, 255), 0.12f) : (hovered ? hover : base);
    const ImVec2 max(min.x + size.x, min.y + size.y);
    dl->AddRectFilled(min, max, fill, rounding);
    if (!label.empty()) {
        ImFont* f = font ? font : g_fontBold;
        const float w = textWidth(f, fontSize, label);
        text(f, fontSize, ImVec2(min.x + (size.x - w) * 0.5f, min.y + (size.y - fontSize) * 0.5f), labelColor, label);
    }
    return clicked;
}

void icon(ImDrawList* dl, int kind, ImVec2 c, ImU32 col) {
    switch (kind) {
    case 0: // home
        dl->AddLine(ImVec2(c.x - 11.0f, c.y - 1.0f), ImVec2(c.x, c.y - 10.0f), col, 1.8f);
        dl->AddLine(ImVec2(c.x, c.y - 10.0f), ImVec2(c.x + 11.0f, c.y - 1.0f), col, 1.8f);
        dl->AddRect(ImVec2(c.x - 8.0f, c.y - 1.0f), ImVec2(c.x + 8.0f, c.y + 10.0f), col, 2.5f, 0, 1.8f);
        break;
    case 1: // profiles grid
        for (int i = 0; i < 4; ++i) {
            const float x = c.x - 9.0f + (i % 2) * 10.0f;
            const float y = c.y - 9.0f + (i / 2) * 10.0f;
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 8.0f, y + 8.0f), col, 2.5f);
        }
        break;
    case 2: // instances cube
        dl->AddRect(ImVec2(c.x - 9.0f, c.y - 8.0f), ImVec2(c.x + 9.0f, c.y + 9.0f), col, 3.0f, 0, 1.7f);
        dl->AddLine(ImVec2(c.x - 9.0f, c.y - 8.0f), ImVec2(c.x, c.y - 1.0f), col, 1.5f);
        dl->AddLine(ImVec2(c.x + 9.0f, c.y - 8.0f), ImVec2(c.x, c.y - 1.0f), col, 1.5f);
        break;
    case 3: // cosmetics
        dl->AddLine(ImVec2(c.x - 9.0f, c.y - 5.0f), ImVec2(c.x - 4.0f, c.y - 9.0f), col, 1.8f);
        dl->AddLine(ImVec2(c.x + 9.0f, c.y - 5.0f), ImVec2(c.x + 4.0f, c.y - 9.0f), col, 1.8f);
        dl->AddRect(ImVec2(c.x - 9.0f, c.y - 5.0f), ImVec2(c.x + 9.0f, c.y + 9.0f), col, 3.0f, 0, 1.8f);
        break;
    case 4: { // sparkle
        const float s = 9.0f;
        const float m = 3.0f;
        dl->AddTriangleFilled(ImVec2(c.x, c.y - s), ImVec2(c.x - m, c.y - m), ImVec2(c.x + m, c.y - m), col);
        dl->AddTriangleFilled(ImVec2(c.x, c.y + s), ImVec2(c.x - m, c.y + m), ImVec2(c.x + m, c.y + m), col);
        dl->AddTriangleFilled(ImVec2(c.x - s, c.y), ImVec2(c.x - m, c.y - m), ImVec2(c.x - m, c.y + m), col);
        dl->AddTriangleFilled(ImVec2(c.x + s, c.y), ImVec2(c.x + m, c.y - m), ImVec2(c.x + m, c.y + m), col);
        break;
    }
    case 5: // news list
        for (int i = 0; i < 3; ++i) {
            const float y = c.y - 7.0f + i * 7.0f;
            dl->AddCircleFilled(ImVec2(c.x - 8.0f, y), 1.8f, col, 8);
            dl->AddLine(ImVec2(c.x - 4.0f, y), ImVec2(c.x + 9.0f, y), col, 1.7f);
        }
        break;
    case 7: // console
        dl->AddRect(ImVec2(c.x - 10.0f, c.y - 8.0f), ImVec2(c.x + 10.0f, c.y + 8.0f), col, 3.0f, 0, 1.7f);
        dl->AddLine(ImVec2(c.x - 5.0f, c.y - 4.0f), ImVec2(c.x, c.y), col, 1.7f);
        dl->AddLine(ImVec2(c.x, c.y), ImVec2(c.x - 5.0f, c.y + 4.0f), col, 1.7f);
        dl->AddLine(ImVec2(c.x + 2.0f, c.y + 4.0f), ImVec2(c.x + 6.0f, c.y + 4.0f), col, 1.7f);
        break;
    default: // settings gear
        dl->AddCircle(c, 6.5f, col, 0, 1.7f);
        dl->AddCircleFilled(c, 2.0f, col, 10);
        for (int i = 0; i < 6; ++i) {
            const float a = i * 1.047f;
            dl->AddLine(ImVec2(c.x + std::cos(a) * 7.5f, c.y + std::sin(a) * 7.5f),
                        ImVec2(c.x + std::cos(a) * 10.0f, c.y + std::sin(a) * 10.0f), col, 1.7f);
        }
        break;
    }
}

void drawRail(ImDrawList* dl, ImVec2 origin) {
    dl->AddRectFilled(origin, ImVec2(origin.x + kRailW, origin.y + kHeight), kRail);

    // Logo tile.
    const ImVec2 tile(origin.x + 24.0f, origin.y + 24.0f);
    dl->AddRectFilled(tile, ImVec2(tile.x + 40.0f, tile.y + 40.0f), kPrimary, 13.0f);
    dl->AddRectFilledMultiColor(ImVec2(tile.x, tile.y), ImVec2(tile.x + 40.0f, tile.y + 22.0f), IM_COL32(251, 146, 60, 255),
                                IM_COL32(249, 115, 22, 255), IM_COL32(249, 115, 22, 255), IM_COL32(234, 88, 12, 255));
    dl->AddRect(tile, ImVec2(tile.x + 40.0f, tile.y + 40.0f), IM_COL32(255, 255, 255, 40), 13.0f);
    dl->AddRectFilled(ImVec2(tile.x + 14.0f, tile.y + 12.0f), ImVec2(tile.x + 18.0f, tile.y + 28.0f), IM_COL32(255, 255, 255, 235), 2.0f);
    dl->AddCircleFilled(ImVec2(tile.x + 24.0f, tile.y + 17.0f), 4.0f, IM_COL32(255, 255, 255, 235), 12);
    dl->AddCircleFilled(ImVec2(tile.x + 24.0f, tile.y + 27.0f), 4.0f, IM_COL32(255, 255, 255, 235), 12);

    struct Item { int kind; Screen screen; const char* id; };
    const Item items[] = {{0, Screen::Play, "nav_home"},
                          {1, Screen::Installations, "nav_profiles"},
                          {2, Screen::Installations, "nav_instances"},
                          {5, Screen::Play, "nav_news"},
                          {7, Screen::Console, "nav_console"},
                          {6, Screen::Settings, "nav_settings"}};

    float y = origin.y + 104.0f;
    for (const auto& item : items) {
        ImGui::SetCursorScreenPos(ImVec2(origin.x + 20.0f, y));
        ImGui::InvisibleButton(item.id, ImVec2(48.0f, 48.0f));
        const bool hovered = ImGui::IsItemHovered();
        const bool selected = g_screen == item.screen && (item.kind != 2);
        if (ImGui::IsItemClicked()) g_screen = item.screen;

        const ImVec2 min(origin.x + 20.0f, y);
        const ImVec2 max(min.x + 48.0f, min.y + 48.0f);
        if (selected) {
            dl->AddRectFilled(min, max, IM_COL32(249, 115, 22, 30), 14.0f);
            dl->AddRect(min, max, IM_COL32(249, 115, 22, 110), 14.0f);
        } else if (hovered) {
            dl->AddRectFilled(min, max, IM_COL32(255, 255, 255, 14), 14.0f);
        }
        icon(dl, item.kind, ImVec2(min.x + 24.0f, min.y + 24.0f), selected ? kPrimary : (hovered ? kText : kMuted));
        y += 58.0f;
    }

    // Launch shortcut pinned to the bottom.
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 20.0f, origin.y + kHeight - 76.0f));
    ImGui::InvisibleButton("nav_launch", ImVec2(48.0f, 48.0f));
    const bool launchHover = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) startLaunch();
    const ImVec2 bMin(origin.x + 20.0f, origin.y + kHeight - 76.0f);
    const ImVec2 bMax(bMin.x + 48.0f, bMin.y + 48.0f);
    dl->AddRectFilled(bMin, bMax, launchHover ? kGreenHover : kGreen, 14.0f);
    dl->AddTriangleFilled(ImVec2(bMin.x + 20.0f, bMin.y + 15.0f), ImVec2(bMin.x + 33.0f, bMin.y + 24.0f),
                          ImVec2(bMin.x + 20.0f, bMin.y + 33.0f), IM_COL32(255, 255, 255, 255));
}

void drawTopBar(ImDrawList* dl, ImVec2 origin) {
    const float left = origin.x + kRailW + kPad;
    const float right = origin.x + kWidth - kPad;

    // Brand plate.
    const ImVec2 logoMin(left, origin.y + 20.0f);
    const ImVec2 logoMax(logoMin.x + 268.0f, logoMin.y + 50.0f);
    dl->AddRectFilled(logoMin, logoMax, kPrimary, 15.0f);
    dl->AddRectFilledMultiColor(logoMin, logoMax, IM_COL32(251, 146, 60, 255), IM_COL32(249, 115, 22, 255),
                                IM_COL32(234, 88, 12, 255), IM_COL32(234, 88, 12, 255));
    dl->AddRect(logoMin, logoMax, IM_COL32(255, 255, 255, 45), 15.0f);
    text(g_fontTitle, 24.0f, ImVec2(logoMin.x + 20.0f, logoMin.y + 13.0f), IM_COL32(255, 255, 255, 255), "STRATA");
    text(g_font, 13.0f, ImVec2(logoMax.x - 74.0f, logoMin.y + 19.0f), IM_COL32(255, 255, 255, 190), "LAUNCHER");

    // Partner plate.
    const ImVec2 partMin(logoMax.x + 14.0f, logoMin.y);
    const ImVec2 partMax(partMin.x + 190.0f, logoMax.y);
    dl->AddRectFilled(partMin, partMax, kSurface, 15.0f);
    dl->AddRect(partMin, partMax, kBorderSoft, 15.0f);
    text(g_fontBold, 19.0f, ImVec2(partMin.x + 18.0f, partMin.y + 13.0f), IM_COL32(255, 255, 255, 235), "VESPER");
    text(g_font, 12.0f, ImVec2(partMax.x - 66.0f, partMin.y + 18.0f), kFaint, "CLIENT");

    // Session pill (gold, like a balance chip).
    const std::string who = st::settings().userName.empty() ? std::string("OFFLINE") : st::settings().userName;
    const bool live = signedIn();
    const float pillW = 176.0f;
    const ImVec2 pillMin(right - 96.0f - pillW, origin.y + 25.0f);
    const ImVec2 pillMax(pillMin.x + pillW, pillMin.y + 40.0f);
    dl->AddRectFilled(pillMin, pillMax, live ? IM_COL32(245, 190, 79, 28) : kSurface, 14.0f);
    dl->AddRect(pillMin, pillMax, live ? IM_COL32(245, 190, 79, 120) : kBorderSoft, 14.0f);
    dl->AddCircleFilled(ImVec2(pillMin.x + 18.0f, pillMin.y + 20.0f), 5.0f, live ? kGold : kFaint, 12);
    text(g_fontBold, 15.0f, ImVec2(pillMin.x + 32.0f, pillMin.y + 12.0f), live ? kGold : kMuted, who.size() > 14 ? who.substr(0, 13) + "..." : who);

    // Window controls.
    ImGui::SetCursorScreenPos(ImVec2(right - 76.0f, origin.y + 25.0f));
    ImGui::InvisibleButton("##min", ImVec2(30.0f, 34.0f));
    const bool minHover = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) ShowWindow(GetActiveWindow(), SW_MINIMIZE);
    if (minHover) dl->AddRectFilled(ImVec2(right - 78.0f, origin.y + 23.0f), ImVec2(right - 44.0f, origin.y + 61.0f), IM_COL32(255, 255, 255, 12), 10.0f);
    dl->AddLine(ImVec2(right - 70.0f, origin.y + 44.0f), ImVec2(right - 56.0f, origin.y + 44.0f), minHover ? kText : kMuted, 1.6f);

    ImGui::SetCursorScreenPos(ImVec2(right - 40.0f, origin.y + 25.0f));
    ImGui::InvisibleButton("##close", ImVec2(30.0f, 34.0f));
    const bool closeHover = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) PostQuitMessage(0);
    if (closeHover) dl->AddRectFilled(ImVec2(right - 42.0f, origin.y + 23.0f), ImVec2(right - 8.0f, origin.y + 61.0f), IM_COL32(220, 60, 60, 90), 10.0f);
    dl->AddLine(ImVec2(right - 34.0f, origin.y + 36.0f), ImVec2(right - 22.0f, origin.y + 48.0f), closeHover ? kText : kMuted, 1.6f);
    dl->AddLine(ImVec2(right - 22.0f, origin.y + 36.0f), ImVec2(right - 34.0f, origin.y + 48.0f), closeHover ? kText : kMuted, 1.6f);
}

// ------------------------------------------------------------------ play view
void drawPlay(ImVec2 origin) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float left = origin.x + kRailW + kPad;
    const float colW = kWidth - kRailW - kPad * 2.0f - kSideW - 20.0f;
    const float sideX = left + colW + 20.0f;

    // ------------------------------------------------------------------ hero
    const ImVec2 hMin(left, origin.y + kTopH + 18.0f);
    const ImVec2 hMax(left + colW, hMin.y + 292.0f);
    dl->AddRectFilled(hMin, hMax, kSurface2, 22.0f);
    dl->PushClipRect(hMin, hMax, true);
    drawCover(dl, g_heroTex, hMin, hMax, 640.0f / 346.0f);
    dl->AddRectFilledMultiColor(hMin, hMax, IM_COL32(10, 10, 12, 40), IM_COL32(10, 10, 12, 30), IM_COL32(10, 10, 12, 220),
                                IM_COL32(10, 10, 12, 220));
    dl->PopClipRect();
    dl->AddRect(hMin, hMax, IM_COL32(255, 255, 255, 22), 22.0f);

    // Player chip, top centre.
    const std::string player = st::settings().userName.empty() ? std::string("not signed in") : st::settings().userName;
    const std::string playerSub = signedIn() ? "microsoft session  -  online ready" : "not signed in  -  sign in with Microsoft to play";
    const float chipW = std::max(textWidth(g_fontBold, 17.0f, player), textWidth(g_font, 12.0f, playerSub)) + 40.0f;
    const ImVec2 chipMin(hMin.x + (colW - chipW) * 0.5f, hMin.y + 16.0f);
    const ImVec2 chipMax(chipMin.x + chipW, chipMin.y + 62.0f);
    dl->AddRectFilled(chipMin, chipMax, IM_COL32(12, 12, 14, 205), 14.0f);
    dl->AddRect(chipMin, chipMax, IM_COL32(255, 255, 255, 26), 14.0f);
    text(g_fontBold, 17.0f, ImVec2(chipMin.x + 16.0f, chipMin.y + 9.0f), IM_COL32(255, 255, 255, 245), player);
    text(g_font, 12.0f, ImVec2(chipMin.x + 16.0f, chipMin.y + 32.0f), kMuted, playerSub);

    // Active profile switcher, bottom centre of the hero.
    const st::Installation* activeIns = g_installations.empty() ? nullptr : &g_installations[(size_t)g_active];
    const std::string activeName = activeIns ? activeIns->display : std::string("No profile");
    const std::string activeMeta = activeIns ? ((activeIns->loader.empty() ? std::string("vanilla") : activeIns->loader) + "  " +
                                                activeIns->mcVersion)
                                             : std::string("create a profile in Installations");
    const float selW = 344.0f;
    const ImVec2 selMin(hMin.x + (colW - selW) * 0.5f - 26.0f, hMax.y - 78.0f);
    ImGui::SetCursorScreenPos(selMin);
    ImGui::InvisibleButton("##profile_switch", ImVec2(selW, 60.0f));
    const bool selHover = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) g_screen = Screen::Installations;
    const ImVec2 selMax(selMin.x + selW, selMin.y + 60.0f);
    dl->AddRectFilled(selMin, selMax, selHover ? IM_COL32(28, 28, 32, 235) : IM_COL32(16, 16, 19, 225), 16.0f);
    dl->AddRect(selMin, selMax, IM_COL32(255, 255, 255, 26), 16.0f);
    dl->AddRectFilled(ImVec2(selMin.x + 10.0f, selMin.y + 10.0f), ImVec2(selMin.x + 50.0f, selMin.y + 50.0f),
                      IM_COL32(249, 115, 22, 40), 11.0f);
    dl->AddRect(ImVec2(selMin.x + 10.0f, selMin.y + 10.0f), ImVec2(selMin.x + 50.0f, selMin.y + 50.0f),
                IM_COL32(249, 115, 22, 120), 11.0f);
    text(g_fontBold, 18.0f, ImVec2(selMin.x + 24.0f, selMin.y + 18.0f), kPrimary,
         player.substr(0, 1));
    text(g_fontBold, 16.0f, ImVec2(selMin.x + 62.0f, selMin.y + 12.0f), kText, activeName);
    text(g_font, 13.0f, ImVec2(selMin.x + 62.0f, selMin.y + 34.0f), kFaint, activeMeta);
    dl->AddTriangleFilled(ImVec2(selMax.x - 30.0f, selMin.y + 26.0f), ImVec2(selMax.x - 18.0f, selMin.y + 26.0f),
                          ImVec2(selMax.x - 24.0f, selMin.y + 34.0f), kMuted);

    // Edit shortcut.
    const ImVec2 editMin(selMax.x + 30.0f, selMin.y + 6.0f);
    if (pill("##profile_edit", "", editMin, ImVec2(48.0f, 48.0f), IM_COL32(16, 16, 19, 225), IM_COL32(34, 34, 39, 235), kText,
             14.0f)) {
        g_screen = Screen::Installations;
    }
    dl->AddLine(ImVec2(editMin.x + 18.0f, editMin.y + 30.0f), ImVec2(editMin.x + 30.0f, editMin.y + 18.0f), kMuted, 1.8f);
    dl->AddRectFilled(ImVec2(editMin.x + 27.0f, editMin.y + 15.0f), ImVec2(editMin.x + 33.0f, editMin.y + 21.0f), kMuted, 2.0f);

    // --------------------------------------------------------- profile rows
    float y = hMax.y + 22.0f;
    const int state = g_state.load();
    const std::string sessionTag = signedIn() ? "JAVA" : "JAVA";
    dl->AddCircleFilled(ImVec2(left + 5.0f, y + 9.0f), 4.0f, kPrimary, 12);
    text(g_fontBold, 19.0f, ImVec2(left + 18.0f, y - 2.0f), kText, "Last Played Profiles");

    // Java / Bedrock segmented control.
    const ImVec2 segMin(left + colW - 236.0f, y - 6.0f);
    const ImVec2 segMax(segMin.x + 236.0f, segMin.y + 34.0f);
    dl->AddRectFilled(segMin, segMax, kSurface, 12.0f);
    dl->AddRectFilled(ImVec2(segMin.x + 4.0f, segMin.y + 4.0f), ImVec2(segMin.x + 120.0f, segMax.y - 4.0f),
                      IM_COL32(34, 197, 94, 38), 9.0f);
    dl->AddRect(ImVec2(segMin.x + 4.0f, segMin.y + 4.0f), ImVec2(segMin.x + 120.0f, segMax.y - 4.0f),
                IM_COL32(34, 197, 94, 130), 9.0f);
    text(g_fontBold, 14.0f, ImVec2(segMin.x + 26.0f, segMin.y + 9.0f), kGreen, "Java");
    dl->AddCircleFilled(ImVec2(segMin.x + 100.0f, segMin.y + 17.0f), 6.0f, kGreen, 12);
    dl->AddLine(ImVec2(segMin.x + 97.0f, segMin.y + 17.0f), ImVec2(segMin.x + 100.0f, segMin.y + 20.0f),
                IM_COL32(10, 10, 12, 255), 1.6f);
    dl->AddLine(ImVec2(segMin.x + 100.0f, segMin.y + 20.0f), ImVec2(segMin.x + 104.0f, segMin.y + 13.0f),
                IM_COL32(10, 10, 12, 255), 1.6f);
    text(g_font, 14.0f, ImVec2(segMin.x + 140.0f, segMin.y + 9.0f), kFaint, "Bedrock");
    (void)sessionTag;

    y += 34.0f;
    const float rowH = 92.0f;
    if (g_installations.empty()) {
        const ImVec2 cardMin(left, y);
        const ImVec2 cardMax(left + colW, y + rowH);
        dl->AddRectFilled(cardMin, cardMax, kSurface, 18.0f);
        dl->AddRect(cardMin, cardMax, kBorderSoft, 18.0f);
        text(g_fontBold, 17.0f, ImVec2(cardMin.x + 22.0f, cardMin.y + 22.0f), kText, "No profile yet");
        text(g_font, 14.0f, ImVec2(cardMin.x + 22.0f, cardMin.y + 48.0f), kMuted,
             "Create one from the base version found in .minecraft");
        if (pill("##make", "Create profile", ImVec2(cardMax.x - 200.0f, cardMin.y + 24.0f), ImVec2(170.0f, 44.0f), kPrimary,
                 kPrimaryHover, IM_COL32(255, 255, 255, 255), 12.0f)) {
            createInstallation();
        }
    }

    for (size_t i = 0; i < g_installations.size() && i < 3; ++i) {
        const st::Installation& ins = g_installations[i];
        const bool selected = (int)i == g_active;
        const ImVec2 rMin(left, y);
        const ImVec2 rMax(left + colW, y + rowH);
        dl->AddRectFilled(rMin, rMax, selected ? IM_COL32(24, 24, 28, 255) : kSurface, 18.0f);
        dl->AddRect(rMin, rMax, selected ? IM_COL32(249, 115, 22, 90) : kBorderSoft, 18.0f);

        // Thumbnail.
        const ImVec2 tMin(rMin.x + 14.0f, rMin.y + 14.0f);
        const ImVec2 tMax(tMin.x + 108.0f, rMax.y - 14.0f);
        dl->PushClipRect(tMin, tMax, true);
        drawCover(dl, g_thumbTex[i % 4], tMin, tMax, 640.0f / 346.0f);
        dl->AddRectFilledMultiColor(tMin, tMax, IM_COL32(10, 10, 12, 40), IM_COL32(10, 10, 12, 40),
                                    IM_COL32(10, 10, 12, 150), IM_COL32(10, 10, 12, 150));
        dl->PopClipRect();
        dl->AddRect(tMin, tMax, IM_COL32(255, 255, 255, 20), 12.0f);
        dl->AddRectFilled(ImVec2(tMin.x + 8.0f, tMin.y + 8.0f), ImVec2(tMin.x + 38.0f, tMin.y + 38.0f),
                          IM_COL32(12, 12, 14, 210), 9.0f);
        text(g_fontBold, 16.0f, ImVec2(tMin.x + 18.0f, tMin.y + 14.0f), kPrimary, "S");

        text(g_fontBold, 18.0f, ImVec2(rMin.x + 140.0f, rMin.y + 22.0f), kText, ins.display);
        const std::string meta = (ins.loader.empty() ? std::string("Vanilla") : ins.loader) + "  -  " + ins.mcVersion;
        text(g_font, 14.0f, ImVec2(rMin.x + 140.0f, rMin.y + 50.0f), kMuted, meta);
        if (selected) {
            dl->AddCircleFilled(ImVec2(rMin.x + 140.0f + textWidth(g_font, 14.0f, meta) + 16.0f, rMin.y + 57.0f), 3.0f,
                                kPrimary, 10);
        }

        // Play.
        const bool busy = state == (int)Launch::Preparing || state == (int)Launch::Starting ||
                          state == (int)Launch::Injecting;
        const ImVec2 playMin(rMax.x - 196.0f, rMin.y + 24.0f);
        const ImU32 playFill = busy ? IM_COL32(40, 40, 46, 255) : kGreen;
        if (pill(("##play" + ins.id).c_str(), "", playMin, ImVec2(128.0f, 44.0f), playFill, kGreenHover)) {
            if (!busy) {
                g_active = (int)i;
                startLaunch();
            }
        }
        dl->AddTriangleFilled(ImVec2(playMin.x + 30.0f, playMin.y + 13.0f), ImVec2(playMin.x + 43.0f, playMin.y + 22.0f),
                              ImVec2(playMin.x + 30.0f, playMin.y + 31.0f), busy ? kFaint : IM_COL32(8, 24, 14, 255));
        text(g_fontBold, 16.0f, ImVec2(playMin.x + 52.0f, playMin.y + 12.0f), kText,
             busy ? "Working" : (state == (int)Launch::Running && selected ? "Running" : "Play"));

        // Gear.
        const ImVec2 gearMin(rMax.x - 60.0f, rMin.y + 24.0f);
        if (pill(("##gear" + ins.id).c_str(), "", gearMin, ImVec2(44.0f, 44.0f), kSurface2, kBorder, kText, 12.0f)) {
            g_active = (int)i;
            g_screen = Screen::Installations;
        }
        icon(dl, 6, ImVec2(gearMin.x + 22.0f, gearMin.y + 22.0f), kMuted);

        y += rowH + 12.0f;
    }

    // --------------------------------------------------------- client strip
    {
        const float tileW = (colW - 24.0f) / 3.0f;
        const std::string runtime = st::settings().javaPath.empty() ? std::string("Java 21 (bundled)") : std::string("Custom runtime");
        const std::string mem = std::to_string(st::settings().memoryMb) + " MB heap";
        struct Tile { const char* label; std::string value; const char* note; ImU32 dot; };
        const Tile tiles[] = {{"RUNTIME", runtime, "1.21.11 needs Java 21", kPrimary},
                              {"CLIENT", g_inject ? "Injected at launch" : "Injection off", "press PAGE DOWN in game", kGreen},
                              {"MEMORY", mem, "change in Settings", kGold}};
        float x = left;
        for (const auto& tile : tiles) {
            const ImVec2 tMin(x, y + 8.0f);
            const ImVec2 tMax(x + tileW - 12.0f, y + 92.0f);
            dl->AddRectFilled(tMin, tMax, kSurface, 16.0f);
            dl->AddRect(tMin, tMax, kBorderSoft, 16.0f);
            dl->AddCircleFilled(ImVec2(tMin.x + 16.0f, tMin.y + 18.0f), 4.0f, tile.dot, 10);
            text(g_fontBold, 11.0f, ImVec2(tMin.x + 28.0f, tMin.y + 13.0f), kFaint, tile.label);
            text(g_fontBold, 15.0f, ImVec2(tMin.x + 16.0f, tMin.y + 32.0f), kText, tile.value);
            text(g_font, 12.0f, ImVec2(tMin.x + 16.0f, tMin.y + 56.0f), kFaint, tile.note);
            x += tileW;
        }
        y += 100.0f;
    }

    // ------------------------------------------------------------- actions
    const float half = (colW - 12.0f) * 0.5f;
    const float actionY = origin.y + kHeight - 84.0f;
    if (pill("##manage", "", ImVec2(left, actionY), ImVec2(half, 52.0f), kPrimary, kPrimaryHover, kText, 16.0f)) {
        g_screen = Screen::Installations;
    }
    icon(dl, 1, ImVec2(left + 34.0f, actionY + 26.0f), IM_COL32(255, 255, 255, 240));
    text(g_fontBold, 16.0f, ImVec2(left + 56.0f, actionY + 17.0f), IM_COL32(255, 255, 255, 255), "Manage All Profiles");

    if (pill("##mods", "", ImVec2(left + half + 12.0f, actionY), ImVec2(half, 52.0f), kSurface, kSurface2, kText, 16.0f)) {
        if (activeIns) openPath(st::gameDirFor(*activeIns) + "\\mods");
    }
    dl->AddLine(ImVec2(left + half + 40.0f, actionY + 20.0f), ImVec2(left + half + 40.0f, actionY + 32.0f), kText, 1.8f);
    dl->AddLine(ImVec2(left + half + 34.0f, actionY + 26.0f), ImVec2(left + half + 46.0f, actionY + 26.0f), kText, 1.8f);
    text(g_fontBold, 16.0f, ImVec2(left + half + 60.0f, actionY + 17.0f), kText, "Add Mods");

    const std::string line = state == (int)Launch::Failed
                                 ? std::string("launch failed - open Settings > Java runtime, or read %APPDATA%\\Strata\\game.log")
                                 : (g_status.empty() ? std::string("Ready - Play launches Minecraft 1.21.11 with the client injected")
                                                     : g_status);
    text(g_font, 13.0f, ImVec2(left + 4.0f, actionY - 22.0f), state == (int)Launch::Failed ? kDanger : kFaint, line);
    if (pill("##openconsole", "Open console", ImVec2(left + colW - 132.0f, actionY - 34.0f), ImVec2(132.0f, 30.0f),
             kSurface, kSurface2, kText, 9.0f, g_fontBold, 13.0f)) {
        g_screen = Screen::Console;
    }

    // ------------------------------------------------------------ sidebar
    float sy = origin.y + kTopH + 18.0f;
    dl->AddCircleFilled(ImVec2(sideX + 5.0f, sy + 10.0f), 4.0f, kPrimary, 12);
    text(g_fontBold, 19.0f, ImVec2(sideX + 18.0f, sy), kText, "Latest News");
    text(g_font, 13.0f, ImVec2(sideX + kSideW - 58.0f, sy + 4.0f), kFaint, "View All");

    struct News { const char* tag; const char* title; const char* when; ImU32 color; int tex; };
    const News news[] = {{"LAUNCHER", "Java 21 runtime fix", "3d ago", kPrimary, 0},
                         {"CLIENT", "Symbols via JVMTI", "1d ago", kGreen, 2},
                         {"SERVERS", "Sign in for Donut SMP", "1w ago", kGold, 1}};
    sy += 34.0f;
    for (const auto& item : news) {
        const ImVec2 cMin(sideX, sy);
        const ImVec2 cMax(sideX + kSideW, sy + 112.0f);
        dl->AddRectFilled(cMin, cMax, kSurface, 18.0f);
        dl->AddRect(cMin, cMax, kBorderSoft, 18.0f);

        const float tagW = textWidth(g_fontBold, 12.0f, item.tag) + 18.0f;
        dl->AddRectFilled(ImVec2(cMin.x + 16.0f, cMin.y + 16.0f), ImVec2(cMin.x + 16.0f + tagW, cMin.y + 36.0f),
                          fade(item.color, 0.18f), 7.0f);
        text(g_fontBold, 12.0f, ImVec2(cMin.x + 25.0f, cMin.y + 21.0f), item.color, item.tag);
        text(g_fontBold, 15.0f, ImVec2(cMin.x + 16.0f, cMin.y + 46.0f), kText,
             std::string(item.title).size() > 26 ? std::string(item.title).substr(0, 25) + "..." : item.title);
        text(g_font, 12.0f, ImVec2(cMin.x + 16.0f, cMin.y + 84.0f), kFaint, item.when);

        const ImVec2 tMin(cMax.x - 106.0f, cMin.y + 14.0f);
        const ImVec2 tMax(cMax.x - 14.0f, cMax.y - 14.0f);
        dl->PushClipRect(tMin, tMax, true);
        drawCover(dl, g_thumbTex[item.tex], tMin, tMax, 1.0f);
        dl->AddRectFilledMultiColor(tMin, tMax, IM_COL32(10, 10, 12, 20), IM_COL32(10, 10, 12, 120),
                                    IM_COL32(10, 10, 12, 120), IM_COL32(10, 10, 12, 20));
        dl->PopClipRect();
        dl->AddRect(tMin, tMax, IM_COL32(255, 255, 255, 18), 12.0f);
        sy += 124.0f;
    }

    // Client promo.
    {
        const ImVec2 cMin(sideX, sy);
        const ImVec2 cMax(sideX + kSideW, sy + 120.0f);
        dl->AddRectFilled(cMin, cMax, IM_COL32(28, 52, 78, 255), 18.0f);
        dl->AddRectFilledMultiColor(cMin, cMax, IM_COL32(56, 110, 168, 255), IM_COL32(30, 74, 120, 255),
                                    IM_COL32(20, 40, 66, 255), IM_COL32(26, 58, 96, 255));
        dl->AddRect(cMin, cMax, IM_COL32(140, 200, 255, 60), 18.0f);
        text(g_fontBold, 18.0f, ImVec2(cMin.x + 18.0f, cMin.y + 16.0f), IM_COL32(255, 255, 255, 250), "VESPER CLIENT");
        text(g_font, 13.0f, ImVec2(cMin.x + 18.0f, cMin.y + 42.0f), IM_COL32(226, 240, 255, 210),
             "ESP, totem, item finder, freecam");
        if (pill("##clientdir", "Open client folder", ImVec2(cMin.x + 18.0f, cMax.y - 46.0f), ImVec2(196.0f, 32.0f),
                 IM_COL32(255, 255, 255, 26), IM_COL32(255, 255, 255, 46), IM_COL32(255, 255, 255, 250), 9.0f, g_font,
                 13.0f)) {
            openPath(st::appDataDir() + "\\Vesper");
        }
        sy += 132.0f;
    }

    // Session card.
    {
        const ImVec2 cMin(sideX, origin.y + kHeight - 152.0f);
        const ImVec2 cMax(sideX + kSideW, origin.y + kHeight - 28.0f);
        dl->AddRectFilled(cMin, cMax, kSurface, 18.0f);
        dl->AddRect(cMin, cMax, kBorderSoft, 18.0f);
        text(g_fontBold, 12.0f, ImVec2(cMin.x + 18.0f, cMin.y + 16.0f), kFaint, "SESSION");
        text(g_fontBold, 17.0f, ImVec2(cMin.x + 18.0f, cMin.y + 36.0f), kText,
             signedIn() ? player : std::string("Offline session"));
        text(g_font, 13.0f, ImVec2(cMin.x + 18.0f, cMin.y + 62.0f), signedIn() ? kGold : kMuted,
             signedIn() ? "online servers available" : "sign in to join Donut SMP");
        if (pill("##session", signedIn() ? "Manage account" : "Sign in", ImVec2(cMax.x - 160.0f, cMax.y - 52.0f),
                 ImVec2(142.0f, 36.0f), signedIn() ? kSurface2 : kGold,
                 signedIn() ? kBorder : IM_COL32(255, 208, 112, 255), signedIn() ? kText : IM_COL32(40, 28, 6, 255), 10.0f,
                 g_fontBold, 14.0f)) {
            g_screen = Screen::Settings;
        }
    }
}
// --------------------------------------------------------- installations view
void drawInstallations(ImVec2 origin) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 min(origin.x + kRailW, origin.y + kTopH);
    const ImVec2 max(origin.x + kWidth, origin.y + kHeight - kBottomH);
    dl->AddRectFilled(min, max, kBg);

    text(g_fontTitle, 30.0f, ImVec2(min.x + 32.0f, min.y + 26.0f), kText, "Installations");
    text(g_font, 16.0f, ImVec2(min.x + 34.0f, min.y + 66.0f), kMuted,
         "Each installation is its own version with its own mods folder. Worlds stay shared.");

    float y = min.y + 104.0f;
    if (g_installations.empty()) {
        const ImVec2 card(min.x + 32.0f, y);
        const ImVec2 cardMax(min.x + 640.0f, y + 120.0f);
        dl->AddRectFilled(card, cardMax, kSurface);
        dl->AddRect(card, cardMax, kBorder);
        text(g_fontBold, 17.0f, ImVec2(card.x + 20.0f, card.y + 18.0f), kText, "No installation yet");
        text(g_font, 15.0f, ImVec2(card.x + 20.0f, card.y + 44.0f), kMuted,
             st::pickBaseVersion().empty() ? "No playable base version found in .minecraft"
                                           : "Base version found: " + st::pickBaseVersion());
        ImGui::SetCursorScreenPos(ImVec2(card.x + 20.0f, card.y + 70.0f));
        if (ghostButton("##mk", "Create installation", ImVec2(190.0f, 34.0f))) createInstallation();
        return;
    }

    for (size_t i = 0; i < g_installations.size(); ++i) {
        const st::Installation& ins = g_installations[i];
        const ImVec2 card(min.x + 32.0f, y);
        const ImVec2 cardMax(min.x + kWidth - kRailW - 32.0f, y + 92.0f);
        const bool selected = (int)i == g_active;
        dl->AddRectFilled(card, cardMax, selected ? IM_COL32(42, 42, 42, 255) : kSurface);
        dl->AddRect(card, cardMax, selected ? kPrimary : kBorder, 0, 0, selected ? 2.0f : 1.0f);

        drawCover(dl, g_thumbTex[i % 4], ImVec2(card.x + 12.0f, card.y + 12.0f), ImVec2(card.x + 112.0f, card.y + 80.0f), 640.0f / 346.0f);

        text(g_fontBold, 18.0f, ImVec2(card.x + 130.0f, card.y + 16.0f), kText, ins.display);
        text(g_font, 15.0f, ImVec2(card.x + 130.0f, card.y + 42.0f), kMuted,
             (ins.loader.empty() ? std::string("vanilla") : ins.loader) + "  ·  " + ins.id);
        text(g_font, 14.0f, ImVec2(card.x + 130.0f, card.y + 64.0f), kFaint, st::gameDirFor(ins));

        ImGui::SetCursorScreenPos(ImVec2(cardMax.x - 330.0f, card.y + 30.0f));
        if (ghostButton(("##open" + ins.id).c_str(), "Open folder", ImVec2(130.0f, 32.0f))) {
            openPath(st::gameDirFor(ins));
        }
        ImGui::SetCursorScreenPos(ImVec2(cardMax.x - 190.0f, card.y + 30.0f));
        if (ghostButton(("##sel" + ins.id).c_str(), selected ? "Selected" : "Select", ImVec2(90.0f, 32.0f))) {
            g_active = (int)i;
        }
        ImGui::SetCursorScreenPos(ImVec2(cardMax.x - 88.0f, card.y + 30.0f));
        if (ghostButton(("##del" + ins.id).c_str(), "Remove", ImVec2(76.0f, 32.0f))) {
            std::string err;
            if (st::removeInstallation(ins, err)) recreateInstallations();
        }
        y += 104.0f;
    }

    ImGui::SetCursorScreenPos(ImVec2(min.x + 32.0f, y + 8.0f));
    if (ghostButton("##new", "+ New installation", ImVec2(190.0f, 36.0f))) createInstallation();
    text(g_font, 14.0f, ImVec2(min.x + 240.0f, y + 16.0f), kFaint,
         "base: " + (st::pickBaseVersion().empty() ? std::string("none found") : st::pickBaseVersion()));
}

// ----------------------------------------------------------------- console
void drawConsole(ImVec2 origin) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 min(origin.x + kRailW, origin.y + kTopH);
    const float contentW = kWidth - kRailW - kPad * 2.0f;
    const float left = min.x + kPad;
    const float right = left + contentW;
    dl->AddRectFilled(min, ImVec2(origin.x + kWidth, origin.y + kHeight), kBg);

    const int state = g_state.load();
    const bool busy = state == (int)Launch::Preparing || state == (int)Launch::Starting ||
                      state == (int)Launch::Injecting || state == (int)Launch::Running;
    std::string sub = "Not started";
    if (state == (int)Launch::Preparing) sub = "Preparing profile - checking files and the runtime";
    else if (state == (int)Launch::Starting) sub = "Building command - starting the Minecraft process";
    else if (state == (int)Launch::Injecting) sub = "Waiting for the game window - injecting the client";
    else if (state == (int)Launch::Running) sub = "Minecraft running - pid " + std::to_string(g_pid);
    else if (state == (int)Launch::Failed) sub = "Launch failed - read the HOST lines below";

    text(g_fontTitle, 30.0f, ImVec2(left, min.y + 24.0f), kText, "Strata Console");
    text(g_font, 15.0f, ImVec2(left, min.y + 62.0f), state == (int)Launch::Failed ? kDanger : kMuted, sub);

    ImGui::SetCursorScreenPos(ImVec2(right - 302.0f, min.y + 26.0f));
    if (ghostButton("##export", "Export", ImVec2(120.0f, 40.0f))) exportConsole();
    ImGui::SetCursorScreenPos(ImVec2(right - 170.0f, min.y + 26.0f));
    if (blockButton("##terminate", "Terminate", ImVec2(170.0f, 40.0f), kSurface2, kBorder, busy)) stopGame();

    // ------------------------------------------------------------- stat tiles
    double memoryMb = 0.0;
    sampleProcess(g_pid, memoryMb);
    const double elapsed = !g_launchTimed ? 0.0 : (busy ? std::chrono::duration<double>(std::chrono::steady_clock::now() - g_launchStarted).count() : g_playSeconds);
    char playBuf[16];
    if (g_launchTimed && elapsed > 0.0) std::snprintf(playBuf, sizeof(playBuf), "%02d:%02d", (int)elapsed / 60, (int)elapsed % 60);
    else std::snprintf(playBuf, sizeof(playBuf), "--:--");
    char cpuBuf[32];
    if (g_pid && g_cpuPid == g_pid) std::snprintf(cpuBuf, sizeof(cpuBuf), "%.1f%%", g_cpuPercent);
    else std::snprintf(cpuBuf, sizeof(cpuBuf), "--");
    char memBuf[32];
    if (g_pid && memoryMb > 0.0) std::snprintf(memBuf, sizeof(memBuf), "%.0f MB", memoryMb);
    else std::snprintf(memBuf, sizeof(memBuf), "--");

    const float tileY = min.y + 108.0f;
    const float tileH = 70.0f;
    const float tileGap = 12.0f;
    const float tileW = (contentW - tileGap * 3.0f) / 4.0f;
    const std::string client = g_inject ? (busy ? "Injected at launch" : "Injected at launch") : "Injection off";
    struct Stat { const char* label; std::string value; ImU32 dot; };
    const Stat stats[] = {{"PLAYTIME", playBuf, kPrimary},
                          {"CPU", cpuBuf, kGreen},
                          {"MEMORY", memBuf, kGold},
                          {"CLIENT", client, kGreen}};
    float sx = left;
    for (const auto& tile : stats) {
        const ImVec2 tMin(sx, tileY);
        const ImVec2 tMax(sx + tileW, tileY + tileH);
        dl->AddRectFilled(tMin, tMax, kSurface, 14.0f);
        dl->AddRect(tMin, tMax, kBorderSoft, 14.0f);
        dl->AddCircleFilled(ImVec2(tMin.x + 16.0f, tMin.y + 18.0f), 4.0f, tile.dot, 10);
        text(g_fontBold, 11.0f, ImVec2(tMin.x + 28.0f, tMin.y + 12.0f), kFaint, tile.label);
        text(g_fontBold, 18.0f, ImVec2(tMin.x + 16.0f, tMin.y + 34.0f), kText, tile.value);
        sx += tileW + tileGap;
    }

    // ---------------------------------------------------------------- search
    float y = tileY + tileH + 16.0f;
    ImGui::SetCursorScreenPos(ImVec2(left, y));
    ImGui::SetNextItemWidth(contentW);
    ImGui::InputTextWithHint("##logsearch", "Search console", g_logSearch, sizeof(g_logSearch));

    // --------------------------------------------------------------- filters
    y += 54.0f;
    const char* tabs[] = {"All", "Game", "Host"};
    float tabX = left;
    for (int i = 0; i < 3; ++i) {
        const bool active = g_logFilter == i;
        if (pill(("##filter" + std::to_string(i)).c_str(), tabs[i], ImVec2(tabX, y), ImVec2(78.0f, 34.0f),
                 active ? kSurface2 : kSurface, kBorder, active ? kText : kMuted, 10.0f, g_fontBold, 14.0f)) {
            g_logFilter = i;
        }
        if (active) {
            dl->AddRect(ImVec2(tabX, y), ImVec2(tabX + 78.0f, y + 34.0f), IM_COL32(249, 115, 22, 120), 10.0f);
        }
        tabX += 86.0f;
    }

    if (pill("##pause", g_logPause ? "Paused" : "Pause", ImVec2(right - 318.0f, y), ImVec2(92.0f, 34.0f),
             g_logPause ? IM_COL32(249, 115, 22, 40) : kSurface, kSurface2,
             g_logPause ? kPrimary : kMuted, 10.0f, g_fontBold, 14.0f)) {
        g_logPause = !g_logPause;
        if (g_logPause) {
            std::lock_guard lock(g_logMutex);
            g_logFrozen = g_log;
        }
    }
    if (pill("##autoscroll", "Autoscroll", ImVec2(right - 216.0f, y), ImVec2(120.0f, 34.0f),
             g_logAutoscroll ? IM_COL32(34, 197, 94, 30) : kSurface, kSurface2,
             g_logAutoscroll ? kGreen : kMuted, 10.0f, g_fontBold, 14.0f)) {
        g_logAutoscroll = !g_logAutoscroll;
    }
    dl->AddCircleFilled(ImVec2(right - 108.0f, y + 17.0f), 6.0f, g_logAutoscroll ? kGreen : kFaint, 12);

    if (pill("##copylog", "Copy", ImVec2(right - 96.0f, y), ImVec2(96.0f, 34.0f), kSurface, kSurface2, kText, 10.0f,
             g_fontBold, 14.0f)) {
        std::vector<LogEntry> copy;
        {
            std::lock_guard lock(g_logMutex);
            copy = g_logPause ? g_logFrozen : g_log;
        }
        const std::string needle = lowerCase(g_logSearch);
        std::string all;
        for (const auto& entry : copy) {
            if (g_logFilter == 1 && entry.kind != LogKind::Game) continue;
            if (g_logFilter == 2 && entry.kind != LogKind::Host) continue;
            if (!needle.empty() && lowerCase(entry.text).find(needle) == std::string::npos) continue;
            all += entry.time + "  " + (entry.kind == LogKind::Host ? "HOST" : "GAME") + "  " + entry.text + "\n";
        }
        ImGui::SetClipboardText(all.c_str());
    }

    // ------------------------------------------------------------- log panel
    const float panelY = y + 50.0f;
    const float panelH = origin.y + kHeight - 24.0f - panelY;
    dl->AddRectFilled(ImVec2(left, panelY), ImVec2(right, panelY + panelH), kSurface, 14.0f);
    dl->AddRect(ImVec2(left, panelY), ImVec2(right, panelY + panelH), kBorderSoft, 14.0f);

    std::vector<LogEntry> view;
    {
        std::lock_guard lock(g_logMutex);
        view = g_logPause ? g_logFrozen : g_log;
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 14.0f));
    ImGui::SetCursorScreenPos(ImVec2(left + 1.0f, panelY + 1.0f));
    ImGui::BeginChild("##consolelines", ImVec2(contentW - 2.0f, panelH - 2.0f), false, ImGuiWindowFlags_NoBackground);
    {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const std::string needle = lowerCase(g_logSearch);
        float ly = start.y;
        size_t shown = 0;
        for (const auto& entry : view) {
            if (g_logFilter == 1 && entry.kind != LogKind::Game) continue;
            if (g_logFilter == 2 && entry.kind != LogKind::Host) continue;
            if (!needle.empty() && lowerCase(entry.text).find(needle) == std::string::npos) continue;
            cdl->AddText(g_fontMono, 13.0f, ImVec2(start.x, ly), kFaint, entry.time.c_str());
            cdl->AddText(g_fontBold, 13.0f, ImVec2(start.x + 70.0f, ly),
                         entry.kind == LogKind::Host ? kPrimary : kGreen,
                         entry.kind == LogKind::Host ? "HOST" : "GAME");
            cdl->AddText(g_fontMono, 13.0f, ImVec2(start.x + 130.0f, ly), IM_COL32(226, 226, 232, 255),
                         entry.text.c_str());
            ly += 24.0f;
            ++shown;
        }
        if (shown == 0) {
            cdl->AddText(g_font, 15.0f, ImVec2(start.x, start.y + 4.0f), kFaint,
                         view.empty() ? "Console is empty - press Play on the home screen to start a launch."
                                      : "No lines match this filter or search.");
            ly += 30.0f;
        }
        ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, std::max(4.0f, ly - start.y)));
        if (g_logAutoscroll) ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ---------------------------------------------------------------- settings
void drawSettings(ImVec2 origin) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 min(origin.x + kRailW, origin.y + kTopH);
    const ImVec2 max(origin.x + kWidth, origin.y + kHeight - kBottomH);
    dl->AddRectFilled(min, max, kBg);

    text(g_fontTitle, 30.0f, ImVec2(min.x + 32.0f, min.y + 26.0f), kText, "Settings");
    text(g_font, 16.0f, ImVec2(min.x + 34.0f, min.y + 66.0f), kMuted, "Applies to the next launch.");

    float y = min.y + 108.0f;
    const float fieldW = 560.0f;

    auto label = [&](const char* textLabel, const char* hint) {
        text(g_fontBold, 15.0f, ImVec2(min.x + 34.0f, y), kText, textLabel);
        if (hint) text(g_font, 14.0f, ImVec2(min.x + 34.0f + textWidth(g_fontBold, 15.0f, textLabel) + 10.0f, y + 1.0f), kFaint, hint);
    };

    // ---------------------------------------------------------------- account
    const int sign = g_sign.load();
    label("ACCOUNT", signedIn() ? "Microsoft session - online servers available" : "not signed in - Microsoft sign-in is required to play");
    {
        const ImVec2 card(min.x + 34.0f, y + 24.0f);
        const ImVec2 cardMax(min.x + 34.0f + fieldW + 130.0f, card.y + 68.0f);
        dl->AddRectFilled(card, cardMax, kSurface, 14.0f);
        dl->AddRect(card, cardMax, signedIn() ? kPrimary : kBorderSoft, 14.0f);

        // The status text stays inside the card and stops before the button, so
        // a long Microsoft error cannot run underneath it.
        const float textSpace = cardMax.x - 206.0f - (card.x + 14.0f);
        dl->PushClipRect(card, ImVec2(cardMax.x - 198.0f, cardMax.y), true);
        if (sign == (int)Sign::Waiting) {
            text(g_font, 13.0f, ImVec2(card.x + 14.0f, card.y + 8.0f), kFaint, "CODE");
            text(g_fontMono, 24.0f, ImVec2(card.x + 14.0f, card.y + 24.0f), kText, g_signCode);
            text(g_font, 14.0f, ImVec2(card.x + 160.0f, card.y + 22.0f), kMuted,
                 ellipsize(g_font, 14.0f, "open " + g_signUri + " and enter the code", textSpace));
            text(g_font, 13.0f, ImVec2(card.x + 160.0f, card.y + 44.0f), kFaint, "waiting for the browser sign-in...");
        } else if (signedIn()) {
            text(g_fontBold, 17.0f, ImVec2(card.x + 14.0f, card.y + 12.0f), kText,
                 ellipsize(g_fontBold, 17.0f, st::settings().userName, textSpace));
            text(g_font, 14.0f, ImVec2(card.x + 14.0f, card.y + 38.0f), kPrimary,
                 ellipsize(g_font, 14.0f, "online - Donut SMP and other servers will accept this session", textSpace));
        } else {
            text(g_fontBold, 17.0f, ImVec2(card.x + 14.0f, card.y + 12.0f), kText,
                 sign == (int)Sign::Requesting ? "starting sign-in..." : "Not signed in");
            text(g_font, 14.0f, ImVec2(card.x + 14.0f, card.y + 38.0f), kMuted,
                 ellipsize(g_font, 14.0f, sign == (int)Sign::Failed ? signMessage() : "sign in to join online servers",
                           textSpace));
        }
        dl->PopClipRect();

        ImGui::SetCursorScreenPos(ImVec2(cardMax.x - 190.0f, card.y + 16.0f));
        if (signedIn()) {
            if (ghostButton("##signout", "Sign out", ImVec2(120.0f, 36.0f))) signOut();
        } else if (blockButton("##signin", sign == (int)Sign::Waiting ? "WAITING" : "SIGN IN", ImVec2(176.0f, 38.0f),
                              kPrimary, kPrimaryEdge, sign != (int)Sign::Requesting)) {
            startSignIn();
        }
    }
    y += 112.0f;

    label("MICROSOFT CLIENT ID", "needed for online servers (Donut SMP)");
    ImGui::SetCursorScreenPos(ImVec2(min.x + 34.0f, y + 26.0f));
    ImGui::SetNextItemWidth(fieldW);
    if (ImGui::InputText("##clientid", g_clientBuf, sizeof(g_clientBuf))) {
        st::settings().clientId = g_clientBuf;
        st::saveSettings();
    }
    // Breathing room under the field: the hint used to sit right on its edge.
    text(g_font, 13.0f, ImVec2(min.x + 34.0f, y + 80.0f), kFaint,
         "portal.azure.com > App registrations > mobile/desktop app, then paste the Application (client) ID");
    y += 102.0f;

    label("PLAYER NAME", "username sent to the game (Microsoft name when signed in)");
    ImGui::SetCursorScreenPos(ImVec2(min.x + 34.0f, y + 24.0f));
    ImGui::SetNextItemWidth(fieldW);
    if (ImGui::InputText("##user", g_userBuf, sizeof(g_userBuf))) {
        st::settings().userName = g_userBuf;
        st::saveSettings();
    }
    y += 64.0f;

    label("MEMORY", "heap for the game");
    ImGui::SetCursorScreenPos(ImVec2(min.x + 34.0f, y + 24.0f));
    ImGui::SetNextItemWidth(fieldW);
    if (ImGui::SliderInt("##mem", &g_memory, 1024, 16384, "%d MB")) {
        st::settings().memoryMb = g_memory;
        st::saveSettings();
    }
    y += 64.0f;

    label("JAVA RUNTIME", "blank = auto-detect, Strata ships Java 21");
    ImGui::SetCursorScreenPos(ImVec2(min.x + 34.0f, y + 24.0f));
    ImGui::SetNextItemWidth(fieldW);
    if (ImGui::InputText("##java", g_javaBuf, sizeof(g_javaBuf))) {
        st::settings().javaPath = g_javaBuf;
        st::saveSettings();
    }
    ImGui::SetCursorScreenPos(ImVec2(min.x + 34.0f + fieldW + 12.0f, y + 24.0f));
    if (ghostButton("##auto", "Detected", ImVec2(110.0f, 38.0f))) {
        std::string source;
        const std::string java = st::detectJava(source);
        std::snprintf(g_javaBuf, sizeof(g_javaBuf), "%s", java.c_str());
        st::settings().javaPath = java;
        st::saveSettings();
    }
    y += 64.0f;

    label("INJECT CLIENT", "attach vesper-client.dll when the game starts");
    ImGui::SetCursorScreenPos(ImVec2(min.x + 34.0f, y + 22.0f));
    if (ImGui::Checkbox("##inject", &g_inject)) {
        st::settings().injectClient = g_inject;
        st::saveSettings();
    }
    y += 56.0f;

    text(g_fontBold, 15.0f, ImVec2(min.x + 34.0f, y), kText, "FOLDERS");
    ImGui::SetCursorScreenPos(ImVec2(min.x + 34.0f, y + 26.0f));
    if (ghostButton("##mcdir", "Open .minecraft", ImVec2(160.0f, 34.0f))) openPath(st::settings().mcDir);
    ImGui::SetCursorScreenPos(ImVec2(min.x + 206.0f, y + 26.0f));
    if (ghostButton("##strata", "Open Strata folder", ImVec2(170.0f, 34.0f))) openPath(st::appDataDir());
    ImGui::SetCursorScreenPos(ImVec2(min.x + 388.0f, y + 26.0f));
    if (ghostButton("##gamelog", "Open game log", ImVec2(140.0f, 34.0f))) openPath(st::logPath());
    ImGui::SetCursorScreenPos(ImVec2(min.x + 540.0f, y + 26.0f));
    if (ghostButton("##console", "Open console", ImVec2(140.0f, 34.0f))) g_screen = Screen::Console;
}

// ------------------------------------------------------------------ window
bool g_dragging = false;

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam)) return true;
    switch (message) {
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

typedef HGLRC(WINAPI* PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int*);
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
    const int format = ChoosePixelFormat(dc, &descriptor);
    if (!format) return nullptr;
    SetPixelFormat(dc, format, &descriptor);
    HGLRC legacy = wglCreateContext(dc);
    if (!legacy) return nullptr;
    wglMakeCurrent(dc, legacy);
    auto createAttribs = reinterpret_cast<PFN_wglCreateContextAttribsARB>(wglGetProcAddress("wglCreateContextAttribsARB"));
    if (createAttribs) {
        const int attribs[] = {0x2091, 3, 0x2092, 3, 0x9126, 0x00000001, 0};
        if (HGLRC core = createAttribs(dc, nullptr, attribs)) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(legacy);
            wglMakeCurrent(dc, core);
            return core;
        }
    }
    return legacy;
}

} // namespace

namespace st {
int runApp(HINSTANCE instance) {
    // Per-monitor DPI awareness: the layout is authored in real pixels.
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtx = BOOL(WINAPI*)(HANDLE);
        if (auto setCtx = reinterpret_cast<SetDpiCtx>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"))) {
            setCtx(reinterpret_cast<HANDLE>(-4)); // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        } else {
            SetProcessDPIAware();
        }
    }
    st::loadSettings();
    recreateInstallations();

    // Drawing-only override so each screen can be captured without clicking.
    if (const char* forced = std::getenv("STRATA_SCREEN")) {
        const std::string name(forced);
        if (name == "installations") g_screen = Screen::Installations;
        else if (name == "settings") g_screen = Screen::Settings;
        else if (name == "console") g_screen = Screen::Console;
    }
    loadConsoleLog();
    if (FILE* gameLog = std::fopen(st::logPath().c_str(), "rb")) {
        std::fseek(gameLog, 0, SEEK_END);
        g_gameLogOffset = std::ftell(gameLog);
        std::fclose(gameLog);
    }
    consoleLog(LogKind::Host, "Strata launcher started - ready.");

    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir(exePath);
    const size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir = dir.substr(0, slash + 1);
    g_exeDir = narrow(dir);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.lpszClassName = L"StrataLauncher";
    RegisterClassExW(&wc);

    RECT rect{0, 0, (LONG)kWidth, (LONG)kHeight};
    AdjustWindowRectEx(&rect, WS_POPUP, FALSE, WS_EX_APPWINDOW);
    HWND window = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"Strata", WS_POPUP | WS_VISIBLE, 60, 40,
                                  rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;

    RECT screen{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &screen, 0);
    SetWindowPos(window, nullptr, screen.left + ((screen.right - screen.left) - (LONG)kWidth) / 2,
                 screen.top + ((screen.bottom - screen.top) - (LONG)kHeight) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);

    HGLRC context = createContext(window);
    if (!context) {
        MessageBoxW(window, L"Could not create an OpenGL context.", L"Strata", MB_ICONERROR);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    applyStyle();
    loadFonts();
    ImGui_ImplWin32_Init(window);
    ImGui_ImplOpenGL3_Init("#version 150");

    g_heroTex = loadBmp(g_exeDir + "assets\\hero.bmp");
    if (!g_heroTex) g_heroTex = loadBmp(g_exeDir + "assets\\cherry.bmp");
    if (!g_heroTex) g_heroTex = loadBmp(g_exeDir + "assets\\meadow.bmp");
    g_thumbTex[0] = loadBmp(g_exeDir + "assets\\hero.bmp");
    if (!g_thumbTex[0]) g_thumbTex[0] = loadBmp(g_exeDir + "assets\\cherry.bmp");
    if (!g_thumbTex[0]) g_thumbTex[0] = loadBmp(g_exeDir + "assets\\meadow.bmp");
    g_thumbTex[1] = loadBmp(g_exeDir + "assets\\frost.bmp");
    g_thumbTex[2] = loadBmp(g_exeDir + "assets\\dune.bmp");
    g_thumbTex[3] = loadBmp(g_exeDir + "assets\\ember.bmp");

    std::snprintf(g_userBuf, sizeof(g_userBuf), "%s", st::settings().userName.c_str());
    std::snprintf(g_javaBuf, sizeof(g_javaBuf), "%s", st::settings().javaPath.c_str());
    std::snprintf(g_clientBuf, sizeof(g_clientBuf), "%s", st::settings().clientId.c_str());
    g_memory = st::settings().memoryMb;
    g_inject = st::settings().injectClient;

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
        if (!visible) break;

        RECT client{};
        GetClientRect(window, &client);
        const int width = client.right;
        const int height = client.bottom;
        if (width <= 0 || height <= 0) continue;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->Pos);
        ImGui::SetNextWindowSize(viewport->Size);
        ImGui::Begin("##strata", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = viewport->Pos;
        dl->AddRectFilled(origin, ImVec2(origin.x + kWidth, origin.y + kHeight), kBg);

        drawRail(dl, origin);
        drawTopBar(dl, origin);

        ImGui::PushClipRect(ImVec2(origin.x + kRailW, origin.y + kTopH), ImVec2(origin.x + kWidth, origin.y + kHeight - kBottomH), true);
        if (g_screen == Screen::Play) drawPlay(origin);
        else if (g_screen == Screen::Installations) drawInstallations(origin);
        else if (g_screen == Screen::Console) drawConsole(origin);
        else drawSettings(origin);
        pollGameLog();
        ImGui::PopClipRect();

        // Drag the window by the empty part of the top bar.
        ImGui::SetCursorScreenPos(ImVec2(origin.x + kRailW + 420.0f, origin.y));
        ImGui::InvisibleButton("##drag", ImVec2(520.0f, kTopH));
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            RECT r{};
            GetWindowRect(window, &r);
            SetWindowPos(window, nullptr, r.left + (LONG)delta.x, r.top + (LONG)delta.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        }

        ImGui::End();

        ImGui::Render();
        glViewport(0, 0, width, height);
        glClearColor(10.0f / 255.0f, 10.0f / 255.0f, 12.0f / 255.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SwapBuffers(GetDC(window));
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
} // namespace st
