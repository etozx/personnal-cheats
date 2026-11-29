// AutoTool, FastPlace and Scaffold.
//
// None of these builds a packet. They call the same client methods a player's
// input would (setSelectedSlot, interactBlock) or change client-side state the
// vanilla tick reads (itemUseCooldown), so whatever reaches the server is a
// packet vanilla already sends, sent by vanilla code during this tick.

#include "client/features/world_modules.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "shared/log.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vp::features::world {
namespace {

using namespace vp::mc;

struct Ids {
    jfieldID itemUseCooldown = nullptr;
    jfieldID breakingBlock = nullptr;
    jfieldID breakingPos = nullptr;
    jmethodID interactBlock = nullptr;
    jmethodID getBlockState = nullptr;
    jmethodID isReplaceable = nullptr;
    jmethodID miningSpeed = nullptr;
    jmethodID setSelectedSlot = nullptr;
    jmethodID getSelectedSlot = nullptr;
    jclass blockPos = nullptr;
    jmethodID ofFloored = nullptr;
    jclass vec3d = nullptr;
    jmethodID vec3dCtor = nullptr;
    jclass blockHit = nullptr;
    jmethodID blockHitCtor = nullptr;
    jclass blockItem = nullptr;
    jobject mainHand = nullptr;
    jobject dir[6] = {};  // DOWN, UP, NORTH, SOUTH, WEST, EAST
    jfieldID currentHandler = nullptr;
    jfieldID playerHandler = nullptr;
    jfieldID onGroundField = nullptr;
    jfieldID fallDistance = nullptr;
    jmethodID velocity = nullptr;
    bool resolved = false;
};

Ids g;

enum Dir { kDown, kUp, kNorth, kSouth, kWest, kEast };

bool failed(JNIEnv* env) {
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        return true;
    }
    return false;
}

jobject staticGlobal(JNIEnv* env, jclass cls, const FieldSpec& spec) {
    jfieldID field = cls ? java().field(cls, spec) : nullptr;
    if (!field) {
        return nullptr;
    }
    jobject local = env->GetStaticObjectField(cls, field);
    if (failed(env) || !local) {
        return nullptr;
    }
    jobject global = env->NewGlobalRef(local);
    env->DeleteLocalRef(local);
    return global;
}

bool resolve(JNIEnv* env) {
    if (g.resolved) {
        return true;
    }
    static uint64_t nextTry = 0;
    const uint64_t tick = game().snapshot().tick;
    if (tick < nextTry) {
        return false;
    }
    nextTry = tick + 100;

    JavaVm& j = java();
    const Game::Ids& ids = game().ids();
    g.itemUseCooldown = j.field(ids.mcClass, kFieldItemUseCooldown);
    g.breakingBlock = j.field(ids.interactionClass, kFieldBreakingBlock);
    g.breakingPos = j.field(ids.interactionClass, kFieldCurrentBreakingPos);
    g.interactBlock = j.method(ids.interactionClass, kInteractBlock);
    g.getBlockState = j.method(j.findClass(kBlockView), kGetBlockState);
    g.isReplaceable = j.method(j.findClass(kBlockState), kStateIsReplaceable);
    g.miningSpeed = j.method(ids.itemStackClass, kMiningSpeed);
    g.setSelectedSlot = j.method(ids.inventoryClass, kSetSelectedSlot);
    g.getSelectedSlot = j.method(ids.inventoryClass, kGetSelectedSlot);
    g.blockPos = j.findClass(kBlockPos);
    g.ofFloored = j.method(g.blockPos, kBlockPosOfFloored);  // static; JVMTI ids work for static calls
    g.vec3d = ids.vecClass;
    g.vec3dCtor = g.vec3d ? env->GetMethodID(g.vec3d, "<init>", "(DDD)V") : nullptr;
    env->ExceptionClear();
    g.blockHit = j.findClass(kBlockHitResult);
    g.blockHitCtor = j.method(g.blockHit, kBlockHitResultCtor);
    g.blockItem = j.findClass(kBlockItem);
    if (!g.mainHand) {
        g.mainHand = staticGlobal(env, ids.handClass, kHandMainHand);
    }
    if (!g.dir[0]) {
        jclass direction = j.findClass(kDirection);
        const FieldSpec* specs[6] = {&kDirDown, &kDirUp, &kDirNorth, &kDirSouth, &kDirWest, &kDirEast};
        for (int i = 0; i < 6; ++i) {
            g.dir[i] = staticGlobal(env, direction, *specs[i]);
        }
    }
    g.currentHandler = j.field(ids.playerClass, kFieldCurrentScreenHandler);
    g.playerHandler = j.field(ids.playerClass, kFieldPlayerScreenHandler);

    g.onGroundField = j.field(ids.entityClass, kFieldOnGround);
    g.fallDistance = j.field(ids.entityClass, kFieldFallDistance);
    g.velocity = j.method(ids.entityClass, kEntityGetVelocity);
    bool dirs = true;
    for (jobject d : g.dir) dirs = dirs && d;
    // Minimum NoFall needs. The other world modules (FastPlace, AutoTool,
    // Scaffold, MaceSmash) guard their own deps at call time, so a missing
    // id in one shouldn't disable all of them.
    g.resolved = g.onGroundField && g.fallDistance && g.velocity;
    const bool full = g.resolved && g.itemUseCooldown && g.breakingBlock && g.breakingPos && g.interactBlock &&
                      g.getBlockState && g.isReplaceable && g.miningSpeed && g.setSelectedSlot && g.getSelectedSlot &&
                      g.ofFloored && g.vec3dCtor && g.blockHitCtor && g.blockItem && g.mainHand && dirs &&
                      ids.listGet && ids.fInventoryMain && ids.getInventory && ids.getMainHand && ids.itemGetItem;
    vp::logf("[world] modules %s", full ? "resolved" : (g.resolved ? "partial, NoFall only" : "incomplete, retrying"));
    return g.resolved;
}

