#include "client/features/rotations.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"

#include <algorithm>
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
// The angle actually on the player. Persists across ticks on purpose.
float appliedYaw = 0.0f;
float appliedPitch = 0.0f;
float desiredYaw = 0.0f;
float desiredPitch = 0.0f;
bool primed = false;
bool looked = false;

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

void apply(JNIEnv* env) {
    const client::Settings& s = client::settings();
    float factor = 1.0f;
    if (s.rotationSmooth) factor = std::clamp(s.rotationSmoothAmount, 0.05f, 1.0f);
    if (!primed) {
        appliedYaw = originalYaw;
        appliedPitch = originalPitch;
        primed = true;
    }
    appliedYaw = wrapYaw(appliedYaw + wrapYaw(desiredYaw - appliedYaw) * factor);
    appliedPitch = std::clamp(appliedPitch + (desiredPitch - appliedPitch) * factor, -89.9f, 89.9f);
    const float step = s.rotationStep;
    env->CallVoidMethod(held, g.setYaw, static_cast<jfloat>(wrapYaw(snap(appliedYaw, step))));
    env->CallVoidMethod(held, g.setPitch, static_cast<jfloat>(snap(appliedPitch, step)));
    if (env->ExceptionCheck()) env->ExceptionClear();
}

} // namespace

void begin(JNIEnv* env) {
    if (held && env) env->DeleteGlobalRef(held);
    held = nullptr;
    looked = false;
    if (!env || !game().available() || !resolve()) return;
    jobject player = game().currentPlayer(env);
    if (!player) return;
    held = env->NewGlobalRef(player);
    env->DeleteLocalRef(player);
    if (!held) return;
    originalYaw = env->CallFloatMethod(held, g.getYaw);
    originalPitch = env->CallFloatMethod(held, g.getPitch);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        primed = false;
        return;
    }
    desiredYaw = originalYaw;
    desiredPitch = originalPitch;
    if (!primed) {
        appliedYaw = originalYaw;
        appliedPitch = originalPitch;
    }
}

void look(JNIEnv* env, float yaw, float pitch) {
    if (!env || !held || !g.ok) return;
    desiredYaw = wrapYaw(yaw);
    desiredPitch = std::clamp(pitch, -89.9f, 89.9f);
    looked = true;
    apply(env);
}

void end(JNIEnv* env, bool restore) {
    if (env && held && looked && restore && g.ok) {
        env->CallVoidMethod(held, g.setYaw, static_cast<jfloat>(originalYaw));
        env->CallVoidMethod(held, g.setPitch, static_cast<jfloat>(originalPitch));
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (!looked) primed = false;
    if (held && env) env->DeleteGlobalRef(held);
    held = nullptr;
    looked = false;
}

void reset(JNIEnv* env) {
    if (env && held && g.ok) {
        env->CallVoidMethod(held, g.setYaw, static_cast<jfloat>(originalYaw));
        env->CallVoidMethod(held, g.setPitch, static_cast<jfloat>(originalPitch));
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (held && env) env->DeleteGlobalRef(held);
    held = nullptr;
    looked = false;
    primed = false;
}

bool active() { return looked; }

} // namespace vp::features::rotations