#include "client/features/spearmacro.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"
#include "shared/ui/theme.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace vp::features {
namespace {

using namespace vp::mc;

struct Ids {
    jfieldID player = nullptr;
    jfieldID world = nullptr;
    jmethodID getInventory = nullptr;
    jfieldID main = nullptr;
    jfieldID selected = nullptr;
    jmethodID listGet = nullptr;
    jmethodID listSize = nullptr;
    jmethodID getPlayers = nullptr;
    jmethodID getX = nullptr;
    jmethodID getY = nullptr;
    jmethodID getZ = nullptr;
    jmethodID getEyePos = nullptr;
    jmethodID stackGetItem = nullptr;
    jmethodID stackIsEmpty = nullptr;
    jclass identifier = nullptr;
    jmethodID tryParse = nullptr;
    jmethodID containsId = nullptr;
    jmethodID registryGet = nullptr;
    jobject itemRegistry = nullptr;
    jmethodID attack = nullptr;
    jmethodID cooldown = nullptr;
    jmethodID onGround = nullptr;
    bool ok = false;
};
Ids g;

std::string trim(std::string text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
    text.erase(0, start);
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

} // namespace

SpearMacro::SpearMacro()
    : Module("SpearMacro", "Holds your weapon slot while a target is in reach", client::Category::Combat,
             &client::settings().spearEnabled) {}

bool SpearMacro::resolveIds(JNIEnv* env) {
    if (g.ok) return true;
    JavaVm& j = java();
    const Game::Ids& ids = game().ids();
    if (!ids.mcClass) return false;
    g.player = j.field(ids.mcClass, kFieldPlayer);
    g.world = j.field(ids.mcClass, kFieldWorld);
    g.getInventory = j.method(j.findClass(kPlayerEntity), kGetInventory);
    jclass inventory = j.findClass(kPlayerInventory);
    g.main = inventory ? j.field(inventory, kInventoryMain) : nullptr;
    g.selected = inventory ? j.field(inventory, kInventorySelectedSlot) : nullptr;
    jclass list = j.findClass(kJavaList);
    g.listGet = list ? j.method(list, kListGet) : nullptr;
    g.listSize = list ? j.method(list, kListSize) : nullptr;
    jclass world = j.findClass(kWorld);
    g.getPlayers = world ? j.method(world, kGetPlayers) : nullptr;
    jclass entity = j.findClass(kEntity);
    g.onGround = entity ? j.method(entity, kEntityIsOnGround) : nullptr;
    jclass living = j.findClass(kLivingEntity);
    g.attack = living ? j.method(living, kEntityAttack) : nullptr;
    g.cooldown = living ? j.method(living, kAttackCooldown) : nullptr;
    g.getX = entity ? j.method(entity, kGetX) : nullptr;
    g.getY = entity ? j.method(entity, kGetY) : nullptr;
    g.getZ = entity ? j.method(entity, kGetZ) : nullptr;
    g.getEyePos = entity ? j.method(entity, kGetEyePos) : nullptr;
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
    g.ok = g.player && g.world && g.getInventory && g.main && g.selected && g.listGet && g.listSize && g.getPlayers && g.getX &&
           g.getY && g.getZ && g.stackGetItem && g.stackIsEmpty && g.identifier && g.tryParse && g.containsId &&
           g.registryGet && g.itemRegistry;
    if (!g.ok) status_ = "game classes not found";
    return g.ok;
}

void SpearMacro::releaseItems(JNIEnv* env) {
    for (jobject item : items_) {
        if (item && env) env->DeleteGlobalRef(item);
    }
    items_.clear();
}

void SpearMacro::rebuildItems(JNIEnv* env) {
    releaseItems(env);
    appliedList_ = client::settings().spearItems;

    std::string unknown;
    size_t start = 0;
    const std::string& list = appliedList_;
    while (start <= list.size() && items_.size() < 16) {
        size_t end = list.find(',', start);
        if (end == std::string::npos) end = list.size();
        std::string id = trim(list.substr(start, end - start));
        start = end + 1;
        if (id.empty()) continue;
        if (id.find(':') == std::string::npos) id = "minecraft:" + id;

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
            items_.push_back(env->NewGlobalRef(item));
        } else {
            unknown += (unknown.empty() ? "" : ", ") + id.substr(id.find(':') + 1);
        }
        VP_JNI_POP(env, nullptr);
    }
    char line[200];
    snprintf(line, sizeof(line), "%d weapon%s", static_cast<int>(items_.size()), items_.size() == 1 ? "" : "s");
    status_ = line;
    if (!unknown.empty()) status_ += "  -  unknown: " + unknown;
}

