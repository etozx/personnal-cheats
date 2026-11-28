#include "client/features/features.h"
#include "client/features/blockesp.h"
#include "client/features/finder.h"
#include "client/features/schematic.h"
#include "client/features/world_modules.h"
#include "client/features/xray.h"
#include "client/features/basefinder.h"
#include "client/features/killaura.h"
#include "client/features/spearmacro.h"
#include "client/features/autoarmor.h"
#include "client/features/lightfinder.h"
#include "client/features/spawnerfinder.h"
#include "client/features/amethystfinder.h"
#include "client/features/aimassist.h"
#include "client/features/reach.h"
#include "client/features/rotations.h"
#include "client/features/signfinder.h"
#include "client/features/trackerfinder.h"
#include "client/modules/module.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/core/tick.h"
#include "shared/gl/depth.h"
#include "shared/log.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <vector>

namespace vp::features {
namespace {

using namespace vp::mc;

constexpr double kPi = 3.14159265358979323846;

Mat4 g_viewProjection{};
bool g_projectionValid = false;
Vec3 g_cameraPos{};
float g_screenWidth = 1920.0f;
float g_screenHeight = 1080.0f;

// freecam
Vec3 g_freePosition{};
bool g_freePositionValid = false;
float g_freeYaw = 0.0f;
float g_freePitch = 0.0f;
jobject g_camEntity = nullptr;
jfieldID g_fCameraEntity = nullptr;
bool g_bodyLocked = false;
float g_bodyYaw = 0.0f;

jobject g_camWorld = nullptr;
jfieldID g_fCurrentScreen = nullptr;
jfieldID g_fNoClip = nullptr;
jfieldID g_fKeys[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
jmethodID g_mSetPos = nullptr;
jmethodID g_mSetYaw = nullptr;
jmethodID g_mSetPitch = nullptr;
jmethodID g_mSetInvisible = nullptr;
jmethodID g_mSetPressed = nullptr;
bool g_camResolved = false;
float g_bodyPitch = 0.0f;

// action bookkeeping
uint64_t g_lastTotemTick = 0;
uint64_t g_lastSwingTick = 0;
uint64_t g_lastJitterTick = 0;
uint64_t g_lastJumpTick = 0;
bool g_forwardHeld = false;
std::string g_lastTotemState = "idle";

DepthSampler g_depth;
bool g_depthReady = false;

ImU32 healthColor(float ratio) {
    if (ratio > 0.6f) {
        return theme::kAccentMint;
    }
    if (ratio > 0.3f) {
        return theme::kAccentAmber;
    }
    return theme::kDanger;
}

std::string playerLabel(const PlayerInfo& player, bool hideNames) {
    if (hideNames || player.name.empty()) {
        return "player";
    }
    return player.name;
}

void drawPill(ImDrawList* drawList, ImVec2 center, const char* text, ImU32 accent, float textSize = 13.0f) {
    ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
    const ImVec2 size = font->CalcTextSizeA(textSize, FLT_MAX, 0.0f, text);
    const ImVec2 min(center.x - size.x * 0.5f - 9.0f, center.y - 9.0f);
    const ImVec2 max(center.x + size.x * 0.5f + 9.0f, center.y + 9.0f);
    drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.90f), 8.0f);
    drawList->AddRect(min, max, theme::alpha(accent, 0.45f), 8.0f);
    drawList->AddText(font, textSize, ImVec2(min.x + 9.0f, min.y + (18.0f - size.y) * 0.5f), theme::kText, text);
}

void drawCornerBrackets(ImDrawList* drawList, ImVec2 min, ImVec2 max, ImU32 color, float length, float thickness) {
    drawList->AddLine(ImVec2(min.x, min.y), ImVec2(min.x + length, min.y), color, thickness);
    drawList->AddLine(ImVec2(min.x, min.y), ImVec2(min.x, min.y + length), color, thickness);
    drawList->AddLine(ImVec2(max.x, min.y), ImVec2(max.x - length, min.y), color, thickness);
    drawList->AddLine(ImVec2(max.x, min.y), ImVec2(max.x, min.y + length), color, thickness);
    drawList->AddLine(ImVec2(min.x, max.y), ImVec2(min.x + length, max.y), color, thickness);
    drawList->AddLine(ImVec2(min.x, max.y), ImVec2(min.x, max.y - length), color, thickness);
    drawList->AddLine(ImVec2(max.x, max.y), ImVec2(max.x - length, max.y), color, thickness);
    drawList->AddLine(ImVec2(max.x, max.y), ImVec2(max.x, max.y - length), color, thickness);
}

void drawPlayerBoxes(ImDrawList* drawList, ImVec2 display) {
    client::Settings& settings = client::settings();
    const Snapshot& snapshot = game().snapshot();
    if (!snapshot.inWorld || !settings.espPlayers) {
        return;
    }

    for (const PlayerInfo& player : snapshot.players) {
        const double dx = player.x - g_cameraPos.x;
        const double dy = player.y - g_cameraPos.y;
        const double dz = player.z - g_cameraPos.z;
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance > settings.espMaxDistance) {
            continue;
        }

        ImVec2 feet{};
        ImVec2 head{};
        float feetDepth = 0.0f;
        float headDepth = 0.0f;
        if (!worldToScreen(Vec3{player.x, player.y, player.z}, feet, feetDepth)) {
            continue;
        }
        if (!worldToScreen(Vec3{player.x, player.y + 1.82, player.z}, head, headDepth)) {
            continue;
        }

        const float height = feet.y - head.y;
        if (height < 8.0f || height > display.y * 2.0f) {
            continue;
        }
        const float width = height * 0.46f * settings.espBoxWidth;
        const ImVec2 boxMin(feet.x - width * 0.5f, head.y);
        const ImVec2 boxMax(feet.x + width * 0.5f, feet.y);

        const bool occluded =
            !settings.espThroughWalls &&
            g_depth.occluded(feet.x, head.y + height * 0.5f, g_screenWidth, g_screenHeight, headDepth);

        const float fade = 1.0f - static_cast<float>(distance / (settings.espMaxDistance + 1.0f)) * 0.55f;
        ImU32 accent = theme::kAccent;
        if (player.health <= 8.0f) {
            accent = theme::kDanger;
        } else if (player.health <= 14.0f) {
            accent = theme::kAccentAmber;
        }
        const float strength = occluded ? 0.28f : 1.0f;

        if (settings.espBoxes) {
            vp::theme::gradientRect(drawList, boxMin, boxMax, theme::alpha(accent, 0.16f * strength * fade), theme::alpha(accent, 0.10f * strength * fade), 10.0f);
            drawList->AddRect(boxMin, boxMax, theme::alpha(accent, 0.55f * strength * fade), 10.0f, 0, 1.0f);
            drawCornerBrackets(drawList, boxMin, boxMax, theme::alpha(accent, 0.95f * strength), height * 0.18f, 2.0f);
        }

        if (settings.espHealth) {
            const float ratio = std::clamp(player.health / (player.maxHealth > 1.0f ? player.maxHealth : 20.0f), 0.0f, 1.0f);
            const ImVec2 barMin(boxMin.x - 9.0f, boxMin.y);
            const ImVec2 barMax(boxMin.x - 5.0f, boxMax.y);
            drawList->AddRectFilled(barMin, barMax, theme::alpha(IM_COL32_BLACK, 0.55f * strength), 3.0f);
            const float filled = (barMax.y - barMin.y) * ratio;
            drawList->AddRectFilled(ImVec2(barMin.x, barMax.y - filled), barMax,
                                    theme::alpha(healthColor(ratio), strength), 3.0f);
        }

        if (settings.espNames) {
            char label[160];
            if (settings.espDistance) {
                snprintf(label, sizeof(label), "%s  %.0fm", playerLabel(player, settings.nameHiderEnabled).c_str(),
                         distance);
            } else {
                snprintf(label, sizeof(label), "%s", playerLabel(player, settings.nameHiderEnabled).c_str());
            }
            drawPill(drawList, ImVec2((boxMin.x + boxMax.x) * 0.5f, boxMin.y - 14.0f), label,
                     theme::alpha(accent, strength), 13.0f);
        }

        if (settings.espTracers) {
            const ImVec2 origin(display.x * 0.5f, display.y - 2.0f);
            const ImVec2 target((boxMin.x + boxMax.x) * 0.5f, boxMax.y);
            drawList->AddLine(origin, target, theme::alpha(accent, 0.55f * strength * fade), 1.4f);
            drawList->AddCircleFilled(target, 2.2f, theme::alpha(accent, 0.9f * strength), 12);
        }
    }
}

