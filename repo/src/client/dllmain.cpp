#include <windows.h>

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/hooks.h"
#include "client/core/jvm.h"
#include "client/core/tick.h"
#include "client/features/features.h"
#include "shared/log.h"
#include "profiler/profiler.h"

namespace {

BOOL CALLBACK findOwnGameWindow(HWND window, LPARAM found) {
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner != GetCurrentProcessId() || !IsWindowVisible(window)) {
        return TRUE;
    }
    wchar_t cls[64]{};
    wchar_t title[128]{};
    GetClassNameW(window, cls, 64);
    GetWindowTextW(window, title, 128);
    if (wcsstr(cls, L"GLFW") || wcsstr(title, L"Minecraft")) {
        *reinterpret_cast<bool*>(found) = true;
        return FALSE;
    }
    return TRUE;
}

bool gameWindowUp() {
    bool found = false;
    EnumWindows(&findOwnGameWindow, reinterpret_cast<LPARAM>(&found));
    return found;
}

DWORD WINAPI bootstrap(LPVOID moduleHandle) {
    const HMODULE self = static_cast<HMODULE>(moduleHandle);

    vp::logOpen("client");
    vp::profiler::initialize();
    vp::logf("[client] injected into pid %lu", GetCurrentProcessId());

    // Attaching, adding JVMTI capabilities and scanning classes while the game
    // is still bootstrapping slowed start-up to minutes, so whoever injected us,
    // wait until the game window exists first.
    if (!gameWindowUp()) {
        vp::logf("[client] game window not up yet - waiting before attaching");
        for (int i = 0; i < 1200 && !gameWindowUp(); ++i) {  // up to 5 minutes
            Sleep(250);
        }
        Sleep(2000);
    }

    bool attached = false;
    for (int attempt = 0; attempt < 40 && !attached; ++attempt) {
        attached = vp::mc::java().attach("Vesper");
        if (!attached) {
            Sleep(250);
        }
    }
    if (!attached) {
        vp::logf("[client] could not attach to the JVM, aborting");
        FreeLibraryAndExitThread(self, 1);
        return 1;
    }

    vp::client::loadConfig();

    // Minecraft maps its classes lazily; retry until the client class exists.
    bool resolved = false;
    for (int attempt = 0; attempt < 240 && !resolved; ++attempt) {
        resolved = vp::mc::game().resolve();
        if (!resolved) {
            Sleep(250);
        }
    }
    if (!resolved) {
        vp::logf("[client] game classes unavailable, overlay will idle");
    }

    if (!vp::mc::TickHook::instance().install(&vp::features::onTick)) {
        vp::logf("[client] tick hook unavailable - modules fall back to the render thread");
    }

    if (!vp::client::Overlay::instance().install()) {
        vp::logf("[client] overlay failed: %s", vp::client::Overlay::instance().lastError().c_str());
    } else {
        vp::client::Overlay::instance().setMenuVisible(vp::client::settings().menuVisible);
        vp::logf("[client] ready - press PAGE DOWN for the menu, DELETE to unload");
    }

    while ((GetAsyncKeyState(VK_DELETE) & 0x8000) == 0) {
        Sleep(40);
    }

    vp::logf("[client] unloading");
    vp::client::saveConfig();
    vp::mc::TickHook::instance().uninstall();
    vp::client::Overlay::instance().uninstall();
    vp::mc::java().detach();
    vp::profiler::shutdown();
    vp::logClose();

    FreeLibraryAndExitThread(self, 0);
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        HANDLE thread = CreateThread(nullptr, 0, &bootstrap, module, 0, nullptr);
        if (thread) {
            CloseHandle(thread);
        }
    }
    return TRUE;
}