bool containerOpen(JNIEnv* env, jobject player) {
    if (!g.currentHandler || !g.playerHandler) {
        return false;
    }
    jobject open = env->GetObjectField(player, g.currentHandler);
    jobject own = env->GetObjectField(player, g.playerHandler);
    const bool result = open && !env->IsSameObject(open, own);
    if (open) env->DeleteLocalRef(open);
    if (own) env->DeleteLocalRef(own);
    return result;
}

jobject blockPosAt(JNIEnv* env, double x, double y, double z) {
    jobject pos = env->CallStaticObjectMethod(g.blockPos, g.ofFloored, x, y, z);
    return failed(env) ? nullptr : pos;
}

bool replaceable(JNIEnv* env, jobject world, jobject pos) {
    jobject state = env->CallObjectMethod(world, g.getBlockState, pos);
    if (failed(env) || !state) {
        return false;
    }
    const bool result = env->CallBooleanMethod(state, g.isReplaceable) == JNI_TRUE;
    env->DeleteLocalRef(state);
    return !failed(env) && result;
}

// ---------------------------------------------------------------- FastPlace
void fastPlace(JNIEnv* env) {
    // Vanilla sets itemUseCooldown to 4 after each use, decrements it early in
    // the tick and uses again once it reads 0. Capping it at N here gives one
    // use every N ticks while the key is held: 1 = every tick, 4 = vanilla.
    const int interval = std::clamp(client::settings().fastPlaceInterval, 1, 4);
    const jobject mc = game().mcObject();
    if (env->GetIntField(mc, g.itemUseCooldown) > interval) {
        env->SetIntField(mc, g.itemUseCooldown, interval);
    }
}

// ----------------------------------------------------------------- AutoTool
int g_slotBeforeBreak = -1;
uint64_t g_breakStartTick = 0;
bool g_wasBreaking = false;