void drawItemMarkers(ImDrawList* drawList, ImVec2 display) {
    client::Settings& settings = client::settings();
    const Snapshot& snapshot = game().snapshot();
    int drawn = 0;
    if (!snapshot.inWorld) {
        return;
    }

    for (const ItemInfo& item : snapshot.items) {
        const double dx = item.x - g_cameraPos.x;
        const double dy = item.y - g_cameraPos.y;
        const double dz = item.z - g_cameraPos.z;
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);

        // Filtered matches are drawn by the finder; this is the plain "all items" ESP.
        if (drawn >= 10) break;
        if (!settings.espEnabled || !settings.espItems || distance > settings.espMaxDistance || distance > 48.0) {
            continue;
        }
        ++drawn;

        ImVec2 screen{};
        float depth = 0.0f;
        if (!worldToScreen(Vec3{item.x, item.y + 0.3, item.z}, screen, depth)) {
            continue;
        }

        const ImU32 accent = theme::kAccentMint;
        const float pulse = 0.75f + 0.25f * static_cast<float>(std::sin(ImGui::GetTime() * 3.0 + item.x));

        drawList->AddCircle(ImVec2(screen.x, screen.y), 6.0f * pulse, theme::alpha(accent, 0.85f), 16, 1.6f);
        drawList->AddCircleFilled(ImVec2(screen.x, screen.y), 2.0f, theme::alpha(accent, 0.95f), 12);

        char label[192];
        if (item.count > 1) {
            snprintf(label, sizeof(label), "%dx %s  %.0fm", item.count, item.name.c_str(), distance);
        } else {
            snprintf(label, sizeof(label), "%s  %.0fm", item.name.c_str(), distance);
        }
        drawPill(drawList, ImVec2(screen.x, screen.y - 16.0f), label, theme::alpha(accent, 0.9f), 12.0f);
    }
}

void drawNameCensors(ImDrawList* drawList) {
    client::Settings& settings = client::settings();
    const Snapshot& snapshot = game().snapshot();
    if (!settings.nameHiderEnabled || !snapshot.inWorld) {
        return;
    }

    auto censor = [&](double x, double y, double z) {
        ImVec2 screen{};
        float depth = 0.0f;
        if (!worldToScreen(Vec3{x, y + 2.35, z}, screen, depth)) {
            return;
        }
        if (screen.x < -60.0f || screen.y < -40.0f || screen.x > g_screenWidth + 60.0f ||
            screen.y > g_screenHeight + 40.0f) {
            return;
        }
        const ImVec2 size(96.0f, 20.0f);
        const ImVec2 min(screen.x - size.x * 0.5f, screen.y - size.y * 0.5f);
        const ImVec2 max(screen.x + size.x * 0.5f, screen.y + size.y * 0.5f);
        drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.94f), 10.0f);
        drawList->AddRect(min, max, theme::alpha(theme::kAccentPink, 0.45f), 10.0f);
        drawList->AddCircleFilled(ImVec2(min.x + 11.0f, screen.y), 3.0f, theme::alpha(theme::kAccentPink, 0.9f), 12);
        ImFont* font = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();
        drawList->AddText(font, 12.0f, ImVec2(min.x + 20.0f, min.y + 3.5f), theme::alpha(theme::kTextDim, 0.95f),
                          "hidden");
    };

    for (const PlayerInfo& player : snapshot.players) {
        censor(player.x, player.y, player.z);
    }
    if (settings.nameHiderOwnName && snapshot.self.health > 0.0f) {
        censor(snapshot.self.x, snapshot.self.y, snapshot.self.z);
    }
}

// --------------------------------------------------------------- freecam
// The carrier is an ArmorStand that is never added to the world: no tick, no
// gravity, no collision, nothing to unwind but the reference. Its pose is
// written every frame and vanilla Camera.update() follows it, so the camera
// maths is untouched and no breakpoint is needed.

void freecamTeardown(JNIEnv* env) {
    if (env) {
        jobject mcObj = game().mcObject();
        jobject player = game().currentPlayer(env);
        if (mcObj && g_fCameraEntity && player) env->SetObjectField(mcObj, g_fCameraEntity, player);
        if (player) env->DeleteLocalRef(player);
        if (g_camEntity) env->DeleteGlobalRef(g_camEntity);
        if (g_camWorld) env->DeleteGlobalRef(g_camWorld);
        env->ExceptionClear();
    }
    g_camEntity = nullptr;
    g_camWorld = nullptr;
    g_camResolved = false;
    g_freePositionValid = false;
    g_bodyLocked = false;
}