double SpearMacro::nearestEnemy(JNIEnv* env, jobject world, jobject player, double range, jobject& out) {
    VP_JNI_PUSH(env, 512);
    jobject list = env->CallObjectMethod(world, g.getPlayers);
    const jint count = list && !env->ExceptionCheck() ? env->CallIntMethod(list, g.listSize) : 0;
    if (env->ExceptionCheck()) env->ExceptionClear();
    const PlayerInfo& self = game().snapshot().self;
    double best = -1.0;
    // Reach starts at the eye, the way the server measures it.
    double eyeX = self.x;
    double eyeY = self.y + 1.62;
    double eyeZ = self.z;
    jobject eye = g.getEyePos ? env->CallObjectMethod(player, g.getEyePos) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        eye = nullptr;
    }
    if (eye && game().ids().vecX && game().ids().vecY && game().ids().vecZ) {
        eyeX = env->GetDoubleField(eye, game().ids().vecX);
        eyeY = env->GetDoubleField(eye, game().ids().vecY);
        eyeZ = env->GetDoubleField(eye, game().ids().vecZ);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    if (eye) env->DeleteLocalRef(eye);
    for (jint i = 0; i < count && i < 256; ++i) {
        jobject entity = env->CallObjectMethod(list, g.listGet, i);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            break;
        }
        if (!entity) continue;
        if (env->IsSameObject(entity, player)) { env->DeleteLocalRef(entity); continue; }
        const double tx = env->CallDoubleMethod(entity, g.getX);
        const double ty = env->CallDoubleMethod(entity, g.getY);
        const double tz = env->CallDoubleMethod(entity, g.getZ);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(entity);
            continue;
        }
        // Eye to the nearest point of a player box, not feet to feet.
        const double cx = std::clamp(eyeX, tx - 0.3, tx + 0.3);
        const double cy = std::clamp(eyeY, ty, ty + 1.8);
        const double cz = std::clamp(eyeZ, tz - 0.3, tz + 0.3);
        const double dx = eyeX - cx;
        const double dy = eyeY - cy;
        const double dz = eyeZ - cz;
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance <= range && (best < 0.0 || distance < best)) {
            best = distance;
            if (out) env->DeleteGlobalRef(out);
            out = env->NewGlobalRef(entity);
        }
        env->DeleteLocalRef(entity);
    }
    VP_JNI_POP(env, nullptr);
    return best;
}

void SpearMacro::onEnable(JNIEnv*) {
    appliedList_.clear();
    savedSlot_ = -1;
    swappedTick_ = 0;
    holding_ = false;
}

void SpearMacro::onDisable(JNIEnv* env) {
    releaseItems(env);
    savedSlot_ = -1;
    holding_ = false;
    appliedList_.clear();
}