void autoTool(JNIEnv* env, jobject player, jobject world) {
    const client::Settings& s = client::settings();
    const Game::Ids& ids = game().ids();
    jobject interaction = game().currentInteraction(env);
    if (!interaction) {
        return;
    }
    jobject inventory = env->CallObjectMethod(player, ids.getInventory);
    if (failed(env) || !inventory) {
        env->DeleteLocalRef(interaction);
        return;
    }
    const bool breaking = env->GetBooleanField(interaction, g.breakingBlock) == JNI_TRUE;
    const jint current = env->CallIntMethod(inventory, g.getSelectedSlot);

    const uint64_t tick = game().snapshot().tick;
    if (breaking && !g_wasBreaking) {
        g_breakStartTick = tick;  // a new block started: the delay counts from here
    }
    g_wasBreaking = breaking;
    const bool delayPassed = tick - g_breakStartTick >= static_cast<uint64_t>(std::max(0, s.autoToolDelay));

    if (!breaking) {
        if (s.autoToolSwitchBack && g_slotBeforeBreak >= 0 && g_slotBeforeBreak != current) {
            env->CallVoidMethod(inventory, g.setSelectedSlot, g_slotBeforeBreak);
            failed(env);
        }
        g_slotBeforeBreak = -1;
    } else {
        jobject pos = env->GetObjectField(interaction, g.breakingPos);
        jobject state = pos ? env->CallObjectMethod(world, g.getBlockState, pos) : nullptr;
        jobject main = env->GetObjectField(inventory, ids.fInventoryMain);
        if (!failed(env) && state && main) {
            int best = current;
            float bestSpeed = -1.0f;
            for (jint slot = 0; slot < 9; ++slot) {
                jobject stack = env->CallObjectMethod(main, ids.listGet, slot);
                const float speed = stack ? env->CallFloatMethod(stack, g.miningSpeed, state) : 0.0f;
                if (stack) env->DeleteLocalRef(stack);
                if (failed(env)) break;
                // Prefer the held slot on ties so equal tools never cause a swap.
                if (speed > bestSpeed || (speed == bestSpeed && slot == current)) {
                    bestSpeed = speed;
                    best = slot;
                }
            }
            if (best != current && delayPassed) {
                if (g_slotBeforeBreak < 0) {
                    g_slotBeforeBreak = current;
                }
                // The tick's syncSelectedSlot sends the vanilla slot-change packet.
                env->CallVoidMethod(inventory, g.setSelectedSlot, best);
                failed(env);
            }
        }
        if (main) env->DeleteLocalRef(main);
        if (state) env->DeleteLocalRef(state);
        if (pos) env->DeleteLocalRef(pos);
    }
    env->DeleteLocalRef(inventory);
    env->DeleteLocalRef(interaction);
}

// ----------------------------------------------------------------- Scaffold
void scaffold(JNIEnv* env, jobject player, jobject world) {
    const Game::Ids& ids = game().ids();

    // Only with a block in the main hand.
    jobject stack = env->CallObjectMethod(player, ids.getMainHand);
    if (failed(env) || !stack) {
        return;
    }
    jobject item = env->CallObjectMethod(stack, ids.itemGetItem);
    const bool holdingBlock = !failed(env) && item && env->IsInstanceOf(item, g.blockItem) == JNI_TRUE;
    if (item) env->DeleteLocalRef(item);
    env->DeleteLocalRef(stack);
    if (!holdingBlock) {
        return;
    }

    const PlayerInfo& self = game().snapshot().self;
    const double bx = std::floor(self.x);
    const double by = std::floor(self.y - 0.5);  // block under the feet
    const double bz = std::floor(self.z);

    jobject target = blockPosAt(env, bx + 0.5, by + 0.5, bz + 0.5);
    if (!target) {
        return;
    }
    const bool needed = replaceable(env, world, target);
    env->DeleteLocalRef(target);
    if (!needed) {
        return;
    }

    // Find a solid neighbour to click against: below first, then the sides.
    // offset of the neighbour from the target, and the face of the neighbour that touches the target
    struct Option {
        int dx, dy, dz;
        Dir face;
    };
    static constexpr Option kOptions[] = {
        {0, -1, 0, kUp}, {0, 0, -1, kSouth}, {0, 0, 1, kNorth}, {-1, 0, 0, kEast}, {1, 0, 0, kWest},
    };
    for (const Option& option : kOptions) {
        const double nx = bx + option.dx;
        const double ny = by + option.dy;
        const double nz = bz + option.dz;
        jobject neighbour = blockPosAt(env, nx + 0.5, ny + 0.5, nz + 0.5);
        if (!neighbour) {
            continue;
        }
        if (replaceable(env, world, neighbour)) {
            env->DeleteLocalRef(neighbour);
            continue;
        }

        // Hit point: centre of the neighbour's face that touches the target.
        const double hx = nx + 0.5 - option.dx * 0.5;
        const double hy = ny + 0.5 - option.dy * 0.5;
        const double hz = nz + 0.5 - option.dz * 0.5;
        jobject hitPos = env->NewObject(g.vec3d, g.vec3dCtor, hx, hy, hz);
        jobject hit = hitPos ? env->NewObject(g.blockHit, g.blockHitCtor, hitPos, g.dir[option.face], neighbour,
                                              JNI_FALSE)
                             : nullptr;
        jobject interaction = game().currentInteraction(env);
        if (!failed(env) && hit && interaction) {
            jobject result = env->CallObjectMethod(interaction, g.interactBlock, player, g.mainHand, hit);
            if (!failed(env) && client::settings().scaffoldSwing && ids.swingHand) {
                env->CallVoidMethod(player, ids.swingHand, g.mainHand);
                failed(env);
            }
            if (result) env->DeleteLocalRef(result);
        }
        if (hit) env->DeleteLocalRef(hit);
        if (hitPos) env->DeleteLocalRef(hitPos);
        env->DeleteLocalRef(neighbour);
        return;  // one placement per tick at most
    }
}