void releaseFreecam(JNIEnv* env) { freecamTeardown(env); }

void updateFreecam(JNIEnv* env) {
    client::Settings& settings = client::settings();
    Snapshot& snapshot = game().data();
    TickHook::instance().setBlockCameraUpdate(false);
    if (!settings.freecamEnabled) { g_freePositionValid = false; return; }
    if (!env || !snapshot.inWorld) return;

    const Game::Ids& gids = game().ids();
    jobject mcObj = game().mcObject();
    jobject world = game().currentWorld(env);
    if (!mcObj || !world) { if (world) env->DeleteLocalRef(world); return; }

    if (!g_camResolved) {
        JavaVm& j = java();
        g_fCameraEntity = gids.mcClass ? j.field(gids.mcClass, kFieldCameraEntity) : nullptr;
        g_fCurrentScreen = gids.mcClass ? j.field(gids.mcClass, kFieldCurrentScreen) : nullptr;
        g_fNoClip = j.field(gids.entityClass, kEntityNoClip);
        g_mSetPos = j.method(gids.entityClass, kEntitySetPosition);
        g_mSetYaw = gids.setYaw;
        g_mSetPitch = gids.setPitch;
        g_mSetInvisible = j.method(gids.entityClass, kEntitySetInvisible);
        g_mSetPressed = j.method(gids.keyBindingClass, kKeyBindingSetPressed);
        if (gids.gameOptionsClass) {
            g_fKeys[0] = j.field(gids.gameOptionsClass, kForwardKey);
            g_fKeys[1] = j.field(gids.gameOptionsClass, kBackKey);
            g_fKeys[2] = j.field(gids.gameOptionsClass, kLeftKey);
            g_fKeys[3] = j.field(gids.gameOptionsClass, kRightKey);
            g_fKeys[4] = j.field(gids.gameOptionsClass, kJumpKey);
            g_fKeys[5] = j.field(gids.gameOptionsClass, kSneakKey);
        }
        g_camResolved = true;
        env->ExceptionClear();
    }

    // Dimension change or reconnect: the carrier belongs to a dead world.
    if (g_camEntity && g_camWorld && !env->IsSameObject(g_camWorld, world)) freecamTeardown(env);

    if (!g_freePositionValid) {
        const CameraState& c = snapshot.camera;
        g_freePosition = Vec3{c.x, c.y, c.z};
        g_freeYaw = c.yaw;
        g_freePitch = c.pitch;
        g_freePositionValid = true;
    }

    if (!g_camEntity) {
        jclass standClass = java().findClass(kArmorStandEntity);
        jmethodID ctor = standClass ? env->GetMethodID(standClass, "<init>", "(Lnet/minecraft/class_1937;DDD)V") : nullptr;
        env->ExceptionClear();
        jobject local = (standClass && ctor)
            ? env->NewObject(standClass, ctor, world, g_freePosition.x, g_freePosition.y, g_freePosition.z)
            : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
        if (standClass) env->DeleteLocalRef(standClass);
        if (!local) { env->DeleteLocalRef(world); return; }
        g_camEntity = env->NewGlobalRef(local);
        env->DeleteLocalRef(local);
        g_camWorld = env->NewGlobalRef(world);
        if (g_mSetInvisible) env->CallVoidMethod(g_camEntity, g_mSetInvisible, JNI_TRUE);
        if (g_fNoClip) env->SetBooleanField(g_camEntity, g_fNoClip, JNI_TRUE);
        env->ExceptionClear();
    }
    env->DeleteLocalRef(world);

    jobject screen = g_fCurrentScreen ? env->GetObjectField(mcObj, g_fCurrentScreen) : nullptr;
    const bool typing = screen != nullptr || settings.menuVisible;
    if (screen) env->DeleteLocalRef(screen);

    if (typing) {
        g_bodyLocked = false;
    } else {
        const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 1.0f / 60.0f;
        const double step = 9.5 * static_cast<double>(settings.freecamSpeed) * dt;
        const Vec3 fwd = viewDirection(g_freeYaw, g_freePitch);
        const Vec3 right = cross(fwd, Vec3{0.0, 1.0, 0.0}).normalized();
        if (GetAsyncKeyState('W') & 0x8000) g_freePosition = g_freePosition + fwd * step;
        if (GetAsyncKeyState('S') & 0x8000) g_freePosition = g_freePosition - fwd * step;
        if (GetAsyncKeyState('D') & 0x8000) g_freePosition = g_freePosition + right * step;
        if (GetAsyncKeyState('A') & 0x8000) g_freePosition = g_freePosition - right * step;
        if (GetAsyncKeyState(VK_SPACE) & 0x8000) g_freePosition.y += step;
        if ((GetAsyncKeyState(VK_SHIFT) | GetAsyncKeyState(VK_CONTROL)) & 0x8000) g_freePosition.y -= step;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) g_freeYaw += 1.4f;
        if (GetAsyncKeyState(VK_LEFT) & 0x8000) g_freeYaw -= 1.4f;
        if (GetAsyncKeyState(VK_UP) & 0x8000) g_freePitch -= 1.1f;
        if (GetAsyncKeyState(VK_DOWN) & 0x8000) g_freePitch += 1.1f;
        g_freePitch = std::clamp(g_freePitch, -89.9f, 89.9f);
        if (!g_bodyLocked) {
            g_bodyYaw = snapshot.self.yaw;
            g_bodyPitch = snapshot.self.pitch;
            g_bodyLocked = true;
        } else {
            float dyaw = snapshot.self.yaw - g_bodyYaw;
            while (dyaw > 180.0f) dyaw -= 360.0f;
            while (dyaw < -180.0f) dyaw += 360.0f;
            g_freeYaw += dyaw;
            g_freePitch = std::clamp(g_freePitch + (snapshot.self.pitch - g_bodyPitch), -89.9f, 89.9f);
            g_bodyYaw = snapshot.self.yaw;
            g_bodyPitch = snapshot.self.pitch;
        }
        if (settings.freecamClamp) {
            const double dx = g_freePosition.x - snapshot.self.x;
            const double dy = g_freePosition.y - (snapshot.self.y + 1.5);
            const double dz = g_freePosition.z - snapshot.self.z;
            const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 64.0) {
                const double k = 64.0 / dist;
                g_freePosition = Vec3{snapshot.self.x + dx * k, snapshot.self.y + 1.5 + dy * k, snapshot.self.z + dz * k};
            }
        }
    }

    env->CallVoidMethod(g_camEntity, g_mSetPos, g_freePosition.x, g_freePosition.y, g_freePosition.z);
    env->CallVoidMethod(g_camEntity, g_mSetYaw, g_freeYaw);
    env->CallVoidMethod(g_camEntity, g_mSetPitch, g_freePitch);
    env->ExceptionClear();
    if (g_fCameraEntity) env->SetObjectField(mcObj, g_fCameraEntity, g_camEntity);

    // Freeze the body so WASD does not walk the player under the camera.
    if (gids.fOptions && g_mSetPressed) {
        jobject opts = env->GetObjectField(mcObj, gids.fOptions);
        if (opts) {
            for (jfieldID f : g_fKeys) {
                if (!f) continue;
                jobject kb = env->GetObjectField(opts, f);
                if (kb) { env->CallVoidMethod(kb, g_mSetPressed, JNI_FALSE); env->DeleteLocalRef(kb); }
            }
            env->DeleteLocalRef(opts);
        }
        env->ExceptionClear();
    }

    snapshot.camera.x = g_freePosition.x;
    snapshot.camera.y = g_freePosition.y;
    snapshot.camera.z = g_freePosition.z;
    snapshot.camera.yaw = g_freeYaw;
    snapshot.camera.pitch = g_freePitch;
}

