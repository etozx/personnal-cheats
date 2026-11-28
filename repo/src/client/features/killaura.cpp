#include "client/features/killaura.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"
#include "client/features/rotations.h"
#include "shared/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace vp::features {
namespace {

using namespace vp::mc;

struct Ids {
    jfieldID player = nullptr;
    jfieldID world = nullptr;
    jfieldID interaction = nullptr;
    jmethodID getPlayers = nullptr;
    jmethodID listSize = nullptr;
    jmethodID listGet = nullptr;
    jmethodID getX = nullptr;
    jmethodID getY = nullptr;
    jmethodID getZ = nullptr;
    jmethodID getHealth = nullptr;
    jmethodID isAlive = nullptr;
    jmethodID attackEntity = nullptr;
    jmethodID swingHand = nullptr;
    jobject mainHand = nullptr;
    bool ok = false;
};
Ids g;

double nowSeconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

} // namespace

KillAura::KillAura()
    : Module("KillAura", "Attacks nearby players with snapped rotations", client::Category::Combat,
             &client::settings().killAuraEnabled) {}

bool KillAura::resolveIds(JNIEnv* env) {
    if (g.ok) return true;
    JavaVm& j = java();
    const Game::Ids& ids = game().ids();
    if (!ids.mcClass) return false;
    g.player = j.field(ids.mcClass, kFieldPlayer);
    g.world = j.field(ids.mcClass, kFieldWorld);
    g.interaction = j.field(ids.mcClass, kFieldInteractionManager);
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
    jclass living = j.findClass(kLivingEntity);
    g.getHealth = living ? j.method(living, kGetHealth) : nullptr;
    jclass interaction = j.findClass(kInteractionManager);
    g.attackEntity = interaction ? j.method(interaction, kAttackEntity) : nullptr;
    jclass playerClass = j.findClass(kPlayerEntity);
    g.swingHand = playerClass ? j.method(playerClass, kSwingHand) : nullptr;
    if (!g.mainHand) {
        jclass hand = j.findClass(kHand);
        jobject local = hand ? env->GetStaticObjectField(hand, j.field(hand, kHandMainHand)) : nullptr;
        env->ExceptionClear();
        if (local) {
            g.mainHand = env->NewGlobalRef(local);
            env->DeleteLocalRef(local);
        }
    }
    g.ok = g.player && g.world && g.interaction && g.getPlayers && g.listSize && g.listGet && g.getX && g.getY &&
           g.getZ && g.isAlive && g.getHealth && g.attackEntity && g.swingHand && g.mainHand;
    if (!g.ok) status_ = "game classes not found";
    return g.ok;
}

void KillAura::onEnable(JNIEnv*) {
    hits_ = 0;
    lastAttack_ = 0.0;
}

void KillAura::onDisable(JNIEnv* env) {
    rotations::reset(env);
    status_.clear();
}