// ---------------------------------------------------------------- NoFall
void noFall(JNIEnv* env, jobject player) {
    // Only the client-side onGround flag is written. The server reads that flag
    // from the position packet and clears its own fall distance whenever it is set,
    // so damage never accrues - no position, velocity or packet timing change.
    const client::Settings& s = client::settings();
    if (!g.onGroundField || !g.fallDistance || !g.velocity) {
        return;
    }
    if (env->GetBooleanField(player, g.onGroundField) == JNI_TRUE) {
        return;
    }
    const float fall = env->GetFloatField(player, g.fallDistance);
    if (fall <= s.nofallMinFall) {
        return;
    }
    jobject velocity = env->CallObjectMethod(player, g.velocity);
    if (failed(env) || !velocity) {
        return;
    }
    const Game::Ids& ids = game().ids();
    if (!ids.vecX || !ids.vecY || !ids.vecZ) {
        return;
    }
    const double vx = env->GetDoubleField(velocity, ids.vecX);
    const double vy = env->GetDoubleField(velocity, ids.vecY);
    const double vz = env->GetDoubleField(velocity, ids.vecZ);
    env->DeleteLocalRef(velocity);
    if (failed(env)) {
        return;
    }
    // Rising: the server has not started the fall yet, so claiming ground now
    // would only make the landing look short.
    if (s.nofallOnlyDescending && vy >= 0.0) {
        return;
    }
    // Gliding ends the moment onGround goes true, so leave elytra alone. A dive
    // is both falling and fast, and only horizontal speed tells them apart.
    if (s.nofallGuardElytra && (vx * vx + vz * vz) > 0.16) {
        return;
    }
    env->SetBooleanField(player, g.onGroundField, JNI_TRUE);
}

// --------------------------------------------------------------- MaceSmash
// The mace only smashes if the hit lands during a fall longer than 1.5 blocks,
// and the damage scales with that fall. So the mace goes into the hand as soon
// as the fall is long enough - letting the slot packet reach the server first -
// and the attack only fires on the tick the ground is one block away.
int g_maceSlotBefore = -1;