// ------------------------------------------------------------- auto totem
bool stackIsTotem(JNIEnv* env, jobject stack) {
    const Game::Ids& ids = game().ids();
    if (!stack || !ids.fTotem || !ids.itemIsEmpty || !ids.itemGetItem) {
        return false;
    }
    if (env->CallBooleanMethod(stack, ids.itemIsEmpty) == JNI_TRUE) {
        return false;
    }
    jobject item = env->CallObjectMethod(stack, ids.itemGetItem);
    if (!item) {
        return false;
    }
    jobject totem = env->GetStaticObjectField(ids.itemsClass, ids.fTotem);
    const bool isTotem = totem && env->IsSameObject(item, totem);
    if (totem) env->DeleteLocalRef(totem);
    env->DeleteLocalRef(item);
    return isTotem;
}

void updateAutoTotem(JNIEnv* env) {
    client::Settings& settings = client::settings();
    if (!settings.autoTotemEnabled || !env) {
        return;
    }
    const Snapshot& snapshot = game().snapshot();
    const Game::Ids& ids = game().ids();
    if (!snapshot.inWorld || !ids.fTotem || snapshot.self.health > settings.autoTotemHealth) {
        return;
    }
    if (snapshot.tick - g_lastTotemTick < static_cast<uint64_t>(std::max(1, settings.autoTotemDelay))) {
        return;
    }

    VP_JNI_PUSH(env, 64);
    jobject player = game().currentPlayer(env);

    // clickSlot below targets the player's own inventory screen (sync id 0).
    // With a chest or other container open the server expects clicks for that
    // container instead, so wait until it is closed.
    static jfieldID currentHandler = java().field(ids.playerClass, kFieldCurrentScreenHandler);
    static jfieldID playerHandler = java().field(ids.playerClass, kFieldPlayerScreenHandler);
    if (player && currentHandler && playerHandler) {
        jobject open = env->GetObjectField(player, currentHandler);
        jobject own = env->GetObjectField(player, playerHandler);
        const bool containerOpen = open && !env->IsSameObject(open, own);
        if (containerOpen) {
            g_lastTotemState = "waiting - container open";
            VP_JNI_POP(env, nullptr);
            return;
        }
    }

    if (player && ids.getOffHand && ids.getInventory && ids.clickSlot) {
        jobject offhand = env->CallObjectMethod(player, ids.getOffHand);
        const bool hasTotem = stackIsTotem(env, offhand);
        if (offhand) env->DeleteLocalRef(offhand);

        if (!hasTotem) {
            jobject inventory = env->CallObjectMethod(player, ids.getInventory);
            if (inventory) {
                jobject main = env->GetObjectField(inventory, ids.fInventoryMain);
                if (main) {
                    const jint size = env->CallIntMethod(main, ids.listSize);
                    int slot = -1;
                    for (jint i = 0; i < size && i < 36; ++i) {
                        jobject stack = env->CallObjectMethod(main, ids.listGet, i);
                        const bool isTotem = stackIsTotem(env, stack);
                        if (stack) env->DeleteLocalRef(stack);
                        if (isTotem) {
                            slot = i;
                            break;
                        }
                    }

                    if (slot >= 0) {
                        jobject action = env->GetStaticObjectField(ids.slotActionClass, ids.fSlotSwap);
                        jobject interaction = game().currentInteraction(env);
                        if (action && interaction) {
                            const jint handlerSlot = slot < 9 ? 36 + slot : slot;
                            env->CallObjectMethod(interaction, ids.clickSlot, 0, handlerSlot, 40, action, player);
                            java().check("InteractionManager.clickSlot(SWAP)");
                            g_lastTotemTick = snapshot.tick;
                            g_lastTotemState = "swapped totem to offhand";
                        }
                        if (action) env->DeleteLocalRef(action);
                        if (interaction) env->DeleteLocalRef(interaction);
                    } else {
                        g_lastTotemState = "no totem in inventory";
                        g_lastTotemTick = snapshot.tick;
                    }
                    env->DeleteLocalRef(main);
                }
                env->DeleteLocalRef(inventory);
            }
        } else {
            g_lastTotemState = "holding totem";
        }
    }
    VP_JNI_POP(env, nullptr);
}

// ---------------------------------------------------------------- afk farm
void setKeyPressed(JNIEnv* env, jfieldID keyField, bool pressed) {
    const Game::Ids& ids = game().ids();
    if (!env || !keyField || !ids.keySetPressed || !ids.fOptions) {
        return;
    }
    jobject options = env->GetObjectField(game().mcObject(), ids.fOptions);
    if (!options) {
        return;
    }
    jobject key = env->GetObjectField(options, keyField);
    if (key) {
        env->CallVoidMethod(key, ids.keySetPressed, pressed ? JNI_TRUE : JNI_FALSE);
        env->DeleteLocalRef(key);
    }
    env->DeleteLocalRef(options);
}