void SpearMacro::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    const client::Settings& s = client::settings();
    if (appliedList_ != s.spearItems) rebuildItems(env);
    if (items_.empty()) return;

    jobject mc = game().mcObject();
    jobject player = mc ? env->GetObjectField(mc, g.player) : nullptr;
    if (!player) return;
    jobject world = env->GetObjectField(mc, g.world);
    jobject inventory = env->CallObjectMethod(player, g.getInventory);
    if (env->ExceptionCheck() || !inventory) {
        env->ExceptionClear();
        if (world) env->DeleteLocalRef(world);
        env->DeleteLocalRef(player);
        return;
    }

    const int current = env->GetIntField(inventory, g.selected);
    jobject main = env->GetObjectField(inventory, g.main);
    int match = -1;
    if (main) {
        for (int slot = 0; slot < 9 && match < 0; ++slot) {
            jobject stack = env->CallObjectMethod(main, g.listGet, slot);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                break;
            }
            if (!stack) continue;
            if (env->CallBooleanMethod(stack, g.stackIsEmpty) != JNI_TRUE) {
                jobject item = env->CallObjectMethod(stack, g.stackGetItem);
                if (!env->ExceptionCheck() && item) {
                    for (jobject wanted : items_) {
                        if (env->IsSameObject(item, wanted)) {
                            match = slot;
                            break;
                        }
                    }
                }
                if (env->ExceptionCheck()) env->ExceptionClear();
                if (item) env->DeleteLocalRef(item);
            }
            env->DeleteLocalRef(stack);
        }
    }

    const double range = std::clamp(s.spearRange, 1.0f, 6.0f);
    const double minRange = std::clamp(s.spearMinRange, 0.0f, 4.0f);
    jobject target = nullptr;
    const double nearest = world ? nearestEnemy(env, world, player, range, target) : -1.0;
    // The jab cannot connect closer than 2 blocks, so never swap inside that.
    const bool inBand = nearest > minRange && nearest <= range;
    if (inBand && match >= 0) {
        const uint64_t nowTick = game().snapshot().tick;
        if (current != match) {
            env->SetIntField(inventory, g.selected, match);
            // The slot packet leaves this tick, so the attack must wait for the next
            // one - otherwise the server still resolves the old item.
            swappedTick_ = nowTick;
        }
        holding_ = true;
        if (savedSlot_ < 0) savedSlot_ = current;

        // Jump first: Lunge needs 7+ hunger, scales with attack speed, and fires
        // even on a miss, so a sprint-jump jab is a dash that also clears the
        // 4.6 blocks/s charge threshold.
        if (s.spearSprintJump && g.onGround && target && env->CallBooleanMethod(player, g.onGround) == JNI_TRUE) {
            game().ids().jump ? env->CallVoidMethod(player, game().ids().jump) : (void)0;
        }
        // Cooldown is per item, so the swap above already reset the meter to the
        // new slot's own progress. Only fire on a full meter.
        if (s.spearAutoAttack && g.cooldown && target && nowTick > swappedTick_) {
            const float progress = env->CallFloatMethod(player, g.cooldown, 0.5f);
            if (!env->ExceptionCheck() && progress >= 0.98f) {
                // The attack packet comes from the interaction manager. LivingEntity.attack
                // only runs the client-side swing, so the server never heard the jab.
                jobject interaction = game().currentInteraction(env);
                if (interaction) {
                    if (game().ids().attackEntity) {
                        env->CallBooleanMethod(interaction, game().ids().attackEntity, player, target);
                    }
                    env->DeleteLocalRef(interaction);
                }
                static jobject mainHand = nullptr;
                if (!mainHand && game().ids().handClass) {
                    jfieldID handField = java().field(game().ids().handClass, kHandMainHand);
                    jobject localHand = handField ? env->GetStaticObjectField(game().ids().handClass, handField) : nullptr;
                    env->ExceptionClear();
                    if (localHand) { mainHand = env->NewGlobalRef(localHand); env->DeleteLocalRef(localHand); }
                }
                if (game().ids().swingHand && mainHand) env->CallVoidMethod(player, game().ids().swingHand, mainHand);
            }
            env->ExceptionClear();
        }
    } else if (!holding_) {
        savedSlot_ = current;
    } else if (holding_ && s.spearRestore && savedSlot_ >= 0) {
        env->SetIntField(inventory, g.selected, savedSlot_);
        holding_ = false;
    }

    if (target) env->DeleteGlobalRef(target);
    if (main) env->DeleteLocalRef(main);
    env->DeleteLocalRef(inventory);
    if (world) env->DeleteLocalRef(world);
    env->DeleteLocalRef(player);
}

void SpearMacro::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::InputTextWithHint("##spearitems", "trident, netherite_sword ...", s.spearItems, sizeof(s.spearItems));
    ImGui::SliderFloat("##spearrange", &s.spearRange, 1.0f, 6.0f, "max range %.1f");
    ImGui::SliderFloat("##spearmin", &s.spearMinRange, 0.0f, 4.0f, "min range %.1f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The jab cannot hit under 2 blocks - keep this at 2.0+");
    ImGui::PopItemWidth();
    ImGui::Checkbox("Auto attack", &s.spearAutoAttack);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fires only on a full attack meter, so no jab is wasted");
    ImGui::Checkbox("Sprint jump first", &s.spearSprintJump);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lunge needs 7+ hunger and scales with attack speed");
    ImGui::Checkbox("Restore previous slot", &s.spearRestore);
    ImGui::Separator();
    ImGui::TextDisabled("%d weapon%s", static_cast<int>(items_.size()), items_.size() == 1 ? "" : "s");
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
}

} // namespace vp::features
