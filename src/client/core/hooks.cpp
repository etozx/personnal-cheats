#include "client/modules/module.h"
#include "client/core/hooks.h"

#include <shlobj.h>

#include "MinHook.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/core/tick.h"
#include "client/features/features.h"
#include "client/ui/hud.h"
#include "client/ui/menu.h"
#include "shared/gl/backdrop.h"
#include "shared/gl/gl.h"
#include "shared/log.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

#include "profiler/profiler.h"
#include "profiler/profiler_ui.h"

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace vp::client {

using vp::mc::TickHook;
using vp::mc::game;
using vp::mc::java;

namespace {

Backdrop g_backdrop;
bool g_backdropReady = false;
bool g_imguiBackendReady = false;
DWORD g_lastFrameTick = 0;

struct WindowSearch {
    HWND window = nullptr;
};

BOOL CALLBACK findGameWindow(HWND window, LPARAM parameter) {
    auto* search = reinterpret_cast<WindowSearch*>(parameter);
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner != GetCurrentProcessId() || !IsWindowVisible(window)) {
        return TRUE;  // only the game's own window, never another app's
    }
    wchar_t className[128]{};
    wchar_t title[256]{};
    GetClassNameW(window, className, 128);
    GetWindowTextW(window, title, 256);
    const std::wstring classText(className);
    const std::wstring titleText(title);
    if (classText.find(L"GLFW") != std::wstring::npos || classText.find(L"LWJGL") != std::wstring::npos ||
        titleText.find(L"Minecraft") != std::wstring::npos) {
        search->window = window;
        return FALSE;
    }
    return TRUE;
}

} // namespace

Overlay& Overlay::instance() {
    static Overlay overlay;
    return overlay;
}

bool Overlay::install() {
    if (installed_) {
        return true;
    }

    if (MH_Initialize() != MH_OK) {
        lastError_ = "MinHook failed to initialise";
        vp::logf("[overlay] %s", lastError_.c_str());
        return false;
    }

    const HMODULE opengl = GetModuleHandleW(L"opengl32.dll");
    swapTarget_ = opengl ? reinterpret_cast<void*>(GetProcAddress(opengl, "wglSwapBuffers")) : nullptr;
    if (!swapTarget_) {
        lastError_ = "wglSwapBuffers not found";
        vp::logf("[overlay] %s", lastError_.c_str());
        return false;
    }

    if (MH_CreateHook(swapTarget_, reinterpret_cast<void*>(&Overlay::hookedSwapBuffers),
                      reinterpret_cast<void**>(&originalSwap_)) != MH_OK ||
        MH_EnableHook(swapTarget_) != MH_OK) {
        lastError_ = "could not hook wglSwapBuffers";
        vp::logf("[overlay] %s", lastError_.c_str());
        return false;
    }

    if (!attachWindow()) {
        lastError_ = "game window not found";
        vp::logf("[overlay] %s", lastError_.c_str());
        MH_DisableHook(swapTarget_);
        return false;
    }

    installed_ = true;
    vp::logf("[overlay] installed (window %p)", static_cast<void*>(window_));
    return true;
}

void Overlay::uninstall() {
    if (!installed_) {
        return;
    }
    detachWindow();
    if (swapTarget_) {
        MH_DisableHook(swapTarget_);
        MH_RemoveHook(swapTarget_);
        swapTarget_ = nullptr;
    }
    MH_Uninitialize();
    installed_ = false;
    vp::logf("[overlay] removed");
}

bool Overlay::attachWindow() {
    WindowSearch search;
    EnumWindows(&findGameWindow, reinterpret_cast<LPARAM>(&search));
    if (!search.window) {
        return false;
    }
    window_ = search.window;
    originalProc_ = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(window_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Overlay::hookedWindowProc)));
    return originalProc_ != nullptr;
}

void Overlay::detachWindow() {
    if (window_ && originalProc_) {
        SetWindowLongPtrW(window_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(originalProc_));
    }
    window_ = nullptr;
    originalProc_ = nullptr;
}