void updateAfkFarm(JNIEnv* env) {
    client::Settings& settings = client::settings();
    if (!env) {
        return;
    }
    const Game::Ids& ids = game().ids();
    const Snapshot& snapshot = game().snapshot();

    if (!settings.afkEnabled) {
        if (g_forwardHeld) {
            setKeyPressed(env, ids.fForwardKey, false);
            g_forwardHeld = false;
        }
        return;
    }
    if (!snapshot.inWorld) {
        return;
    }

    VP_JNI_PUSH(env, 32);
    jobject player = game().currentPlayer(env);
    if (!player) {
        VP_JNI_POP(env, nullptr);
        return;
    }

    const uint64_t tick = snapshot.tick;
    const int interval = std::max(5, settings.afkSwingInterval);

    if (tick - g_lastSwingTick >= static_cast<uint64_t>(interval) && ids.swingHand && ids.handClass) {
        jobject mainHand = env->GetStaticObjectField(ids.handClass, java().field(ids.handClass, kHandMainHand));
        if (mainHand) {
            env->CallVoidMethod(player, ids.swingHand, mainHand);
            java().check("LivingEntity.swingHand");
            env->DeleteLocalRef(mainHand);
            g_lastSwingTick = tick;
        }
    }

    if (settings.afkJitter && tick - g_lastJitterTick > 27 && ids.setYaw) {
        const float jitter = static_cast<float>((tick % 7) - 3) * 1.7f;
        env->CallVoidMethod(player, ids.setYaw, snapshot.self.yaw + jitter);
        java().check("Entity.setYaw");
        g_lastJitterTick = tick;
    }

    if (settings.afkJump && tick - g_lastJumpTick > 23 && ids.jump) {
        env->CallVoidMethod(player, ids.jump);
        java().check("LivingEntity.jump");
        g_lastJumpTick = tick;
    }

    if (settings.afkForward != g_forwardHeld) {
        setKeyPressed(env, ids.fForwardKey, settings.afkForward);
        g_forwardHeld = settings.afkForward;
    }

    env->DeleteLocalRef(player);
    VP_JNI_POP(env, nullptr);
}

} // namespace

// ================================================================ modules
// Thin Module subclasses over the feature code above. Each one only says which
// lifecycle hooks it uses; ModuleManager decides when they run.
namespace {

using client::Category;
using client::Module;
using client::ModuleManager;

void sliderF(const char* id, float* value, float min, float max, const char* format) {
    ImGui::SliderFloat(id, value, min, max, format);
}
void sliderI(const char* id, int* value, int min, int max, const char* format) {
    ImGui::SliderInt(id, value, min, max, format);
}
void note(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kTextFaint));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

// ------------------------------------------------------------------ combat
class AutoTotem final : public Module {
public:
    AutoTotem()
        : Module("AutoTotem", "Keeps a totem in the offhand", Category::Combat, &client::settings().autoTotemEnabled) {}
    void onTick(JNIEnv* env) override { updateAutoTotem(env); }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        client::Settings& s = client::settings();
        sliderI("##delay", &s.autoTotemDelay, 1, 20, "cooldown %d ticks");
        sliderF("##hp", &s.autoTotemHealth, 1.0f, 20.0f, "below %.0f hp");
        note(g_lastTotemState.c_str());
    }
};

// ------------------------------------------------------------------ player
class AutoTool final : public Module {
public:
    AutoTool()
        : Module("AutoTool", "Switches to the fastest hotbar tool while mining", Category::Player,
                 &client::settings().autoToolEnabled) {}
    void onTick(JNIEnv* env) override { world::tickAutoTool(env); }
    void onDisable(JNIEnv*) override { world::resetAutoTool(); }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        client::Settings& s = client::settings();
        sliderI("##delay", &s.autoToolDelay, 0, 10, "switch after %d ticks");
        ImGui::Checkbox("Switch back", &s.autoToolSwitchBack);
    }
};

class FastPlace final : public Module {
public:
    FastPlace()
        : Module("FastPlace", "Place or use once per tick while held", Category::Player,
                 &client::settings().fastPlaceEnabled) {}
    void onTick(JNIEnv* env) override { world::tickFastPlace(env); }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        sliderI("##interval", &client::settings().fastPlaceInterval, 1, 4, "use every %d ticks");
        note("1 = every tick, 4 = vanilla");
    }
};

class AntiAfk final : public Module {
public:
    AntiAfk()
        : Module("AntiAFK", "Swings, micro-rotates and hops to stay active", Category::Player,
                 &client::settings().afkEnabled) {}
    void onTick(JNIEnv* env) override { updateAfkFarm(env); }
    void onDisable(JNIEnv* env) override {
        if (g_forwardHeld) {
            setKeyPressed(env, game().ids().fForwardKey, false);
            g_forwardHeld = false;
        }
    }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        client::Settings& s = client::settings();
        sliderI("##swing", &s.afkSwingInterval, 5, 200, "swing every %d t");
        ImGui::Checkbox("Look jitter", &s.afkJitter);
        ImGui::Checkbox("Hop", &s.afkJump);
        ImGui::Checkbox("Hold forward", &s.afkForward);
    }
};

// ------------------------------------------------------------------ render
class Esp final : public Module {
public:
    Esp() : Module("ESP", "Player boxes, health, names and tracers", Category::Render, &client::settings().espEnabled) {}
    void onRender3D(ImDrawList* drawList, ImVec2 display) override {
        drawPlayerBoxes(drawList, display);
        drawItemMarkers(drawList, display);
    }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        client::Settings& s = client::settings();
        ImGui::Checkbox("Players", &s.espPlayers);
        ImGui::Checkbox("Dropped items", &s.espItems);
        ImGui::Checkbox("Boxes", &s.espBoxes);
        ImGui::Checkbox("Tracers", &s.espTracers);
        ImGui::Checkbox("Health", &s.espHealth);
        ImGui::Checkbox("Names", &s.espNames);
        ImGui::Checkbox("Distance", &s.espDistance);
        ImGui::Checkbox("Through walls", &s.espThroughWalls);
        sliderF("##range", &s.espMaxDistance, 16.0f, 512.0f, "range %.0f m");
        sliderF("##width", &s.espBoxWidth, 0.5f, 2.0f, "width %.2fx");
    }
};

class ItemFinder final : public Module {
public:
    ItemFinder()
        : Module("ItemFinder", "Finds filtered items: drops, containers, frames, stands", Category::Render,
                 &client::settings().finderEnabled) {}
    void onTick(JNIEnv* env) override { finder::tick(env); }
    void onFrame(JNIEnv*) override { finder::frame(); }
    void onRender3D(ImDrawList* drawList, ImVec2 display) override { finder::draw(drawList, display); }
    void onDisable(JNIEnv*) override { finder::clear(); }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        client::Settings& s = client::settings();
        ImGui::PushItemWidth(-1.0f);
        ImGui::InputTextWithHint("##filter", "diamond, elytra ...", s.finderFilter, sizeof(s.finderFilter));
        ImGui::PopItemWidth();
        ImGui::Checkbox("Dropped", &s.finderDropped);
        ImGui::Checkbox("Containers", &s.finderContainers);
        ImGui::Checkbox("Shulkers & ender chests", &s.finderStorage);
        ImGui::Checkbox("Item frames", &s.finderFrames);
        ImGui::Checkbox("Armor stands", &s.finderStands);
        ImGui::Checkbox("Boxes", &s.finderBoxes);
        ImGui::Checkbox("Tracers", &s.finderTracers);
        ImGui::Checkbox("Beams", &s.finderBeams);
        ImGui::Checkbox("List panel", &s.finderPanel);
        sliderF("##range", &s.finderMaxDistance, 16.0f, 256.0f, "range %.0f m");
        char line[64];
        const size_t count = finderEntries().size();
        snprintf(line, sizeof(line), "%d match%s in range", static_cast<int>(count), count == 1 ? "" : "es");
        note(line);
    }
};

