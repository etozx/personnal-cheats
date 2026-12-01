#pragma once

#include <windows.h>

#include <string>

namespace vp::client {

// Installs the MinHook swap-chain hook (wglSwapBuffers, with a gdi32!SwapBuffers
// fallback) plus a WndProc subclass, owns the ImGui context and renders the
// overlay every frame.
class Overlay {
public:
    static Overlay& instance();

    bool install();
    void uninstall();

    void setMenuVisible(bool visible);
    bool menuVisible() const { return menuVisible_; }
    void toggleMenu();

    bool initialized() const { return initialized_; }
    const std::string& lastError() const { return lastError_; }

private:
    static BOOL WINAPI hookedSwapBuffers(HDC deviceContext);
    static LRESULT CALLBACK hookedWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    bool initializeGraphics();
    void renderFrame();
    bool attachWindow();
    void detachWindow();
    void pollConfigReload();

    bool installed_ = false;
    bool initialized_ = false;
    bool menuVisible_ = false;
    bool imguiReady_ = false;
    HWND window_ = nullptr;
    WNDPROC originalProc_ = nullptr;
    void* swapTarget_ = nullptr;
    BOOL(WINAPI* originalSwap_)(HDC) = nullptr;
    std::string lastError_;
    bool leftMouseDown_ = false;
};

} // namespace vp::client