void maceSmash(JNIEnv* env, jobject player, jobject world) {
    const client::Settings& s = client::settings();
    const Game::Ids& ids = game().ids();
    if (!g.onGroundField || !g.fallDistance || !ids.vecY || !ids.getPlayers || !ids.attackEntity ||
        !ids.getInventory) {
        return;
    }
    jobject inventory = env->CallObjectMethod(player, ids.getInventory);
    if (failed(env) || !inventory) {
        return;
    }
    const jint current = env->CallIntMethod(inventory, g.getSelectedSlot);
    const jint want = std::clamp(s.maceSlot, 1, 9) - 1;
    const bool onGround = env->GetBooleanField(player, g.onGroundField) == JNI_TRUE;

    if (onGround) {
        if (s.maceRestore && g_maceSlotBefore >= 0 && current != g_maceSlotBefore) {
            env->CallVoidMethod(inventory, g.setSelectedSlot, g_maceSlotBefore);
            failed(env);
        }
        g_maceSlotBefore = -1;
        env->DeleteLocalRef(inventory);
        return;
    }

    const float fall = env->GetFloatField(player, g.fallDistance);
    if (fall < s.maceMinFall) {
        env->DeleteLocalRef(inventory);
        return;
    }
    static jmethodID getVelocity = nullptr;
    if (!getVelocity) getVelocity = java().method(ids.entityClass, kEntityGetVelocity);
    jobject velocity = getVelocity ? env->CallObjectMethod(player, getVelocity) : nullptr;
    if (failed(env) || !velocity) {
        env->DeleteLocalRef(inventory);
        return;
    }
    const double vy = env->GetDoubleField(velocity, ids.vecY);
    env->DeleteLocalRef(velocity);
    if (failed(env) || vy >= 0.0) {
        env->DeleteLocalRef(inventory);
        return;
    }

    if (current != want) {
        if (g_maceSlotBefore < 0) g_maceSlotBefore = current;
        env->CallVoidMethod(inventory, g.setSelectedSlot, want);
        if (failed(env)) {
            env->DeleteLocalRef(inventory);
            return;
        }
    }
    env->DeleteLocalRef(inventory);

    // One block of ground left? That is the last chance to land the hit.
    const PlayerInfo& self = game().snapshot().self;
    jobject probe = blockPosAt(env, std::floor(self.x) + 0.5, std::floor(self.y) - 0.5,
                               std::floor(self.z) + 0.5);
    if (!probe) {
        return;
    }
    const bool ground = !replaceable(env, world, probe);
    env->DeleteLocalRef(probe);
    if (!ground) {
        return;
    }

    jobject list = env->CallObjectMethod(world, ids.getPlayers);
    if (failed(env) || !list) {
        return;
    }
    const jint count = env->CallIntMethod(list, ids.listSize);
    jobject target = nullptr;
    double best = 1.0e9;
    for (jint i = 0; i < count && i < 64; ++i) {
        jobject entity = env->CallObjectMethod(list, ids.listGet, i);
        if (failed(env)) break;
        if (!entity) continue;
        if (env->IsSameObject(entity, player)) { env->DeleteLocalRef(entity); continue; }
        const double dx = env->CallDoubleMethod(entity, ids.getX) - self.x;
        const double dy = env->CallDoubleMethod(entity, ids.getY) - self.y;
        const double dz = env->CallDoubleMethod(entity, ids.getZ) - self.z;
        if (failed(env)) { env->DeleteLocalRef(entity); break; }
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance <= static_cast<double>(s.maceRange) && distance < best) {
            best = distance;
            if (target) env->DeleteLocalRef(target);
            target = entity;
        } else {
            env->DeleteLocalRef(entity);
        }
    }
    if (target) {
        jobject interaction = game().currentInteraction(env);
        if (interaction) {
            env->CallObjectMethod(interaction, ids.attackEntity, player, target);
            failed(env);
            env->DeleteLocalRef(interaction);
        }
        env->DeleteLocalRef(target);
    }
    env->DeleteLocalRef(list);
}

} // namespace

namespace {

// Shared prologue: resolved ids, a local frame, and the player/world refs.
template <typename Body>
void withPlayer(JNIEnv* env, Body body) {
    if (!env || !game().available() || !game().snapshot().inWorld || !resolve(env)) {
        return;
    }
    VP_JNI_PUSH(env, 128);
    jobject player = game().currentPlayer(env);
    jobject world = game().currentWorld(env);
    if (player && world) {
        body(player, world);
    }
    failed(env);
    VP_JNI_POP(env, nullptr);
}

} // namespace

void tickFastPlace(JNIEnv* env) {
    withPlayer(env, [&](jobject, jobject) { fastPlace(env); });
}

void tickAutoTool(JNIEnv* env) {
    withPlayer(env, [&](jobject player, jobject world) { autoTool(env, player, world); });
}

void resetAutoTool() {
    g_slotBeforeBreak = -1;
    g_wasBreaking = false;
}

void tickScaffold(JNIEnv* env) {
    withPlayer(env, [&](jobject player, jobject world) {
        if (!containerOpen(env, player)) {
            scaffold(env, player, world);
        }
    });
}

void tickNoFall(JNIEnv* env) {
    withPlayer(env, [&](jobject player, jobject) { noFall(env, player); });
}

void tickMaceSmash(JNIEnv* env) {
    withPlayer(env, [&](jobject player, jobject world) { maceSmash(env, player, world); });
}

void resetMaceSmash() { g_maceSlotBefore = -1; }

} // namespace vp::features::world