void KillAura::attack(JNIEnv* env, jobject player, jobject interaction, jobject target) {
    env->CallBooleanMethod(interaction, g.attackEntity, player, target);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    if (client::settings().killAuraSwing) {
        env->CallVoidMethod(player, g.swingHand, g.mainHand);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    ++hits_;
}

void KillAura::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    const client::Settings& s = client::settings();

    jobject mc = game().mcObject();
    if (!mc) return;
    jobject player = env->GetObjectField(mc, g.player);
    jobject world = env->GetObjectField(mc, g.world);
    jobject interaction = env->GetObjectField(mc, g.interaction);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (!player || !world || !interaction) {
        if (player) env->DeleteLocalRef(player);
        if (world) env->DeleteLocalRef(world);
        if (interaction) env->DeleteLocalRef(interaction);
        return;
    }

    rotations::begin(env, player);
    if (!s.killAuraRotate) rotations::reset(env);

    VP_JNI_PUSH(env, 512);
    jobject list = env->CallObjectMethod(world, g.getPlayers);
    const jint count = list && !env->ExceptionCheck() ? env->CallIntMethod(list, g.listSize) : 0;
    if (env->ExceptionCheck()) env->ExceptionClear();

    struct Candidate {
        jobject entity = nullptr;
        double distance = 0.0;
        float health = 0.0f;
    };
    std::vector<Candidate> candidates;
    const PlayerInfo& self = game().snapshot().self;
    const double range = std::clamp(s.killAuraRange, 1.0f, 6.0f);

    for (jint i = 0; i < count && i < 256; ++i) {
        jobject entity = env->CallObjectMethod(list, g.listGet, i);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            break;
        }
        if (!entity) continue;
        if (env->IsSameObject(entity, player)) { env->DeleteLocalRef(entity); continue; }
        if (env->CallBooleanMethod(entity, g.isAlive) != JNI_TRUE) { env->DeleteLocalRef(entity);
            if (env->ExceptionCheck()) env->ExceptionClear();
            continue;
        }
        const double dx = env->CallDoubleMethod(entity, g.getX) - self.x;
        const double dy = env->CallDoubleMethod(entity, g.getY) - self.y;
        const double dz = env->CallDoubleMethod(entity, g.getZ) - self.z;
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance > range) { env->DeleteLocalRef(entity); continue; }
        Candidate candidate;
        candidate.entity = entity;
        candidate.distance = distance;
        candidate.health = env->CallFloatMethod(entity, g.getHealth);
        if (env->ExceptionCheck()) env->ExceptionClear();
        candidates.push_back(candidate);
    }

    if (candidates.empty()) {
        if (list) env->DeleteLocalRef(list);
        VP_JNI_POP(env, nullptr);
        env->DeleteLocalRef(player);
        env->DeleteLocalRef(world);
        env->DeleteLocalRef(interaction);
        return;
    }

    if (s.killAuraSort == 1) {
        std::sort(candidates.begin(), candidates.end(),
                  [](const Candidate& a, const Candidate& b) { return a.health < b.health; });
    } else {
        std::sort(candidates.begin(), candidates.end(),
                  [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
    }

    const int maxTargets = std::clamp(s.killAuraMaxTargets, 1, 5);
    if (static_cast<int>(candidates.size()) > maxTargets) candidates.resize(maxTargets);

    const double cps = std::clamp(s.killAuraCps, 1.0f, 20.0f);
    const double window = 1.0 / cps;
    const double now = nowSeconds();

    for (const Candidate& candidate : candidates) {
        if (s.killAuraRotate) {
            const double tx = env->CallDoubleMethod(candidate.entity, g.getX);
            const double ty = env->CallDoubleMethod(candidate.entity, g.getY);
            const double tz = env->CallDoubleMethod(candidate.entity, g.getZ);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                continue;
            }
            const double ddx = tx - self.x;
            const double ddy = (ty + 1.5) - (self.y + 1.62);
            const double ddz = tz - self.z;
            const double flat = std::sqrt(ddx * ddx + ddz * ddz);
            const float yaw = static_cast<float>(std::atan2(ddz, ddx) * 180.0 / 3.14159265358979) - 90.0f;
            const float pitch = static_cast<float>(-std::atan2(ddy, flat) * 180.0 / 3.14159265358979);
            rotations::look(env, yaw, pitch);
        }
        if (now - lastAttack_ >= window) {
            attack(env, player, interaction, candidate.entity);
            lastAttack_ = now;
        }
    }

    if (list) env->DeleteLocalRef(list);
    VP_JNI_POP(env, nullptr);
    env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
    env->DeleteLocalRef(interaction);
}

void KillAura::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::SliderFloat("##karange", &s.killAuraRange, 1.0f, 6.0f, "reach %.1f");
    ImGui::SliderFloat("##kacps", &s.killAuraCps, 1.0f, 20.0f, "cps %.1f");
    ImGui::SliderFloat("##kastep", &s.rotationStep, 0.0f, 1.0f, "gcd step %.2f");
    ImGui::SliderInt("##katargets", &s.killAuraMaxTargets, 1, 5, "max targets %d");
    ImGui::PopItemWidth();
    ImGui::Checkbox("Rotate", &s.killAuraRotate);
    ImGui::Checkbox("Visible rotation", &s.killAuraVisible);
    ImGui::Checkbox("Swing", &s.killAuraSwing);
    ImGui::Separator();
    ImGui::TextDisabled("%d hits", hits_);
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
}

} // namespace vp::features
