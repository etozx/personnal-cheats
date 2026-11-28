// Dev-only preview for the in-game enhancer menu.
//
// The overlay normally needs a live JVM, which makes theme work impossible to
// look at without a game session. This target renders the real menu::draw over
// a still backdrop with stubbed feature state, so the UI can be checked and
// screenshotted. It is not shipped inside the client.

#include <windows.h>
#include <GL/gl.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_win32.h"

#include "client/core/config.h"
#include "client/features/features.h"
#include "client/modules/module.h"
#include "client/ui/menu.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

constexpr int kWidth = 1280;
constexpr int kHeight = 800;

// ---------------------------------------------------------------- stub state
std::vector<std::string> g_modules{"ESP", "Auto totem", "Finder"};
std::vector<std::string> g_found{"diamond_pickaxe Â· 34 m", "enchanted_golden_apple Â· 12 m"};

} // namespace

namespace vp::features {

void initializeGraphics() {}
void onTick(JNIEnv*) {}
void onFrame(JNIEnv*, float, int, int) {}
void drawOverlay(ImDrawList*, ImVec2) {}
bool worldToScreen(const Vec3&, ImVec2&, float&) { return false; }

std::vector<std::string> activeModules() { return g_modules; }
std::vector<std::string> foundItems() { return g_found; }

std::vector<FinderEntry> finderEntries() {
    std::vector<FinderEntry> entries(4);
    entries[0] = {FindSource::Dropped, 102.5, 64.0, -33.2, 6.0, "Diamond Pickaxe", "minecraft:diamond_pickaxe", 1, -1};
    entries[1] = {FindSource::Container, 98.5, 63.5, -40.5, 11.0, "Diamond", "minecraft:diamond", 23, -1};
    entries[2] = {FindSource::Frame, 90.5, 66.5, -28.5, 17.0, "Elytra", "minecraft:elytra", 1, -1};
    entries[3] = {FindSource::ArmorStand, 120.5, 64.0, -20.5, 25.0, "Netherite Chestplate",
                  "minecraft:netherite_chestplate", 1, -1};
    return entries;
}
void drawFinderPanel(ImVec2) {}

Status status() {
    Status s;
    s.tickHook = true;
    s.cameraOverride = true;
    s.depthSampler = true;
    s.players = 3;
    s.items = 9;
    s.tps = 20.0f;
    s.totemState = "ready";
    return s;
}

} // namespace vp::features

namespace {

// Stand-ins for the real modules (which need a JVM) so the click GUI has
// something to show.
class DemoModule final : public vp::client::Module {
public:
    DemoModule(const char* name, vp::client::Category category, bool* enabled, bool settings)
        : Module(name, "preview module", category, enabled), settings_(settings) {}
    bool hasSettings() const override { return settings_; }
    void drawSettings() override { ImGui::TextDisabled("settings"); }

private:
    bool settings_;
};

void registerDemoModules() {
    using vp::client::Category;
    vp::client::Settings& s = vp::client::settings();
    auto& m = vp::client::ModuleManager::instance();
    m.add<DemoModule>("AutoTotem", Category::Combat, &s.autoTotemEnabled, true);
    m.add<DemoModule>("AutoTool", Category::Player, &s.autoToolEnabled, true);
    m.add<DemoModule>("FastPlace", Category::Player, &s.fastPlaceEnabled, false);
    m.add<DemoModule>("ESP", Category::Render, &s.espEnabled, true);
    m.add<DemoModule>("ItemFinder", Category::Render, &s.finderEnabled, true);
    m.add<DemoModule>("Freecam", Category::Render, &s.freecamEnabled, true);
    m.add<DemoModule>("NameProtect", Category::Render, &s.nameHiderEnabled, true);
    m.add<DemoModule>("Scaffold", Category::World, &s.scaffoldEnabled, true);
    m.add<DemoModule>("XRay", Category::Render, &s.xrayEnabled, true);
    m.add<DemoModule>("BaseFinder", Category::World, &s.baseFinderEnabled, true);
    m.add<DemoModule>("LightFinder", Category::World, &s.lightFinderEnabled, true);
    m.add<DemoModule>("SpawnerFinder", Category::World, &s.spawnerFinderEnabled, true);
    m.add<DemoModule>("AmethystFinder", Category::World, &s.amethystFinderEnabled, true);
    m.add<DemoModule>("SignFinder", Category::World, &s.signFinderEnabled, true);
    m.add<DemoModule>("TrackerFinder", Category::World, &s.trackerFinderEnabled, true);
    m.add<DemoModule>("KillAura", Category::Combat, &s.killAuraEnabled, true);
    m.add<DemoModule>("AimAssist", Category::Combat, &s.aimAssistEnabled, true);
    m.add<DemoModule>("SpearMacro", Category::Combat, &s.spearEnabled, true);
    m.add<DemoModule>("AutoArmor", Category::Player, &s.autoArmorEnabled, true);
    m.add<DemoModule>("ClickGUI", Category::Client, nullptr, true);
}

} // namespace

