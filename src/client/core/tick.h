#pragma once

#include <jni.h>
#include <jvmti.h>

namespace vp::mc {

// Places a JVMTI breakpoint on MinecraftClient.tick() so every module action is
// executed at the very start of a game tick, before the tick body runs. That is
// the same point the vanilla client sends its own packets from.
//
// A second breakpoint on Camera.update() is used by freecam: while freecam is
// active the update is short-circuited with ForceEarlyReturnVoid and the camera
// is positioned by us instead.
class TickHook {
public:
    using TickCallback = void (*)(JNIEnv* env);

    static TickHook& instance();

    bool install(TickCallback callback);
    void uninstall();

    bool active() const { return installed_; }
    bool cameraControlAvailable() const { return cameraBreakpoint_; }

    void setBlockCameraUpdate(bool block) { blockCameraUpdate_ = block; }
    bool blockCameraUpdate() const { return blockCameraUpdate_; }

    unsigned long long tickCount() const { return tickCount_; }
    float ticksPerSecond() const { return ticksPerSecond_; }

private:
    static void JNICALL onBreakpoint(jvmtiEnv* jvmti, JNIEnv* env, jthread thread, jmethodID method, jlong location);

    bool installed_ = false;
    bool cameraBreakpoint_ = false;
    volatile bool blockCameraUpdate_ = false;
    unsigned long long tickCount_ = 0;
    float ticksPerSecond_ = 0.0f;
};

} // namespace vp::mc