// Poll config.ini for external edits once per second. Lets the injector
// (which writes to the same file) toggle modules and tweak settings live,
// so Intel iGPU users who have the in-game overlay disabled still have a
// way to drive the client.
void Overlay::pollConfigReload() {
    static DWORD lastCheck = 0;
    static FILETIME lastWrite{};
    const DWORD now = GetTickCount();
    if (lastCheck != 0 && now - lastCheck < 1000) return;
    lastCheck = now;

    char buffer[MAX_PATH]{};
    if (FAILED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buffer))) return;
    const std::string path = std::string(buffer) + "\\Vesper\\config.ini";
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data)) return;
    const FILETIME current = data.ftLastWriteTime;
    if (lastWrite.dwHighDateTime == 0 && lastWrite.dwLowDateTime == 0) {
        lastWrite = current;
        return;
    }
    if (CompareFileTime(&lastWrite, &current) == 0) return;
    lastWrite = current;
    // The in-game menu may hold open handles the save path doesn't; we only
    // reload here, we never overwrite from this thread.
    loadConfig();
    vp::logf("[config] external edit reloaded");
}

BOOL WINAPI Overlay::hookedSwapBuffers(HDC deviceContext) {
    Overlay& overlay = Overlay::instance();
    overlay.pollConfigReload();

    // First-frame GPU vendor check: ig9icd64 (Intel UHD on mobile Kaby Lake
    // and earlier) fault-crashes inside wglSwapBuffers the moment this
    // overlay issues its first draw against Minecraft 1.21.11's blaze3d
    // pipeline. Detect that family here and force overlay.draw off so the
    // client stays loaded (modules keep ticking) without the driver dying.
    // The check only runs once, the first time a real GL context is current.
    static bool vendorChecked = false;
    if (!vendorChecked) {
        vendorChecked = true;
        const GLubyte* rendererRaw = glGetString(GL_RENDERER);
        const GLubyte* vendorRaw = glGetString(GL_VENDOR);
        const std::string renderer = rendererRaw ? reinterpret_cast<const char*>(rendererRaw) : "";
        const std::string vendor = vendorRaw ? reinterpret_cast<const char*>(vendorRaw) : "";
        vp::logf("[overlay] gpu: %s / %s", vendor.c_str(), renderer.c_str());
        // Known-fragile families: Intel integrated through UHD 630, which all
        // ship ig9icd64/ig7icd64/igxelpicd. Arc and Xe (Intel discrete / Tiger
        // Lake+) use a different driver (igc64) and work fine.
        const std::string lowerRenderer = [&] {
            std::string s = renderer;
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }();
        const bool intelFragile =
            lowerRenderer.find("intel") != std::string::npos &&
            (lowerRenderer.find("hd graphics") != std::string::npos || lowerRenderer.find("uhd graphics") != std::string::npos);
        if (intelFragile && settings().overlayDraw) {
            settings().overlayDraw = false;
            vp::logf("[overlay] Intel integrated GPU detected - overlay disabled to prevent driver crashes."
                     " Modules still tick. Set overlay.draw=1 in config.ini to force it on.");
        }
    }

    if (settings().overlayDraw) overlay.renderFrame();
    return overlay.originalSwap_ ? overlay.originalSwap_(deviceContext) : TRUE;
}

LRESULT CALLBACK Overlay::hookedWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Overlay& overlay = Overlay::instance();

    if (message == WM_KEYDOWN && wParam == VK_PRIOR) {  // Page Up opens the menu
        overlay.toggleMenu();
        return 0;
    }

    if (message == WM_KEYDOWN && wParam == VK_F9 && (lParam & (1 << 30)) == 0) {
        Settings& s = settings();
        s.profilerVisible = !s.profilerVisible;
        saveConfig();
        return 0;
    }

    // Module keybinds. With the menu open a key may be captured as a new bind;
    // with it closed presses are queued and toggle at the next tick start.
    // The game still receives the key in that case.
    const bool profilerVisible = settings().profilerVisible && game().snapshot().inWorld;
    if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
        ModuleManager& modules = ModuleManager::instance();
        if (overlay.menuVisible_) {
            if (modules.captureKey(static_cast<int>(wParam))) {
                return 0;
            }
        } else if (!profilerVisible && (lParam & (1 << 30)) == 0) {  // ignore auto-repeat
            modules.queueKey(static_cast<int>(wParam));
        }
    }

    if (overlay.menuVisible_ || profilerVisible) {
        ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam);
        switch (message) {
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MOUSEWHEEL:
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
        case WM_CHAR:
            // The game must not see input while the menu owns the screen.
            return 0;
        default:
            break;
        }
    }

    if (!overlay.originalProc_) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    return CallWindowProcW(overlay.originalProc_, window, message, wParam, lParam);
}

void Overlay::toggleMenu() {
    menuVisible_ = !menuVisible_;
    settings().menuVisible = menuVisible_;
    if (!menuVisible_) {
        saveConfig();
    }
    vp::logf("[overlay] menu %s", menuVisible_ ? "opened" : "closed");
}