class Freecam final : public Module {
public:
    Freecam()
        : Module("Freecam", "Detached camera for recording", Category::Render, &client::settings().freecamEnabled) {}
    void onFrame(JNIEnv* env) override { updateFreecam(env); }
    void onDisable(JNIEnv* env) override { releaseFreecam(env); }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        sliderF("##speed", &client::settings().freecamSpeed, 0.2f, 5.0f, "speed %.2fx");
        ImGui::Checkbox("Stay near body", &client::settings().freecamClamp);
        note("mouse to look, WASD to fly, SPACE/SHIFT for height");
    }
};

class NameProtect final : public Module {
public:
    NameProtect()
        : Module("NameProtect", "Covers nametags for streaming", Category::Render,
                 &client::settings().nameHiderEnabled) {}
    void onRender3D(ImDrawList* drawList, ImVec2) override { drawNameCensors(drawList); }
    bool hasSettings() const override { return true; }
    void drawSettings() override { ImGui::Checkbox("Hide my name", &client::settings().nameHiderOwnName); }
};

// ------------------------------------------------------------------- world
class Scaffold final : public Module {
public:
    Scaffold()
        : Module("Scaffold", "Places the held block under your feet", Category::World,
                 &client::settings().scaffoldEnabled) {}
    void onTick(JNIEnv* env) override { world::tickScaffold(env); }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        ImGui::Checkbox("Swing hand", &client::settings().scaffoldSwing);
        note("one block per tick, using your real view");
    }
};

// ---------------------------------------------------------------- movement
// Single player only (singlePlayerOnly): the server lock never lets it run on a
// remote server, allowlisted or not. Sets the local player's vertical velocity
// at the start of each tick - up while jump is held, down while sneak is held,
// zero (hover) otherwise - and leaves horizontal movement to vanilla.
class Flight final : public Module {
public:
    Flight()
        : Module("Flight", "Hover; jump / sneak to rise and sink", Category::Movement,
                 &client::settings().flightEnabled) {}
    // (no longer gates anything)

    void onTick(JNIEnv* env) override {
        const Game::Ids& ids = game().ids();
        static jmethodID getVelocity = java().method(ids.entityClass, kEntityGetVelocity);
        static jmethodID setVelocity = java().method(ids.entityClass, kEntitySetVelocity);
        static jmethodID isPressed = java().method(ids.keyBindingClass, kKeyBindingIsPressed);
        if (!env || !getVelocity || !setVelocity || !isPressed || !ids.fOptions || !ids.fJumpKey || !ids.fSneakKey) {
            return;
        }
        VP_JNI_PUSH(env, 16);
        jobject player = game().currentPlayer(env);
        jobject velocity = player ? env->CallObjectMethod(player, getVelocity) : nullptr;
        jobject options = env->GetObjectField(game().mcObject(), ids.fOptions);
        jobject jump = options ? env->GetObjectField(options, ids.fJumpKey) : nullptr;
        jobject sneak = options ? env->GetObjectField(options, ids.fSneakKey) : nullptr;
        if (!env->ExceptionCheck() && velocity && jump && sneak) {
            const double vx = env->GetDoubleField(velocity, ids.vecX);
            const double vz = env->GetDoubleField(velocity, ids.vecZ);
            const bool up = env->CallBooleanMethod(jump, isPressed) == JNI_TRUE;
            const bool down = env->CallBooleanMethod(sneak, isPressed) == JNI_TRUE;
            const double speed = client::settings().flightSpeed;
            const double vy = up == down ? 0.0 : (up ? speed : -speed);
            env->CallVoidMethod(player, setVelocity, vx, vy, vz);
        }
        java().check("Flight");
        VP_JNI_POP(env, nullptr);
    }

    bool hasSettings() const override { return true; }
    void drawSettings() override {
        sliderF("##vspeed", &client::settings().flightSpeed, 0.1f, 1.5f, "vertical %.2f b/t");
        note("runs everywhere - expect setbacks on strict anticheats");
    }
};

// ---------------------------------------------------------------- movement
// NoFall claims ground while descending, so the server clears its own fall
// distance before any damage is applied. Client-side flag only, nothing moves.
class NoFall final : public Module {
public:
    NoFall()
        : Module("NoFall", "Cancels fall damage", Category::Movement, &client::settings().nofallEnabled) {}
    void onTick(JNIEnv* env) override { world::tickNoFall(env); }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        client::Settings& s = client::settings();
        sliderF("##minfall", &s.nofallMinFall, 1.5f, 6.0f, "from %.1f blocks");
        ImGui::Checkbox("Descending only", &s.nofallOnlyDescending);
        ImGui::Checkbox("Skip while gliding", &s.nofallGuardElytra);
        note("claims ground, never moves you");
    }
};

class MaceSmash final : public Module {
public:
    MaceSmash() : Module("MaceSmash", "Swaps to the mace and smashes on impact", Category::Combat,
                         &client::settings().maceEnabled) {}
    void onTick(JNIEnv* env) override { world::tickMaceSmash(env); }
    void onDisable(JNIEnv*) override { world::resetMaceSmash(); }
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        client::Settings& s = client::settings();
        sliderI("##slot", &s.maceSlot, 1, 9, "mace in slot %d");
        sliderF("##range", &s.maceRange, 1.5f, 6.0f, "range %.1f m");
        sliderF("##minfall", &s.maceMinFall, 1.5f, 4.0f, "from %.1f blocks");
        ImGui::Checkbox("Restore slot", &s.maceRestore);
        note("fires on the last block before impact");
    }
};

