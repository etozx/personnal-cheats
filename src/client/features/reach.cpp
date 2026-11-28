#include "client/features/reach.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"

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
    jmethodID getYaw = nullptr;
    jmethodID isAlive = nullptr;
    jmethodID attackEntity = nullptr;
    jmethodID cooldown = nullptr;
    bool ok = false;
};
Ids g;

float wrap(float v) {
    while (v > 180.0f) v -= 360.0f;
    while (v < -180.0f) v += 360.0f;
    return v;
}

} // namespace

Reach::Reach()
    : Module("Reach", "Attacks past the client's 3.0 reach gate", client::Category::Combat,
             &client::settings().reachEnabled) {}

bool Reach::resolveIds(JNIEnv* env) {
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
    g.getYaw = entity ? j.method(entity, kGetYaw) : nullptr;
    g.isAlive = entity ? j.method(entity, kIsAlive) : nullptr;
    jclass living = j.findClass(kLivingEntity);
    g.attackEntity = living ? j.method(living, kEntityAttack) : nullptr;
    g.cooldown = living ? j.method(living, kAttackCooldown) : nullptr;
    g.ok = g.player && g.world && g.getPlayers && g.listSize && g.listGet && g.getX && g.getY && g.getZ &&
           g.getYaw && g.isAlive && g.attackEntity && g.cooldown;
    if (!g.ok) status_ = "game classes not found";
    return g.ok;
}

double Reach::nearest(JNIEnv* env, jobject world, jobject player, double range, double minRange, float fov,
                      jobject& out) {
    VP_JNI_PUSH(env, 512);
    jobject list = env->CallObjectMethod(world, g.getPlayers);
    const jint count = list && !env->ExceptionCheck() ? env->CallIntMethod(list, g.listSize) : 0;
    if (env->ExceptionCheck()) env->ExceptionClear();

    const PlayerInfo& self = game().snapshot().self;
    const float yaw = env->CallFloatMethod(player, g.getYaw);
    const float half = fov * 0.5f;
    double best = -1.0;
    for (jint i = 0; i < count && i < 256; ++i) {
        jobject entity = env->CallObjectMethod(list, g.listGet, i);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (!entity) continue;
        if (env->IsSameObject(entity, player)) { env->DeleteLocalRef(entity); continue; }
        if (env->CallBooleanMethod(entity, g.isAlive) != JNI_TRUE) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(entity);
            continue;
        }
        const double dx = env->CallDoubleMethod(entity, g.getX) - self.x;
        const double dy = env->CallDoubleMethod(entity, g.getY) - self.y;
        const double dz = env->CallDoubleMethod(entity, g.getZ) - self.z;
        if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(entity); continue; }
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance > range || distance < minRange) { env->DeleteLocalRef(entity); continue; }
        if (half < 179.0f) {
            const float bearing = static_cast<float>(std::atan2(dz, dx) * 180.0 / 3.14159265358979) - 90.0f;
            if (std::fabs(wrap(bearing - yaw)) > half) { env->DeleteLocalRef(entity); continue; }
        }
        if (best < 0.0 || distance < best) {
            best = distance;
            if (out) env->DeleteGlobalRef(out);
            out = env->NewGlobalRef(entity);
        }
        env->DeleteLocalRef(entity);
    }
    VP_JNI_POP(env, nullptr);
    return best;
}

void Reach::onEnable(JNIEnv* env) {
    resolveIds(env);
}

void Reach::onDisable(JNIEnv* env) {
    (void)env;
    status_.clear();
    hits_ = 0;
}

void Reach::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) return;

    const client::Settings& s = client::settings();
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

    const float progress = env->CallFloatMethod(player, g.cooldown, 0.5f);
    if (env->ExceptionCheck() || progress < 0.98f) {
        env->ExceptionClear();
        env->DeleteLocalRef(world);
        env->DeleteLocalRef(player);
        return;
    }

    // Only fire past 2.9: inside that vanilla already attacked on the click edge.
    const float fov = s.reachRequireLook ? 40.0f : 360.0f;
    jobject target = nullptr;
    const double distance = nearest(env, world, player, std::clamp(s.reachDistance, 2.0f, 4.0f), 2.9, fov, target);
    if (target && distance > 0.0) {
        jobject interaction = game().currentInteraction(env);
        if (interaction && game().ids().attackEntity) {
            env->CallBooleanMethod(interaction, game().ids().attackEntity, player, target);
            env->DeleteLocalRef(interaction);
        }
        if (!env->ExceptionCheck() && s.reachSwing && game().ids().swingHand) {
            static jobject mainHand = nullptr;
            if (!mainHand && game().ids().handClass) {
                jfieldID field = java().field(game().ids().handClass, kHandMainHand);
                jobject local = field ? env->GetStaticObjectField(game().ids().handClass, field) : nullptr;
                env->ExceptionClear();
                if (local) { mainHand = env->NewGlobalRef(local); env->DeleteLocalRef(local); }
            }
            if (mainHand) env->CallVoidMethod(player, game().ids().swingHand, mainHand);
        }
        env->ExceptionClear();
        ++hits_;
        char line[64];
        snprintf(line, sizeof(line), "%.2f blocks", distance);
        status_ = line;
    }
    if (target) env->DeleteGlobalRef(target);

    env->DeleteLocalRef(world);
    env->DeleteLocalRef(player);
}

void Reach::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::SliderFloat("##reach", &s.reachDistance, 2.0f, 4.0f, "%.2f blocks");
    ImGui::PopItemWidth();
    if (s.reachDistance > 3.1f && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Grim flags at 3.01 - past 3.1 expect reach alerts");
    }
    ImGui::Checkbox("Must be looking at target", &s.reachRequireLook);
    ImGui::Checkbox("Swing hand", &s.reachSwing);
    ImGui::Separator();
    ImGui::TextDisabled("%d extended hits", hits_);
    if (!status_.empty()) ImGui::TextDisabled("last: %s", status_.c_str());
    ImGui::TextDisabled("block reach is legit to 4.5");
}

} // namespace vp::features
