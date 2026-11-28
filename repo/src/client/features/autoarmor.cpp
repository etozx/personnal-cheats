#include "client/features/autoarmor.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace vp::features {
namespace {

using namespace vp::mc;

struct Material {
    const char* id;
    int weight;
};

// Heaviest first; a candidate only replaces a worn piece of lower weight.
static const Material kMaterials[] = {
    {"netherite", 6}, {"diamond", 5}, {"iron", 4}, {"chainmail", 3}, {"golden", 2}, {"leather", 1},
};

static const char* kPieces[4] = {"helmet", "chestplate", "leggings", "boots"};

struct Ids {
    jfieldID player = nullptr;
    jfieldID interaction = nullptr;
    jfieldID syncId = nullptr;
    jmethodID listGet = nullptr;
    jfieldID currentScreen = nullptr;
    jfieldID currentHandler = nullptr;
    jfieldID handlerSlots = nullptr;
    jmethodID slotGetStack = nullptr;
    jmethodID clickSlot = nullptr;
    jfieldID swapAction = nullptr;
    jmethodID stackGetItem = nullptr;
    jmethodID stackIsEmpty = nullptr;
    jclass identifier = nullptr;
    jmethodID tryParse = nullptr;
    jmethodID containsId = nullptr;
    jmethodID registryGet = nullptr;
    jobject itemRegistry = nullptr;
    bool ok = false;
};
Ids g;

} // namespace

AutoArmor::AutoArmor()
    : Module("AutoArmor", "Equips the best armour in your inventory", client::Category::Player,
             &client::settings().autoArmorEnabled) {}

bool AutoArmor::resolveIds(JNIEnv* env) {
    if (g.ok) return true;
    JavaVm& j = java();
    const Game::Ids& ids = game().ids();
    if (!ids.mcClass) return false;
    g.player = j.field(ids.mcClass, kFieldPlayer);
    g.currentScreen = j.field(ids.mcClass, kFieldCurrentScreen);
    g.currentHandler = j.field(ids.mcClass, kFieldCurrentScreenHandler);
    g.interaction = j.field(ids.mcClass, kFieldInteractionManager);
    jclass handler = j.findClass(kScreenHandler);
    g.handlerSlots = handler ? j.field(handler, kFieldHandlerSlots) : nullptr;
    g.syncId = handler ? j.field(handler, kScreenHandlerSyncId) : nullptr;
    jclass list = j.findClass(kJavaList);
    g.listGet = list ? j.method(list, kListGet) : nullptr;
    jclass slot = j.findClass(kSlot);
    g.slotGetStack = slot ? j.method(slot, kSlotGetStack) : nullptr;
    jclass interaction = j.findClass(kInteractionManager);
    g.clickSlot = interaction ? j.method(interaction, kClickSlot) : nullptr;
    jclass action = j.findClass(kSlotActionType);
    g.swapAction = action ? j.field(action, kSlotSwap) : nullptr;
    jclass stack = j.findClass(kItemStack);
    g.stackGetItem = stack ? j.method(stack, kItemStackGetItem) : nullptr;
    g.stackIsEmpty = stack ? j.method(stack, kItemStackIsEmpty) : nullptr;
    g.identifier = j.findClass(kIdentifier);
    g.tryParse = g.identifier ? j.method(g.identifier, kIdentifierTryParse) : nullptr;
    jclass registry = j.findClass(kRegistry);
    g.containsId = registry ? j.method(registry, kRegistryContainsId) : nullptr;
    g.registryGet = registry ? j.method(registry, kRegistryGet) : nullptr;
    if (!g.itemRegistry) {
        jclass registries = j.findClass(kRegistries);
        jfieldID field = registries ? j.field(registries, kRegistriesItem) : nullptr;
        jobject local = field ? env->GetStaticObjectField(registries, field) : nullptr;
        env->ExceptionClear();
        if (local) {
            g.itemRegistry = env->NewGlobalRef(local);
            env->DeleteLocalRef(local);
        }
    }
    g.ok = g.player && g.interaction && g.syncId && g.listGet && g.currentScreen && g.currentHandler && g.handlerSlots && g.slotGetStack && g.clickSlot &&
           g.swapAction && g.stackGetItem && g.stackIsEmpty && g.identifier && g.tryParse && g.containsId &&
           g.registryGet && g.itemRegistry;
    if (!g.ok) status_ = "game classes not found";
    return g.ok;
}

void AutoArmor::releasePieces(JNIEnv* env) {
    for (Piece& piece : pieces_) {
        if (piece.item && env) env->DeleteGlobalRef(piece.item);
    }
    pieces_.clear();
}