// ------------------------------------------------------------------ client
class ClickGui final : public Module {
public:
    ClickGui() : Module("ClickGUI", "Menu colours and config", Category::Client, nullptr) {}
    bool hasSettings() const override { return true; }
    void drawSettings() override {
        client::Settings& s = client::settings();
        static const char* kAccents[] = {"cherry", "petal", "oxblood", "blossom"};
        ImGui::PushItemWidth(-1.0f);
        ImGui::Combo("##accent", &s.accentIndex, kAccents, IM_ARRAYSIZE(kAccents));
        ImGui::PopItemWidth();
        sliderF("##scale", &s.menuScale, 0.6f, 1.6f, "menu scale %.2fx");
        ImGui::Checkbox("Classic menu", &s.classicMenu);

        // Server lock allowlist: your own test servers, comma separated.
        ModuleManager& manager = ModuleManager::instance();
        static char allow[256] = {};
        static bool loaded = false;
        if (!loaded) {
            snprintf(allow, sizeof(allow), "%s", manager.allowlist().c_str());
            loaded = true;
        }
        ImGui::TextUnformatted("Allowed servers");
        ImGui::PushItemWidth(-1.0f);
        if (ImGui::InputTextWithHint("##allow", "test.myserver.net, 192.168.1.20", allow, sizeof(allow))) {
            manager.setAllowlist(allow);
        }
        ImGui::PopItemWidth();
        const std::string reason = manager.lockReason();
        note(reason.empty() ? "modules unlocked here" : reason.c_str());

        if (ImGui::Button("Save config", ImVec2(-1.0f, 0.0f))) {
            client::saveConfig();
        }
        note(TickHook::instance().active() ? "timing: tick breakpoint" : "timing: render fallback");
    }
};

// The one list of modules. A new feature = a class above (or in its own file)
// plus one line here.
void registerModules() {
    ModuleManager& m = ModuleManager::instance();
    if (!m.empty()) {
        return;
    }
    m.add<AutoTotem>();
    m.add<AutoTool>();
    m.add<FastPlace>();
    m.add<Esp>();
    m.add<ItemFinder>();
    m.add<Freecam>();
    m.add<NameProtect>();
    m.add<SchematicVisualizer>();
    m.add<BlockEsp>();
    m.add<XRay>();
    m.add<BaseFinder>();
    m.add<KillAura>();
    m.add<AimAssist>();
    m.add<Reach>();
    m.add<SpearMacro>();
    m.add<AutoArmor>();
    m.add<LightFinder>();
    m.add<SpawnerFinder>();
    m.add<AmethystFinder>();
    m.add<SignFinder>();
    m.add<TrackerFinder>();
    m.add<Scaffold>();
    m.add<Flight>();
    m.add<NoFall>();
    m.add<MaceSmash>();
    m.add<ClickGui>();
    vp::logf("[modules] %d registered", static_cast<int>(m.all().size()));
}

// Single player, or the address of the server being played on. Fails closed:
// anything that cannot be read leaves `known` false, which locks every module.
client::ServerContext readServerContext(JNIEnv* env) {
    client::ServerContext context;
    const Game::Ids& ids = game().ids();
    static jmethodID isSinglePlayer = java().method(ids.mcClass, kIsInSingleplayer);
    static jmethodID currentEntry = java().method(ids.mcClass, kGetCurrentServerEntry);
    static jfieldID address = nullptr;
    if (!address) {
        address = java().field(java().findClass(kServerInfo), kServerInfoAddress);  // loads with the server list
    }
    if (!env || !game().mcObject() || !isSinglePlayer || !currentEntry) {
        return context;
    }

    const bool singlePlayer = env->CallBooleanMethod(game().mcObject(), isSinglePlayer) == JNI_TRUE;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return context;
    }
    if (!singlePlayer) {
        jobject entry = env->CallObjectMethod(game().mcObject(), currentEntry);
        if (env->ExceptionCheck() || !entry || !address) {
            env->ExceptionClear();
            if (entry) env->DeleteLocalRef(entry);
            return context;
        }
        auto* text = static_cast<jstring>(env->GetObjectField(entry, address));
        context.address = JavaVm::toString(text);
        if (text) env->DeleteLocalRef(text);
        env->DeleteLocalRef(entry);
    }
    context.singlePlayer = singlePlayer;
    context.known = true;
    return context;
}

bool gameScreenOpen(JNIEnv* env);
bool gameScreenOpenForCursor(JNIEnv* env) { return gameScreenOpen(env); }

// The menu needs a free pointer. Minecraft keeps the cursor captured (hidden and
// pinned to the centre) while playing, so it is released while the menu is open
// and captured again when it closes - unless a game screen took over meanwhile.
void syncMenuCursor(JNIEnv* env, bool menuOpen) {
    static bool releasedByUs = false;
    const Game::Ids& ids = game().ids();
    static jfieldID mouseField = java().field(ids.mcClass, kFieldMouse);
    static jclass mouseClass = java().findClass(kMouse);
    static jmethodID isLocked = java().method(mouseClass, kMouseIsCursorLocked);
    static jmethodID lock = java().method(mouseClass, kMouseLockCursor);
    static jmethodID unlock = java().method(mouseClass, kMouseUnlockCursor);
    if (!env || !mouseField || !isLocked || !lock || !unlock || !game().mcObject()) {
        return;
    }
    jobject mouse = env->GetObjectField(game().mcObject(), mouseField);
    if (!mouse) {
        return;
    }
    const bool locked = env->CallBooleanMethod(mouse, isLocked) == JNI_TRUE;
    if (menuOpen && locked) {
        env->CallVoidMethod(mouse, unlock);
        releasedByUs = true;
    } else if (!menuOpen && releasedByUs) {
        releasedByUs = false;
        if (!locked && !gameScreenOpenForCursor(env)) {
            env->CallVoidMethod(mouse, lock);
        }
    }
    java().check("Mouse cursor");
    env->DeleteLocalRef(mouse);
}

// Keybinds stay quiet while chat, an inventory or any other game screen is open.
bool gameScreenOpen(JNIEnv* env) {
    static jfieldID field = java().field(game().ids().mcClass, kFieldCurrentScreen);
    if (!env || !field || !game().mcObject()) {
        return false;
    }
    jobject screen = env->GetObjectField(game().mcObject(), field);
    const bool open = screen != nullptr;
    if (screen) env->DeleteLocalRef(screen);
    return open;
}

} // namespace

void initializeGraphics() {
    g_depthReady = g_depth.init();
    vp::logf("[features] depth occlusion %s", g_depthReady ? "ready" : "unavailable");
}