namespace {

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
    std::vector<unsigned char> pixels(static_cast<size_t>(stride) * height);
    std::fseek(file, fh.bfOffBits, SEEK_SET);
    std::fread(pixels.data(), 1, pixels.size(), file);
    std::fclose(file);

    std::vector<unsigned char> rgba(static_cast<size_t>(width) * height * 4);
    for (int y = 0; y < height; ++y) {
        const int srcRow = ih.biHeight > 0 ? height - 1 - y : y;
        const unsigned char* row = pixels.data() + static_cast<size_t>(srcRow) * stride;
        for (int x = 0; x < width; ++x) {
            const unsigned char* px = row + static_cast<size_t>(x) * bpp;
            unsigned char* out = rgba.data() + (static_cast<size_t>(y) * width + x) * 4;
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

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam)) return true;
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtx = BOOL(WINAPI*)(HANDLE);
        if (auto setCtx = reinterpret_cast<SetDpiCtx>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"))) {
            setCtx(reinterpret_cast<HANDLE>(-4));
        } else {
            SetProcessDPIAware();
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.lpszClassName = L"MenuPreview";
    RegisterClassExW(&wc);

    RECT rect{0, 0, kWidth, kHeight};
    AdjustWindowRectEx(&rect, WS_POPUP, FALSE, WS_EX_APPWINDOW);
    HWND window = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"Strata preview - cherry menu", WS_POPUP | WS_VISIBLE,
                                  80, 40, rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;

    HGLRC context = createContext(window);
    if (!context) {
        MessageBoxW(window, L"No OpenGL context.", L"Menu preview", MB_ICONERROR);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    vp::theme::applyStyle();
    vp::fonts().load();
    ImGui_ImplWin32_Init(window);
    ImGui_ImplOpenGL3_Init("#version 150");

    char exePath[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    const size_t slash = dir.find_last_of("\\/");
    dir = slash == std::string::npos ? "" : dir.substr(0, slash + 1);
    const GLuint backdrop = loadBmp(dir + "assets\\cherry.bmp");

    vp::client::loadConfig();
    vp::client::settings().menuVisible = true;
    registerDemoModules();
    {
        // Single player by default; VESPER_PREVIEW_LOCKED shows a non-allowlisted server.
        vp::client::ServerContext context;
        context.known = true;
        context.singlePlayer = GetEnvironmentVariableW(L"VESPER_PREVIEW_LOCKED", nullptr, 0) == 0;
        context.address = context.singlePlayer ? "" : "play.example.net";
        vp::client::ModuleManager::instance().setServerContext(context);
    }
    vp::client::ModuleManager::instance().find("ESP")->setKey('R');

    bool running = true;
    while (running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running) break;

        RECT client{};
        GetClientRect(window, &client);
        const int width = client.right;
        const int height = client.bottom;
        if (width <= 0 || height <= 0) continue;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        const ImVec2 display(static_cast<float>(width), static_cast<float>(height));

        // Stand-in for the desaturated world capture the overlay would use.
        ImDrawList* background = ImGui::GetBackgroundDrawList();
        if (backdrop) background->AddImage(static_cast<ImTextureID>(backdrop), ImVec2(0, 0), display, ImVec2(0, 0), ImVec2(1, 1));
        else background->AddRectFilled(ImVec2(0, 0), display, IM_COL32(18, 18, 19, 255));

        vp::client::menu::draw(0, display);

        ImGui::Render();
        glViewport(0, 0, width, height);
        glClearColor(0.07f, 0.07f, 0.07f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SwapBuffers(GetDC(window));
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