void AutoArmor::rebuildPieces(JNIEnv* env) {
    releasePieces(env);
    for (const Material& material : kMaterials) {
        for (int slot = 0; slot < 4; ++slot) {
            std::string id = std::string("minecraft:") + material.id + "_" + kPieces[slot];
            VP_JNI_PUSH(env, 8);
            jstring text = env->NewStringUTF(id.c_str());
            jobject identifier = text ? env->CallStaticObjectMethod(g.identifier, g.tryParse, text) : nullptr;
            const bool known = identifier && !env->ExceptionCheck() &&
                               env->CallBooleanMethod(g.itemRegistry, g.containsId, identifier) == JNI_TRUE;
            jobject item = known && !env->ExceptionCheck()
                               ? env->CallObjectMethod(g.itemRegistry, g.registryGet, identifier)
                               : nullptr;
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                item = nullptr;
            }
            if (item) {
                Piece piece;
                piece.id = id;
                piece.item = env->NewGlobalRef(item);
                piece.slot = 5 + slot;
                piece.score = material.weight * 10 + (4 - slot);
                pieces_.push_back(std::move(piece));
            }
            VP_JNI_POP(env, nullptr);
        }
    }
    char line[96];
    snprintf(line, sizeof(line), "%d armour type%s", static_cast<int>(pieces_.size()),
             pieces_.size() == 1 ? "" : "s");
    status_ = line;
}

int AutoArmor::scoreOf(JNIEnv* env, jobject stack, int slot) const {
    if (!stack) return 0;
    if (env->CallBooleanMethod(stack, g.stackIsEmpty) == JNI_TRUE) return 0;
    jobject item = env->CallObjectMethod(stack, g.stackGetItem);
    if (env->ExceptionCheck() || !item) {
        env->ExceptionClear();
        return 0;
    }
    int best = 0;
    for (const Piece& piece : pieces_) {
        if (piece.slot != slot) continue;
        if (env->IsSameObject(item, piece.item)) {
            best = piece.score;
            break;
        }
    }
    return best;
}


void AutoArmor::onEnable(JNIEnv* env) {
    cooldown_ = 0;
    swaps_ = 0;
    rebuildPieces(env);
}

void AutoArmor::onDisable(JNIEnv* env) {
    releasePieces(env);
    cooldown_ = 0;
    status_.clear();
}

void AutoArmor::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    const client::Settings& s = client::settings();
    if (pieces_.empty()) rebuildPieces(env);

    jobject mc = game().mcObject();
    if (!mc) return;
    if (env->GetObjectField(mc, g.currentScreen)) return;

    jobject player = env->GetObjectField(mc, g.player);
    jobject handler = env->GetObjectField(mc, g.currentHandler);
    if (env->ExceptionCheck() || !player || !handler) {
        env->ExceptionClear();
        if (player) env->DeleteLocalRef(player);
        if (handler) env->DeleteLocalRef(handler);
        return;
    }

    if (cooldown_ > 0) {
        --cooldown_;
        env->DeleteLocalRef(handler);
        env->DeleteLocalRef(player);
        return;
    }

    jobject slots = env->GetObjectField(handler, g.handlerSlots);
    if (!slots) {
        env->DeleteLocalRef(handler);
        env->DeleteLocalRef(player);
        return;
    }
    const int sync = env->GetIntField(handler, g.syncId);

    VP_JNI_PUSH(env, 128);
    for (int slot = 5; slot <= 8; ++slot) {
        jobject worn = env->CallObjectMethod(slots, g.listGet, slot);
        const int wornScore = scoreOf(env, worn, slot);
        if (s.autoArmorOnlyEmpty && wornScore > 0) continue;

        int bestSlot = -1;
        int bestScore = wornScore;
        for (int candidate = 9; candidate <= 44; ++candidate) {
            jobject stack = env->CallObjectMethod(slots, g.listGet, candidate);
            const int score = scoreOf(env, stack, slot);
            if (score > bestScore) {
                bestScore = score;
                bestSlot = candidate;
            }
        }
        if (bestSlot < 0) continue;

        jobject action = env->GetStaticObjectField(java().findClass(kSlotActionType), g.swapAction);
        env->CallObjectMethod(env->GetObjectField(mc, g.interaction), g.clickSlot, sync, bestSlot, 0,
                              action, player);
        env->CallObjectMethod(env->GetObjectField(mc, g.interaction), g.clickSlot, sync, slot, 0, action,
                              player);
        env->CallObjectMethod(env->GetObjectField(mc, g.interaction), g.clickSlot, sync, bestSlot, 0,
                              action, player);
        if (env->ExceptionCheck()) env->ExceptionClear();
        ++swaps_;
        cooldown_ = std::clamp(s.autoArmorDelay, 1, 20);
        break;
    }
    VP_JNI_POP(env, nullptr);
    env->DeleteLocalRef(slots);
    env->DeleteLocalRef(handler);
    env->DeleteLocalRef(player);
}

void AutoArmor::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::SliderInt("##aadelay", &s.autoArmorDelay, 1, 20, "delay %d ticks");
    ImGui::PopItemWidth();
    ImGui::Checkbox("Only fill empty slots", &s.autoArmorOnlyEmpty);
    ImGui::Separator();
    ImGui::TextDisabled("%d swaps", swaps_);
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
}

} // namespace vp::features