void onTick(JNIEnv* env) {
    registerModules();
    game().onTick(env);
    const bool inWorld = game().snapshot().inWorld;
    ModuleManager::instance().setServerContext(inWorld ? readServerContext(env) : client::ServerContext{});
    if (inWorld) rotations::begin(env);
    ModuleManager::instance().onTick(env, inWorld, inWorld && !gameScreenOpen(env));
    if (inWorld) rotations::end(env, !client::settings().killAuraVisible);
}

void onRenderFallback(JNIEnv* env) {
    if (!env || !game().available()) {
        return;
    }
    static jfieldID ageField = java().field(game().ids().entityClass, kEntityAge);
    static jint lastAge = -1;

    jobject player = game().currentPlayer(env);
    if (!player || !ageField) {
        if (player) env->DeleteLocalRef(player);
        lastAge = -1;
        if (!ageField) {
            onTick(env);  // no tick counter available: old per-frame behaviour
        } else {
            game().onTick(env);  // out of world: just keeps the snapshot cleared
        }
        return;
    }
    const jint age = env->GetIntField(player, ageField);
    env->DeleteLocalRef(player);
    if (age == lastAge) {
        return;  // still inside the same game tick
    }
    lastAge = age;
    onTick(env);
}

void onFrame(JNIEnv* env, float deltaTime, int screenWidth, int screenHeight) {
    (void)deltaTime;
    g_screenWidth = static_cast<float>(screenWidth);
    g_screenHeight = static_cast<float>(screenHeight);

    registerModules();
    if (game().snapshot().inWorld) {
        const bool uiVisible = client::settings().menuVisible || client::settings().profilerVisible;
        syncMenuCursor(env, uiVisible);
    }
    // Before the projection: freecam moves the camera this frame.
    ModuleManager::instance().onFrame(env, game().snapshot().inWorld);

    const CameraState& camera = game().snapshot().camera;
    g_cameraPos = Vec3{camera.x, camera.y, camera.z};
    if (camera.valid && screenHeight > 0) {
        const float aspect = static_cast<float>(screenWidth) / static_cast<float>(screenHeight);
        const Mat4 projection =
            mat4Perspective(static_cast<float>(camera.fov * kPi / 180.0), aspect, 0.05f, 1024.0f);
        const Vec3 direction = viewDirection(camera.yaw, camera.pitch);
        const Mat4 view = mat4LookAt(g_cameraPos, g_cameraPos + direction, Vec3{0.0, 1.0, 0.0});
        g_viewProjection = mat4Multiply(projection, view);
        g_projectionValid = true;
    } else {
        g_projectionValid = false;
    }

    const Snapshot& snapshot = game().snapshot();
    // Never bind a name the driver does not know as a texture.
    if (g_depthReady && snapshot.depthTexture != 0 && glIsTexture(snapshot.depthTexture) == GL_TRUE) {
        g_depth.capture(snapshot.depthTexture, snapshot.framebufferWidth, screenHeight);
    }
}

void drawOverlay(ImDrawList* drawList, ImVec2 display) {
    ModuleManager::instance().onRender3D(drawList, display, game().snapshot().inWorld);
}

bool worldToScreen(const Vec3& world, ImVec2& out, float& ndcDepth) {
    if (!g_projectionValid) {
        return false;
    }
    Vec2 projected{};
    float depth = 0.0f;
    if (!projectPoint(g_viewProjection, world, g_screenWidth, g_screenHeight, projected, depth)) {
        return false;
    }
    out = ImVec2(projected.x, projected.y);
    ndcDepth = depth;
    return true;
}

bool tracerEnd(const Vec3& world, ImVec2& out) {
    if (!g_projectionValid) {
        return false;
    }
    const Mat4& m = g_viewProjection;
    const float x = static_cast<float>(world.x);
    const float y = static_cast<float>(world.y);
    const float z = static_cast<float>(world.z);
    const float cx = m.m[0] * x + m.m[4] * y + m.m[8] * z + m.m[12];
    const float cy = m.m[1] * x + m.m[5] * y + m.m[9] * z + m.m[13];
    const float cw = m.m[3] * x + m.m[7] * y + m.m[11] * z + m.m[15];
    const float halfW = g_screenWidth * 0.5f;
    const float halfH = g_screenHeight * 0.5f;
    if (cw > 0.0001f) {
        const float nx = cx / cw;
        const float ny = cy / cw;
        if (std::fabs(nx) <= 1.0f && std::fabs(ny) <= 1.0f) {
            out = ImVec2(halfW + nx * halfW, halfH - ny * halfH);
            return true;
        }
    }
    // Off screen or behind: (cx, cy) still points the right way, so go from the
    // centre along it to the screen border.
    float dx = cx;
    float dy = cy;
    if (std::fabs(dx) < 1e-6f && std::fabs(dy) < 1e-6f) {
        dy = -1.0f;  // straight behind: point down
    }
    const float scale = 1.0f / std::max(std::fabs(dx), std::fabs(dy));
    out = ImVec2(halfW + dx * scale * halfW, halfH - dy * scale * halfH);
    return true;
}

std::vector<std::string> foundItems() {
    std::vector<std::string> lines;
    for (const FinderEntry& entry : finderEntries()) {
        char line[192];
        snprintf(line, sizeof(line), "%dx %s  ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  %s  ÃƒÆ’Ã†â€™Ãƒâ€ Ã¢â‚¬â„¢ÃƒÆ’Ã‚Â¢ÃƒÂ¢Ã¢â‚¬Å¡Ã‚Â¬Ãƒâ€¦Ã‚Â¡ÃƒÆ’Ã†â€™ÃƒÂ¢Ã¢â€šÂ¬Ã…Â¡ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â·  %.0fm", entry.count, entry.name.c_str(),
                 findSourceLabel(entry.source), entry.distance);
        lines.emplace_back(line);
        if (lines.size() >= 8) {
            break;
        }
    }
    return lines;
}

std::vector<std::string> activeModules() {
    std::vector<std::string> names;
    for (const client::Module* module : client::ModuleManager::instance().all()) {
        if (client::ModuleManager::instance().active(*module)) names.emplace_back(module->name());
    }
    return names;
}

Status status() {
    Status result;
    result.tickHook = TickHook::instance().active();
    result.cameraOverride = TickHook::instance().cameraControlAvailable();
    result.depthSampler = g_depthReady && g_depth.valid();
    result.freecamActive = client::settings().freecamEnabled && game().snapshot().inWorld;
    result.cameraOverride = TickHook::instance().cameraControlAvailable();
    result.players = static_cast<int>(game().snapshot().players.size());
    result.items = static_cast<int>(game().snapshot().items.size());
    result.tps = TickHook::instance().ticksPerSecond();
    result.totemState = g_lastTotemState;
    return result;
}

} // namespace vp::features

