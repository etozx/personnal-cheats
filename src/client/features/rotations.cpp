#include "client/features/rotations.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"

#include <cmath>

namespace vp::features::rotations {
namespace {

using namespace vp::mc;

struct Ids {
    jmethodID getYaw = nullptr;
    jmethodID setYaw = nullptr;
    jmethodID getPitch = nullptr;
    jmethodID setPitch = nullptr;
    bool ok = false;
};
Ids g;

jobject held = nullptr;
float originalYaw = 0.0f;
float originalPitch = 0.0f;
bool dirty = false;

bool resolve() {
    if (g.ok) return true;
    JavaVm& j = java();
    jclass entity = j.findClass(kEntity);
    if (!entity) return false;
    g.getYaw = j.method(entity, kGetYaw);
    g.setYaw = j.method(entity, kSetYaw);
    g.getPitch = j.method(entity, kGetPitch);
    g.setPitch = j.method(entity, kSetPitch);
    g.ok = g.getYaw && g.setYaw && g.getPitch && g.setPitch;
    return g.ok;
}

float wrapYaw(float yaw) {
    while (yaw > 180.0f) yaw -= 360.0f;
    while (yaw < -180.0f) yaw += 360.0f;
    return yaw;
}

float snap(float value, float step) {
    if (step <= 0.0f) return value;
    return std::round(value / step) * step;
}

void write(JNIEnv* env, float yaw, float pitch) {
    if (!env || !held || !g.ok) return;
    const client::Settings& s = client::settings();
    float targetYaw = yaw;
    float targetPitch = pitch;
    if (s.smoothCam) {
        float f = s.smoothCamAmount;
        if (f < 0.05f) f = 0.05f;
        if (f > 1.0f) f = 1.0f;
        const float curYaw = env->CallFloatMethod(held, g.getYaw);
        const float curPitch = env->CallFloatMethod(held, g.getPitch);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else {
            targetYaw = curYaw + wrapYaw(yaw - curYaw) * f;
            targetPitch = curPitch + (pitch - curPitch) * f;
        }
    }
    const float step = s.rotationStep;
    env->CallVoidMethod(held, g.setYaw, static_cast<jfloat>(wrapYaw(snap(targetYaw, step))));
    env->CallVoidMethod(held, g.setPitch, static_cast<jfloat>(snap(targetPitch, step)));
}

} // namespace

void begin(JNIEnv* env, jobject player) {
    if (dirty && held && env && resolve()) {
        env->CallVoidMethod(held, g.setYaw, static_cast<jfloat>(originalYaw));
        env->CallVoidMethod(held, g.setPitch, static_cast<jfloat>(originalPitch));
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (held && env) env->DeleteGlobalRef(held);
    held = player && env ? env->NewGlobalRef(player) : nullptr;
    dirty = false;
}

void look(JNIEnv* env, float yaw, float pitch) {
    if (!env || !held || !resolve()) return;
    if (!dirty) {
        originalYaw = env->CallFloatMethod(held, g.getYaw);
        originalPitch = env->CallFloatMethod(held, g.getPitch);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return;
        }
        dirty = true;
    }
    write(env, yaw, pitch);
}

void reset(JNIEnv* env) {
    if (dirty) {
        if (env && held && resolve()) {
            env->CallVoidMethod(held, g.setYaw, static_cast<jfloat>(originalYaw));
            env->CallVoidMethod(held, g.setPitch, static_cast<jfloat>(originalPitch));
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        dirty = false;
    }
    if (held && env) env->DeleteGlobalRef(held);
    held = nullptr;
}

bool active() { return dirty; }

} // namespace vp::features::rotations
