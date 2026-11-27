#include "client/features/aimassist.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"
#include "client/features/rotations.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <windows.h>

namespace vp::features {
namespace {

using namespace vp::mc;

struct Ids {
    jfieldID player = nullptr;
    jfieldID world = nullptr;
    jmethodID getPlayers = nullptr;
    jmethodID listSize = nullptr;
    jmethodID listGet = nullptr;
    jmethodID getX = nullptr;
    jmethodID getY = nullptr;
    jmethodID getZ = nullptr;
    jmethodID isAlive = nullptr;
    jmethodID getYaw = nullptr;
    jmethodID getPitch = nullptr;
    bool ok = false;
};
Ids g;

float wrapDegrees(float value) {
    while (value > 180.0f) value -= 360.0f;
    while (value < -180.0f) value += 360.0f;
    return value;
}

} // namespace

AimAssist::AimAssist()
    : Module("AimAssist", "Eases your view onto the nearest target in a cone", client::Category::Combat,
             &client::settings().aimAssistEnabled) {}

bool AimAssist::resolveIds(JNIEnv* env) {
    if (g.ok) return true;
    JavaVm& j = java();
    const Game::Ids& ids = game().ids();
    if (!ids.mcClass) return false;
    g.player = j.field(ids.mcClass, kFieldPlayer);
    g.world = j.field(ids.mcClass, kFieldWorld);
    jclass world = j.findClass(kWorld);
    g.getPlayers = world ? j.method(world, kGetPlayers) : nullptr;
    jclass list = j.findClass(kJavaList);
    g.listSize = list ? j.method(list, kListSize) : nullptr;
    g.listGet = list ? j.method(list, kListGet) : nullptr;
    jclass entity = j.findClass(kEntity);
    g.getX = entity ? j.method(entity, kGetX) : nullptr;
    g.getY = entity ? j.method(entity, kGetY) : nullptr;
    g.getZ = entity ? j.method(entity, kGetZ) : nullptr;
    g.isAlive = entity ? j.method(entity, kIsAlive) : nullptr;
    g.getYaw = entity ? j.method(entity, kGetYaw) : nullptr;
    g.getPitch = entity ? j.method(entity, kGetPitch) : nullptr;
    g.ok = g.player && g.world && g.getPlayers && g.listSize && g.listGet && g.getX && g.getY && g.getZ &&
           g.isAlive && g.getYaw && g.getPitch;
    if (!g.ok) status_ = "game classes not found";
    return g.ok;
}

void AimAssist::onEnable(JNIEnv*) {
    locks_ = 0;
}

void AimAssist::onDisable(JNIEnv* env) {
    rotations::reset(env);
    status_.clear();
}
bool AimAssist::pickTarget(JNIEnv* env, jobject world, jobject player, jobject& out, double& outDistance) {
    const client::Settings& s = client::settings();
    const double range = std::clamp(s.aimAssistRange, 1.0f, 8.0f);
    const float halfFov = std::clamp(s.aimAssistFov, 10.0f, 180.0f) * 0.5f;
    const float currentYaw = env->CallFloatMethod(player, g.getYaw);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }

    VP_JNI_PUSH(env, 512);
    jobject list = env->CallObjectMethod(world, g.getPlayers);
    const jint count = list && !env->ExceptionCheck() ? env->CallIntMethod(list, g.listSize) : 0;
    if (env->ExceptionCheck()) env->ExceptionClear();

    const PlayerInfo& self = game().snapshot().self;
    double best = range + 1.0;
    jobject chosen = nullptr;
    for (jint i = 0; i < count && i < 256; ++i) {
        jobject entity = env->CallObjectMethod(list, g.listGet, i);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            break;
        }
        if (!entity || env->IsSameObject(entity, player)) { if (entity) env->DeleteLocalRef(entity); continue; }
        if (env->CallBooleanMethod(entity, g.isAlive) != JNI_TRUE) { if (entity) env->DeleteLocalRef(entity);
            if (env->ExceptionCheck()) env->ExceptionClear();
            continue;
        }
        const double dx = env->CallDoubleMethod(entity, g.getX) - self.x;
        const double dy = env->CallDoubleMethod(entity, g.getY) - self.y;
        const double dz = env->CallDoubleMethod(entity, g.getZ) - self.z;
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            continue;
        }
        if (distance > range) { env->DeleteLocalRef(entity); continue; }

        const float targetYaw =
            static_cast<float>(std::atan2(dz, dx) * 180.0 / 3.14159265358979) - 90.0f;
        if (std::fabs(wrapDegrees(targetYaw - currentYaw)) > halfFov) { env->DeleteLocalRef(entity); continue; }

        if (distance < best) {
            best = distance;
            chosen = entity;
        }
    }
    VP_JNI_POP(env, nullptr);
    if (!chosen) return false;
    out = env->NewGlobalRef(chosen);
    outDistance = best;
    return true;
}

