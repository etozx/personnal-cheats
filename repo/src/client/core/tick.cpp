#include "client/core/tick.h"

#include "client/core/game.h"
#include "client/core/jvm.h"
#include "profiler/profiler.h"
#include "shared/log.h"

#include <windows.h>

#include <cmath>

namespace vp::mc {
namespace {

jmethodID g_tickMethod = nullptr;
jmethodID g_cameraUpdateMethod = nullptr;
TickHook::TickCallback g_callback = nullptr;
LARGE_INTEGER g_frequency{};
LARGE_INTEGER g_lastSample{};
unsigned long long g_lastCount = 0;

} // namespace

TickHook& TickHook::instance() {
    static TickHook hook;
    return hook;
}

void JNICALL TickHook::onBreakpoint(jvmtiEnv* jvmti, JNIEnv* env, jthread thread, jmethodID method,
                                    jlong location) {
    (void)location;
    TickHook& self = TickHook::instance();

    if (method == g_tickMethod) {
        ++self.tickCount_;

        if (g_frequency.QuadPart == 0) {
            QueryPerformanceFrequency(&g_frequency);
            QueryPerformanceCounter(&g_lastSample);
        }
        if (self.tickCount_ % 20 == 0) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            const double elapsed = static_cast<double>(now.QuadPart - g_lastSample.QuadPart) / g_frequency.QuadPart;
            if (elapsed > 0.75) {
                self.ticksPerSecond_ = static_cast<float>((self.tickCount_ - g_lastCount) / elapsed);
                g_lastSample = now;
                g_lastCount = self.tickCount_;
            }
        }

        if (g_callback) {
            vp::profiler::TickScope tickScope;
            g_callback(env);
        }
        return;
    }

    if (method == g_cameraUpdateMethod && self.blockCameraUpdate_) {
        // Keep the game's own camera maths from overwriting the freecam pose.
        jvmti->ForceEarlyReturnVoid(thread);
    }
}

bool TickHook::install(TickCallback callback) {
    if (installed_) {
        g_callback = callback;
        return true;
    }

    JavaVm& j = java();
    if (!j.jvmti()) {
        vp::logf("[tick] no JVMTI, tick actions disabled");
        return false;
    }

    jvmtiCapabilities capabilities{};
    j.jvmti()->GetCapabilities(&capabilities);
    if (!capabilities.can_generate_breakpoint_events) {
        vp::logf("[tick] breakpoint capability not available");
        return false;
    }

    jclass minecraft = j.findClass(kMinecraft);
    g_tickMethod = j.method(minecraft, kMinecraftTick);
    if (!g_tickMethod) {
        vp::logf("[tick] MinecraftClient.tick not resolved");
        return false;
    }

    jvmtiEventCallbacks callbacks{};
    callbacks.Breakpoint = &TickHook::onBreakpoint;
    if (j.jvmti()->SetEventCallbacks(&callbacks, sizeof(callbacks)) != JVMTI_ERROR_NONE) {
        vp::logf("[tick] SetEventCallbacks failed");
        return false;
    }
    if (j.jvmti()->SetEventNotificationMode(JVMTI_ENABLE, JVMTI_EVENT_BREAKPOINT, nullptr) != JVMTI_ERROR_NONE) {
        vp::logf("[tick] could not enable breakpoint events");
        return false;
    }

    const jvmtiError tickError = j.jvmti()->SetBreakpoint(g_tickMethod, 0);
    if (tickError != JVMTI_ERROR_NONE) {
        vp::logf("[tick] SetBreakpoint(tick) failed (%d)", static_cast<int>(tickError));
        return false;
    }

    jclass cameraClass = j.findClass(kCamera);
    g_cameraUpdateMethod = j.method(cameraClass, kCameraUpdate);
    if (g_cameraUpdateMethod && capabilities.can_force_early_return) {
        const jvmtiError cameraError = j.jvmti()->SetBreakpoint(g_cameraUpdateMethod, 0);
        cameraBreakpoint_ = cameraError == JVMTI_ERROR_NONE;
        vp::logf("[tick] camera breakpoint %s", cameraBreakpoint_ ? "installed" : "rejected");
    } else {
        vp::logf("[tick] freecam camera override unavailable");
    }

    g_callback = callback;
    installed_ = true;
    vp::logf("[tick] breakpoint hook active - actions run at tick start");
    return true;
}

void TickHook::uninstall() {
    JavaVm& j = java();
    if (!installed_ || !j.jvmti()) {
        return;
    }
    if (g_tickMethod) {
        j.jvmti()->ClearBreakpoint(g_tickMethod, 0);
    }
    if (g_cameraUpdateMethod && cameraBreakpoint_) {
        j.jvmti()->ClearBreakpoint(g_cameraUpdateMethod, 0);
    }
    j.jvmti()->SetEventNotificationMode(JVMTI_DISABLE, JVMTI_EVENT_BREAKPOINT, nullptr);
    g_callback = nullptr;
    installed_ = false;
    cameraBreakpoint_ = false;
    vp::logf("[tick] breakpoints cleared");
}

} // namespace vp::mc