void Overlay::setMenuVisible(bool visible) {
    menuVisible_ = visible;
    settings().menuVisible = visible;
}

bool Overlay::initializeGraphics() {
    if (imguiReady_) {
        return true;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.MouseDrawCursor = true;

    theme::applyStyle();
    fonts().load();

    if (!ImGui_ImplWin32_Init(window_)) {
        lastError_ = "ImGui Win32 backend failed";
        return false;
    }
    if (!ImGui_ImplOpenGL3_Init("#version 150")) {
        lastError_ = "ImGui OpenGL backend failed";
        return false;
    }

    g_imguiBackendReady = true;
    g_backdropReady = gl::available() && g_backdrop.init();
    features::initializeGraphics();

    imguiReady_ = true;
    vp::logf("[overlay] ImGui ready (backdrop %s)", g_backdropReady ? "on" : "off");
    return true;
}

void Overlay::renderFrame() {
    if (!window_) {
        return;
    }

    vp::profiler::FrameScope frameScope;
    JNIEnv* env = java().threadEnv(false);
    if (env) {
        game().onRenderFrame(env);
    }
    if (env && !TickHook::instance().active()) {
        features::onRenderFallback(env);
    }

    // Minecraft 1.21.11 on this machine's Intel driver (ig9icd64) faults inside
    // wglSwapBuffers within about half a minute of the overlay issuing GL work on
    // the title screen. Drawing therefore starts only once a world is loaded,
    // which is also the only place any of it is useful.
    if (!game().snapshot().inWorld) {
        return;
    }

    // The guard and the bind below call extension functions, so they must be
    // loaded first: calling the still-null glBindFramebuffer here on the first
    // in-world frame crashed the game (EXCEPTION_ACCESS_VIOLATION at pc=0).
    if (!gl::init()) {
        return;
    }

    // Everything below may touch GL (including the one-time font upload in
    // initializeGraphics), so the guard has to exist before any of it.
    gl::StateGuard guard;
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);  // the window's back buffer

    if (!imguiReady_ && !initializeGraphics()) {
        return;
    }

    RECT client{};
    GetClientRect(window_, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return;
    }

    float deltaTime = ImGui::GetIO().DeltaTime;
    const DWORD now = GetTickCount();
    if (g_lastFrameTick != 0 && now > g_lastFrameTick) {
        deltaTime = static_cast<float>(now - g_lastFrameTick) / 1000.0f;
    }
    g_lastFrameTick = now;
    ImGui::GetIO().DeltaTime = deltaTime > 0.0f ? deltaTime : 1.0f / 120.0f;

    // Screen-space frosted glass for the menu, captured before anything is drawn.
    // Only the classic menu uses it; the click GUI just dims the screen.
    if (menuVisible_ && g_backdropReady && settings().classicMenu) {
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
        if (g_backdrop.capture(width, height)) {
            g_backdrop.process();
        }
    }

    // Only draw ImGui's cursor while the menu is open; during play it would sit
    // in the middle of the screen next to the crosshair.
    // The game's cursor is released while the menu is open (features::onFrame),
    // so the normal Windows pointer is used and ImGui does not draw a second one.
    ImGui::GetIO().MouseDrawCursor = false;

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    const ImVec2 display(static_cast<float>(width), static_cast<float>(height));

    features::onFrame(env, deltaTime, width, height);

    ImDrawList* background = ImGui::GetBackgroundDrawList();
    features::drawOverlay(background, display);
    hud::draw(background, display);
    features::drawFinderPanel(display);

    if (menuVisible_) {
        if (menu::draw(g_backdropReady ? g_backdrop.texture() : 0, display)) {
            menuVisible_ = false;
            settings().menuVisible = false;
            saveConfig();
        }
    }

    if (settings().profilerVisible) {
        bool visible = settings().profilerVisible;
        vp::profiler::ui::drawPanel(&visible);
        if (visible != settings().profilerVisible) {
            settings().profilerVisible = visible;
            saveConfig();
        }
    }

    ImGui::Render();
    glViewport(0, 0, width, height);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    // Flush pending commands before the StateGuard destructor restores the
    // game's bindings. Intel's ig9icd64 was crashing inside wglSwapBuffers when
    // the driver tried to present with our commands still queued against our
    // state - finishing first makes the restore see a quiescent pipeline.
    glFinish();
}

} // namespace vp::client