void AimAssist::aimAt(JNIEnv* env, jobject player, jobject target, double distance) {
    (void)distance;
    const client::Settings& s = client::settings();
    const PlayerInfo& self = game().snapshot().self;

    const double tx = env->CallDoubleMethod(target, g.getX);
    const double ty = env->CallDoubleMethod(target, g.getY);
    const double tz = env->CallDoubleMethod(target, g.getZ);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }

    const double ddx = tx - self.x;
    const double ddy = (ty + 1.5) - (self.y + 1.62);
    const double ddz = tz - self.z;
    const double flat = std::sqrt(ddx * ddx + ddz * ddz);

    const float wantedYaw = static_cast<float>(std::atan2(ddz, ddx) * 180.0 / 3.14159265358979) - 90.0f;
    const float wantedPitch = static_cast<float>(-std::atan2(ddy, flat) * 180.0 / 3.14159265358979);

    const float currentYaw = env->CallFloatMethod(player, g.getYaw);
    const float currentPitch = env->CallFloatMethod(player, g.getPitch);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }

    const float smooth = s.aimAssistHold ? std::clamp(s.aimAssistLockSmooth, 0.05f, 1.0f)
                              : std::clamp(s.aimAssistSmooth, 0.02f, 1.0f);
    const float pitchScale = std::clamp(s.aimAssistPitchScale, 0.05f, 1.0f);

    const float yaw = currentYaw + wrapDegrees(wantedYaw - currentYaw) * smooth;
    const float pitch = currentPitch + (wantedPitch - currentPitch) * smooth * pitchScale;
    rotations::look(env, yaw, pitch);
}

void AimAssist::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    const client::Settings& cs = client::settings();
    if (cs.aimAssistHold && cs.aimAssistKey != 0 && (GetAsyncKeyState(cs.aimAssistKey) & 0x8000) == 0) {
        rotations::reset(env);
        return;
    }
    jobject mc = game().mcObject();
    if (!mc) return;
    jobject player = env->GetObjectField(mc, g.player);
    jobject world = env->GetObjectField(mc, g.world);
    if (env->ExceptionCheck() || !player || !world) {
        env->ExceptionClear();
        if (player) env->DeleteLocalRef(player);
        if (world) env->DeleteLocalRef(world);
        return;
    }

    rotations::begin(env, player);

    jobject target = nullptr;
    double distance = 0.0;
    if (pickTarget(env, world, player, target, distance)) {
        aimAt(env, player, target, distance);
        if (target) env->DeleteGlobalRef(target);
        ++locks_;
    } else {
        rotations::reset(env);
    }

    env->DeleteLocalRef(world);
    env->DeleteLocalRef(player);
}

void AimAssist::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::SliderFloat("##a arange", &s.aimAssistRange, 1.0f, 8.0f, "range %.1f");
    ImGui::SliderFloat("##aafov", &s.aimAssistFov, 10.0f, 180.0f, "fov %.0f deg");
    ImGui::SliderFloat("##aasmooth", &s.aimAssistSmooth, 0.02f, 1.0f, "smooth %.2f");
    ImGui::SliderFloat("##aapitch", &s.aimAssistPitchScale, 0.05f, 1.0f, "pitch %.2f");
    ImGui::SliderFloat("##aalock", &s.aimAssistLockSmooth, 0.05f, 1.0f, "lock %.2f");
    static bool capturing = false;
    static const char* kNames[] = {nullptr, "LMB", "RMB", nullptr, "MMB", nullptr, nullptr, nullptr,
                                   nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "Shift"};
    const char* name = (s.aimAssistKey >= 0 && s.aimAssistKey < 17) ? kNames[s.aimAssistKey] : nullptr;
    char label[48];
    if (s.aimAssistKey == 0) snprintf(label, sizeof(label), "key: always");
    else if (name) snprintf(label, sizeof(label), "key: %s", name);
    else snprintf(label, sizeof(label), "key: vk 0x%02X", s.aimAssistKey);
    if (ImGui::Button(capturing ? "press a key..." : label, ImVec2(-1.0f, 0.0f))) capturing = true;
    if (capturing) {
        for (int vk = 1; vk < 256; ++vk) {
            if (vk == VK_ESCAPE) continue;
            if (GetAsyncKeyState(vk) & 0x8000) { s.aimAssistKey = vk; capturing = false; break; }
        }
    }
    ImGui::PopItemWidth();
    ImGui::Separator();
    ImGui::TextDisabled("%d locked", locks_);
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
}

} // namespace vp::features
