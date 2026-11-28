// Item finder: looks for items matching the filter list in three places.
//
//   1. Entities in the client world: dropped ItemEntity, item frames (glow
//      frames are a subclass), and the six equipment slots of armor stands.
//   2. Containers, single player: the integrated server's loaded chunks are
//      read directly (ServerChunkLoadingManager.chunkHolders -> WorldChunk
//      block entities). getHeldStacks is used rather than Inventory.getStack,
//      which would roll unopened loot tables.
//   3. Containers, servers: the client only knows a container's contents
//      after it has been opened, so whatever an open container screen shows
//      is remembered against the block the crosshair was on when it opened.
//
// Everything here is read-only and runs from the tick breakpoint. Nothing is
// sent, nothing in the world is changed.

#include "client/features/finder.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"
#include "shared/log.h"
#include "shared/math.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace vp::features {
namespace {

using namespace vp::mc;

// ---------------------------------------------------------------- symbols
struct Ids {
    // entities
    jclass itemFrame = nullptr;
    jclass armorStand = nullptr;
    jmethodID frameGetHeld = nullptr;
    jmethodID getEquipped = nullptr;
    jobject slots[6] = {};
    int slotCount = 0;
    jmethodID iterableIterator = nullptr;
    bool entitiesOk = false;

    // item identity
    jobject itemRegistry = nullptr;
    jmethodID registryGetId = nullptr;
    jmethodID objectToString = nullptr;

    // integrated server
    jmethodID getServer = nullptr;
    jmethodID serverGetWorld = nullptr;
    jmethodID worldGetKey = nullptr;
    jmethodID getChunkManager = nullptr;
    jfieldID fLoadingManager = nullptr;
    jmethodID getChunkHolder = nullptr;
    jmethodID holderGetChunk = nullptr;
    jmethodID chunkGetBlockEntities = nullptr;
    jmethodID mapValues = nullptr;
    jclass lockable = nullptr;
    jclass shulker = nullptr;     // optional: storage highlight
    jclass enderChest = nullptr;
    jmethodID blockEntityGetPos = nullptr;
    jmethodID getHeldStacks = nullptr;
    jmethodID vecIX = nullptr;
    jmethodID vecIY = nullptr;
    jmethodID vecIZ = nullptr;
    bool serverOk = false;

    // opened containers
    jfieldID fCurrentHandler = nullptr;
    jfieldID fPlayerHandler = nullptr;
    jfieldID fSlots = nullptr;
    jfieldID fSlotInventory = nullptr;
    jmethodID slotGetStack = nullptr;
    jfieldID fCrosshair = nullptr;
    jmethodID hitGetType = nullptr;
    jobject hitTypeBlock = nullptr;
    jclass blockHit = nullptr;
    jmethodID blockHitGetPos = nullptr;
    bool openedOk = false;
};

Ids g_ids;
uint64_t g_nextResolveTick = 0;

// Clears a pending exception quietly. Server-side reads race the server
// thread, so the odd ConcurrentModificationException is expected and must not
// spam the log through JavaVm::check's ExceptionDescribe.
bool failed(JNIEnv* env) {
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return true;
    }
    return false;
}

jobject staticGlobal(JNIEnv* env, jclass cls, const FieldSpec& spec) {
    if (!cls) {
        return nullptr;
    }
    jfieldID field = java().field(cls, spec);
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

// Classes such as ArmorStandEntity or the server chunk classes may not be
// loaded at injection time, so each group is retried until it resolves.
void resolve(JNIEnv* env) {
    JavaVm& j = java();
    Ids& id = g_ids;

    if (!id.objectToString) {
        jclass object = env->FindClass("java/lang/Object");
        if (!failed(env) && object) {
            id.objectToString = env->GetMethodID(object, "toString", "()Ljava/lang/String;");
            failed(env);
            env->DeleteLocalRef(object);
        }
    }
    if (!id.itemRegistry) {
        id.itemRegistry = staticGlobal(env, j.findClass(kRegistries), kRegistriesItem);
        id.registryGetId = j.method(j.findClass(kRegistry), kRegistryGetId);
    }

    if (!id.entitiesOk) {
        id.itemFrame = j.findClass(kItemFrameEntity);
        id.armorStand = j.findClass(kArmorStandEntity);
        id.frameGetHeld = j.method(id.itemFrame, kItemFrameGetHeldStack);
        id.getEquipped = j.method(j.findClass(kLivingEntity), kGetEquippedStack);
        id.iterableIterator = j.method(j.findClass(kJavaIterable), kIterableIterator);
        jclass slotClass = j.findClass(kEquipmentSlot);
        if (slotClass && id.slotCount == 0) {
            for (const FieldSpec* spec : {&kSlotHead, &kSlotChest, &kSlotLegs, &kSlotFeet, &kSlotMainHand, &kSlotOffHand}) {
                if (jobject slot = staticGlobal(env, slotClass, *spec)) {
                    id.slots[id.slotCount++] = slot;
                }
            }
        }
        // Frames and stands are optional per class; dropped items only need the iterator.
        id.entitiesOk = id.iterableIterator && id.itemFrame && id.armorStand && id.frameGetHeld &&
                        id.getEquipped && id.slotCount == 6;
    }

    if (!id.serverOk) {
        id.getServer = j.method(game().ids().mcClass, kGetServer);
        id.serverGetWorld = j.method(j.findClass(kMinecraftServer), kServerGetWorld);
        id.worldGetKey = j.method(j.findClass(kWorld), kWorldGetRegistryKey);
        id.getChunkManager = j.method(j.findClass(kServerWorld), kServerWorldGetChunkManager);
        id.fLoadingManager = j.field(j.findClass(kServerChunkManager), kFieldChunkLoadingManager);
        id.getChunkHolder = j.method(j.findClass(kChunkLoadingManager), kGetChunkHolder);
        id.holderGetChunk = j.method(j.findClass(kChunkHolder), kHolderGetWorldChunk);
        id.chunkGetBlockEntities = j.method(j.findClass(kWorldChunk), kChunkGetBlockEntities);
        id.mapValues = j.method(j.findClass(kJavaMap), kMapValues);
        id.lockable = j.findClass(kLockableContainer);
        id.shulker = j.findClass(kShulkerBoxEntity);
        id.enderChest = j.findClass(kEnderChestEntity);
        id.blockEntityGetPos = j.method(j.findClass(kBlockEntity), kBlockEntityGetPos);
        id.getHeldStacks = j.method(id.lockable, kGetHeldStacks);
        jclass vec3i = j.findClass(kVec3i);
        id.vecIX = j.method(vec3i, kVec3iGetX);
        id.vecIY = j.method(vec3i, kVec3iGetY);
        id.vecIZ = j.method(vec3i, kVec3iGetZ);
        id.serverOk = id.getServer && id.serverGetWorld && id.worldGetKey && id.getChunkManager &&
                      id.fLoadingManager && id.getChunkHolder && id.holderGetChunk && id.chunkGetBlockEntities &&
                      id.mapValues && id.lockable && id.blockEntityGetPos && id.getHeldStacks && id.vecIX &&
                      id.vecIY && id.vecIZ && id.iterableIterator;
    }

    if (!id.openedOk) {
        jclass player = game().ids().playerClass;
        id.fCurrentHandler = j.field(player, kFieldCurrentScreenHandler);
        id.fPlayerHandler = j.field(player, kFieldPlayerScreenHandler);
        id.fSlots = j.field(j.findClass(kScreenHandler), kFieldHandlerSlots);
        jclass slot = j.findClass(kSlot);
        id.fSlotInventory = j.field(slot, kFieldSlotInventory);
        id.slotGetStack = j.method(slot, kSlotGetStack);
        id.fCrosshair = j.field(game().ids().mcClass, kFieldCrosshairTarget);
        id.hitGetType = j.method(j.findClass(kHitResult), kHitResultGetType);
        if (!id.hitTypeBlock) {
            id.hitTypeBlock = staticGlobal(env, j.findClass(kHitResultType), kHitTypeBlock);
        }
        id.blockHit = j.findClass(kBlockHitResult);
        id.blockHitGetPos = j.method(id.blockHit, kBlockHitGetPos);
        jclass vec3i = j.findClass(kVec3i);
        id.vecIX = j.method(vec3i, kVec3iGetX);
        id.vecIY = j.method(vec3i, kVec3iGetY);
        id.vecIZ = j.method(vec3i, kVec3iGetZ);
        id.openedOk = id.fCurrentHandler && id.fPlayerHandler && id.fSlots && id.fSlotInventory && id.slotGetStack &&
                      id.fCrosshair && id.hitGetType && id.hitTypeBlock && id.blockHit && id.blockHitGetPos &&
                      id.vecIX && id.vecIY && id.vecIZ;
    }

    static bool logged = false;
    if (!logged && id.entitiesOk && id.serverOk && id.openedOk) {
        vp::logf("[finder] all sources resolved");
        logged = true;
    }
}

bool fullyResolved() { return g_ids.entitiesOk && g_ids.serverOk && g_ids.openedOk && g_ids.itemRegistry; }

// ----------------------------------------------------------------- filter
std::string g_filterSource;
std::vector<std::string> g_terms;

std::string lower(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

void refreshFilter() {
    const char* raw = client::settings().finderFilter;
    if (g_filterSource == raw) {
        return;
    }
    g_filterSource = raw;
    g_terms.clear();
    std::string term;
    for (const char* p = raw;; ++p) {
        if (*p == ',' || *p == '\0') {
            const size_t start = term.find_first_not_of(" \t");
            const size_t end = term.find_last_not_of(" \t");
            if (start != std::string::npos) {
                g_terms.push_back(lower(term.substr(start, end - start + 1)));
            }
            term.clear();
            if (*p == '\0') {
                break;
            }
        } else {
            term += *p;
        }
    }
}

bool matches(const std::string& name, const std::string& id) {
    if (g_terms.empty()) {
        return true;
    }
    const std::string n = lower(name);
    const std::string i = lower(id);
    for (const std::string& term : g_terms) {
        if (n.find(term) != std::string::npos || i.find(term) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// ------------------------------------------------------------------ stacks
struct Stack {
    std::string name;
    std::string id;
    int count = 0;
};

// Reads name, registry id and count. Returns false for empty stacks.
bool readStack(JNIEnv* env, jobject stack, Stack& out) {
    const Game::Ids& ids = game().ids();
    if (!stack || !ids.itemIsEmpty) {
        return false;
    }
    if (env->CallBooleanMethod(stack, ids.itemIsEmpty) == JNI_TRUE || failed(env)) {
        return false;
    }
    out.count = env->CallIntMethod(stack, ids.itemGetCount);
    if (failed(env)) {
        return false;
    }

    out.id.clear();
    if (g_ids.itemRegistry && g_ids.registryGetId && g_ids.objectToString && ids.itemGetItem) {
        jobject item = env->CallObjectMethod(stack, ids.itemGetItem);
        if (!failed(env) && item) {
            jobject identifier = env->CallObjectMethod(g_ids.itemRegistry, g_ids.registryGetId, item);
            if (!failed(env) && identifier) {
                auto* text = static_cast<jstring>(env->CallObjectMethod(identifier, g_ids.objectToString));
                if (!failed(env) && text) {
                    out.id = JavaVm::toString(text);
                    env->DeleteLocalRef(text);
                }
                env->DeleteLocalRef(identifier);
            }
            env->DeleteLocalRef(item);
        }
    }

    out.name.clear();
    if (ids.itemGetName) {
        jobject text = env->CallObjectMethod(stack, ids.itemGetName);
        if (!failed(env) && text) {
            out.name = textToString(text);
            env->DeleteLocalRef(text);
        }
    }
    if (out.name.empty()) {
        out.name = out.id;
    }
    return !out.name.empty();
}

// Sums equal items so a chest with three diamond stacks is one row.
void addStack(std::vector<Stack>& stacks, Stack&& stack) {
    for (Stack& existing : stacks) {
        if (existing.id == stack.id && existing.name == stack.name) {
            existing.count += stack.count;
            return;
        }
    }
    stacks.push_back(std::move(stack));
}

bool readBlockPos(JNIEnv* env, jobject pos, int& x, int& y, int& z) {
    if (!pos) {
        return false;
    }
    x = env->CallIntMethod(pos, g_ids.vecIX);
    y = env->CallIntMethod(pos, g_ids.vecIY);
    z = env->CallIntMethod(pos, g_ids.vecIZ);
    return !failed(env);
}

int64_t packPos(int x, int y, int z) {
    return ((static_cast<int64_t>(x) & 0x3FFFFFF) << 38) | ((static_cast<int64_t>(z) & 0x3FFFFFF) << 12) |
           (static_cast<int64_t>(y) & 0xFFF);
}

// ------------------------------------------------------------------- state
struct Hit {
    FindSource source = FindSource::Dropped;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    Stack stack;
};

struct Remembered {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    std::vector<Stack> stacks;  // unfiltered, so filter edits apply to old entries
    uint64_t lastTick = 0;
};

std::vector<Hit> g_entityHits;  // rebuilt every entity scan, filtered
std::vector<Hit> g_serverHits;  // rebuilt every server scan, filtered
std::unordered_map<int64_t, Remembered> g_remembered;
bool g_singlePlayer = false;

jobject g_world = nullptr;          // global ref, used to notice world/dimension changes
jobject g_openHandler = nullptr;    // global ref of the screen handler being recorded
int64_t g_openKey = 0;
bool g_openValid = false;
double g_openPos[3] = {};

std::vector<FinderEntry> g_entries;  // what the frame draws

void releaseOpenHandler(JNIEnv* env) {
    if (g_openHandler) {
        env->DeleteGlobalRef(g_openHandler);
        g_openHandler = nullptr;
    }
    g_openValid = false;
}

void resetWorld(JNIEnv* env) {
    g_entityHits.clear();
    g_serverHits.clear();
    g_remembered.clear();
    releaseOpenHandler(env);
}

double squaredRange() {
    const double range = client::settings().finderMaxDistance + 8.0;
    return range * range;
}

bool inRange(const PlayerInfo& self, double x, double y, double z) {
    const double dx = x - self.x;
    const double dy = y - self.y;
    const double dz = z - self.z;
    return dx * dx + dy * dy + dz * dz <= squaredRange();
}

// ------------------------------------------------------------ entity scan
void pushEntityStack(JNIEnv* env, jobject stack, FindSource source, double x, double y, double z) {
    Hit hit;
    hit.source = source;
    hit.x = x;
    hit.y = y;
    hit.z = z;
    if (readStack(env, stack, hit.stack) && matches(hit.stack.name, hit.stack.id)) {
        g_entityHits.push_back(std::move(hit));
    }
}

void scanEntities(JNIEnv* env, jobject world) {
    const client::Settings& s = client::settings();
    const Game::Ids& ids = game().ids();
    g_entityHits.clear();
    if (!g_ids.iterableIterator || !ids.getEntities || !(s.finderDropped || s.finderFrames || s.finderStands)) {
        return;
    }
    const PlayerInfo& self = game().snapshot().self;

    jobject iterable = env->CallObjectMethod(world, ids.getEntities);
    if (failed(env) || !iterable) {
        return;
    }
    jobject iterator = env->CallObjectMethod(iterable, g_ids.iterableIterator);
    env->DeleteLocalRef(iterable);
    if (failed(env) || !iterator) {
        return;
    }

    for (int guard = 0; guard < 4096; ++guard) {
        const bool more = env->CallBooleanMethod(iterator, ids.iterHasNext) == JNI_TRUE;
        if (failed(env) || !more) {
            break;
        }
        jobject entity = env->CallObjectMethod(iterator, ids.iterNext);
        if (failed(env)) {
            break;
        }
        if (!entity) {
            continue;
        }
        VP_JNI_PUSH(env, 32);

        const bool dropped = s.finderDropped && ids.itemEntityClass &&
                             env->IsInstanceOf(entity, ids.itemEntityClass) == JNI_TRUE;
        const bool frame = !dropped && s.finderFrames && g_ids.itemFrame &&
                           env->IsInstanceOf(entity, g_ids.itemFrame) == JNI_TRUE;
        const bool stand = !dropped && !frame && s.finderStands && g_ids.armorStand &&
                           env->IsInstanceOf(entity, g_ids.armorStand) == JNI_TRUE;

        if (dropped || frame || stand) {
            const double x = env->CallDoubleMethod(entity, ids.getX);
            const double y = env->CallDoubleMethod(entity, ids.getY);
            const double z = env->CallDoubleMethod(entity, ids.getZ);
            if (!failed(env) && inRange(self, x, y, z)) {
                if (dropped && ids.itemEntityGetStack) {
                    jobject stack = env->CallObjectMethod(entity, ids.itemEntityGetStack);
                    if (!failed(env)) pushEntityStack(env, stack, FindSource::Dropped, x, y, z);
                } else if (frame && g_ids.frameGetHeld) {
                    jobject stack = env->CallObjectMethod(entity, g_ids.frameGetHeld);
                    if (!failed(env)) pushEntityStack(env, stack, FindSource::Frame, x, y, z);
                } else if (stand && g_ids.getEquipped) {
                    for (int i = 0; i < g_ids.slotCount; ++i) {
                        jobject stack = env->CallObjectMethod(entity, g_ids.getEquipped, g_ids.slots[i]);
                        if (!failed(env)) pushEntityStack(env, stack, FindSource::ArmorStand, x, y, z);
                    }
                }
            }
        }

        VP_JNI_POP(env, nullptr);
        env->DeleteLocalRef(entity);
    }
    env->DeleteLocalRef(iterator);
}

// ---------------------------------------------- integrated server containers
Hit storageHit(int x, int y, int z, const char* name, const char* id) {
    Hit hit;
    hit.source = FindSource::Storage;
    hit.x = x + 0.5;
    hit.y = y + 0.5;
    hit.z = z + 0.5;
    hit.stack.name = name;
    hit.stack.id = id;
    hit.stack.count = 1;
    return hit;
}

// Returns false when there is no integrated server (i.e. on a real server).
bool scanServerContainers(JNIEnv* env, jobject world) {
    if (!g_ids.serverOk) {
        return false;
    }
    jobject server = env->CallObjectMethod(game().mcObject(), g_ids.getServer);
    if (failed(env) || !server) {
        return false;
    }

    VP_JNI_PUSH(env, 32);
    std::vector<Hit> hits;
    bool ok = false;

    jobject key = env->CallObjectMethod(world, g_ids.worldGetKey);
    jobject serverWorld = !failed(env) && key ? env->CallObjectMethod(server, g_ids.serverGetWorld, key) : nullptr;
    jobject chunkManager = !failed(env) && serverWorld ? env->CallObjectMethod(serverWorld, g_ids.getChunkManager) : nullptr;
    jobject loading = !failed(env) && chunkManager ? env->GetObjectField(chunkManager, g_ids.fLoadingManager) : nullptr;

    if (loading) {
        ok = true;
        const PlayerInfo& self = game().snapshot().self;
        const int centerX = static_cast<int>(std::floor(self.x)) >> 4;
        const int centerZ = static_cast<int>(std::floor(self.z)) >> 4;
        const int radius = std::clamp(static_cast<int>(std::ceil(client::settings().finderMaxDistance / 16.0f)), 1, 8);

        for (int cx = centerX - radius; cx <= centerX + radius; ++cx) {
            for (int cz = centerZ - radius; cz <= centerZ + radius; ++cz) {
                VP_JNI_PUSH(env, 16);
                // ChunkPos.toLong
                const uint64_t packed = static_cast<uint64_t>(static_cast<uint32_t>(cx)) |
                                        (static_cast<uint64_t>(static_cast<uint32_t>(cz)) << 32);
                jobject holder = env->CallObjectMethod(loading, g_ids.getChunkHolder, static_cast<jlong>(packed));
                jobject chunk = !failed(env) && holder ? env->CallObjectMethod(holder, g_ids.holderGetChunk) : nullptr;
                jobject map = !failed(env) && chunk ? env->CallObjectMethod(chunk, g_ids.chunkGetBlockEntities) : nullptr;
                jobject values = !failed(env) && map ? env->CallObjectMethod(map, g_ids.mapValues) : nullptr;
                jobject iterator = !failed(env) && values ? env->CallObjectMethod(values, g_ids.iterableIterator) : nullptr;
                failed(env);

                const Game::Ids& ids = game().ids();
                for (int guard = 0; iterator && guard < 2048; ++guard) {
                    const bool more = env->CallBooleanMethod(iterator, ids.iterHasNext) == JNI_TRUE;
                    if (failed(env) || !more) {
                        break;
                    }
                    jobject blockEntity = env->CallObjectMethod(iterator, ids.iterNext);
                    if (failed(env)) {
                        break;  // the server thread changed the map under us; next scan retries
                    }
                    if (!blockEntity) {
                        continue;
                    }
                    const bool wantStorage = client::settings().finderStorage;
                    const bool isShulker = wantStorage && g_ids.shulker &&
                                           env->IsInstanceOf(blockEntity, g_ids.shulker) == JNI_TRUE;
                    const bool isEnder = wantStorage && g_ids.enderChest &&
                                         env->IsInstanceOf(blockEntity, g_ids.enderChest) == JNI_TRUE;
                    if (isEnder) {
                        int ex = 0, ey = 0, ez = 0;
                        jobject pos = env->CallObjectMethod(blockEntity, g_ids.blockEntityGetPos);
                        if (!failed(env) && readBlockPos(env, pos, ex, ey, ez) &&
                            inRange(self, ex + 0.5, ey + 0.5, ez + 0.5)) {
                            hits.push_back(storageHit(ex, ey, ez, "Ender Chest", "minecraft:ender_chest"));
                        }
                        if (pos) env->DeleteLocalRef(pos);
                        env->DeleteLocalRef(blockEntity);
                        continue;
                    }
                    if (env->IsInstanceOf(blockEntity, g_ids.lockable) != JNI_TRUE) {
                        env->DeleteLocalRef(blockEntity);
                        continue;
                    }

                    VP_JNI_PUSH(env, 64);
                    int x = 0, y = 0, z = 0;
                    jobject pos = env->CallObjectMethod(blockEntity, g_ids.blockEntityGetPos);
                    if (!failed(env) && readBlockPos(env, pos, x, y, z) && inRange(self, x + 0.5, y + 0.5, z + 0.5)) {
                        jobject list = env->CallObjectMethod(blockEntity, g_ids.getHeldStacks);
                        if (!failed(env) && list) {
                            const jint size = env->CallIntMethod(list, ids.listSize);
                            std::vector<Stack> stacks;
                            for (jint i = 0; !failed(env) && i < size && i < 128; ++i) {
                                jobject stack = env->CallObjectMethod(list, ids.listGet, i);
                                Stack read;
                                if (!failed(env) && readStack(env, stack, read) && matches(read.name, read.id)) {
                                    addStack(stacks, std::move(read));
                                }
                                if (stack) env->DeleteLocalRef(stack);
                            }
                            if (isShulker && stacks.empty()) {
                                // Nothing filtered inside: still mark the shulker itself.
                                hits.push_back(storageHit(x, y, z, "Shulker Box", "minecraft:shulker_box"));
                            }
                            for (Stack& stack : stacks) {
                                Hit hit;
                                hit.source = FindSource::Container;
                                hit.x = x + 0.5;
                                hit.y = y + 0.5;
                                hit.z = z + 0.5;
                                hit.stack = std::move(stack);
                                hits.push_back(std::move(hit));
                            }
                        }
                    }
                    VP_JNI_POP(env, nullptr);
                    env->DeleteLocalRef(blockEntity);
                }
                VP_JNI_POP(env, nullptr);
            }
        }
    }
    failed(env);
    VP_JNI_POP(env, nullptr);
    env->DeleteLocalRef(server);

    if (ok) {
        g_serverHits = std::move(hits);
    }
    return true;
}

// ------------------------------------------------- opened containers (servers)
void recordOpenContainer(JNIEnv* env, uint64_t tick) {
    if (!g_ids.openedOk) {
        return;
    }
    const Game::Ids& ids = game().ids();
    VP_JNI_PUSH(env, 64);

    jobject player = game().currentPlayer(env);
    jobject handler = player ? env->GetObjectField(player, g_ids.fCurrentHandler) : nullptr;
    jobject own = player ? env->GetObjectField(player, g_ids.fPlayerHandler) : nullptr;

    if (!handler || env->IsSameObject(handler, own)) {
        releaseOpenHandler(env);  // no container screen open
        VP_JNI_POP(env, nullptr);
        return;
    }

    if (!g_openHandler || !env->IsSameObject(handler, g_openHandler)) {
        // A new container screen: remember which block it belongs to. The
        // crosshair still points at it on the tick the screen opens.
        releaseOpenHandler(env);
        g_openHandler = env->NewGlobalRef(handler);
        jobject hit = env->GetObjectField(game().mcObject(), g_ids.fCrosshair);
        if (hit && env->IsInstanceOf(hit, g_ids.blockHit) == JNI_TRUE) {
            jobject type = env->CallObjectMethod(hit, g_ids.hitGetType);
            if (!failed(env) && env->IsSameObject(type, g_ids.hitTypeBlock)) {
                jobject pos = env->CallObjectMethod(hit, g_ids.blockHitGetPos);
                int x = 0, y = 0, z = 0;
                if (!failed(env) && readBlockPos(env, pos, x, y, z)) {
                    g_openKey = packPos(x, y, z);
                    g_openPos[0] = x + 0.5;
                    g_openPos[1] = y + 0.5;
                    g_openPos[2] = z + 0.5;
                    g_openValid = true;  // entity inventories (donkeys, minecarts) stay unrecorded
                }
            }
        }
    }

    if (g_openValid) {
        jobject inventory = ids.getInventory ? env->CallObjectMethod(player, ids.getInventory) : nullptr;
        jobject slots = env->GetObjectField(handler, g_ids.fSlots);
        if (!failed(env) && slots) {
            const jint size = env->CallIntMethod(slots, ids.listSize);
            std::vector<Stack> stacks;
            for (jint i = 0; !failed(env) && i < size && i < 256; ++i) {
                VP_JNI_PUSH(env, 16);
                jobject slot = env->CallObjectMethod(slots, ids.listGet, i);
                jobject slotInventory = slot ? env->GetObjectField(slot, g_ids.fSlotInventory) : nullptr;
                if (slot && !env->IsSameObject(slotInventory, inventory)) {  // skip the player's own rows
                    jobject stack = env->CallObjectMethod(slot, g_ids.slotGetStack);
                    Stack read;
                    if (!failed(env) && readStack(env, stack, read)) {
                        addStack(stacks, std::move(read));
                    }
                }
                VP_JNI_POP(env, nullptr);
            }
            Remembered& entry = g_remembered[g_openKey];
            entry.x = g_openPos[0];
            entry.y = g_openPos[1];
            entry.z = g_openPos[2];
            entry.stacks = std::move(stacks);
            entry.lastTick = tick;
        }
    }
    failed(env);
    VP_JNI_POP(env, nullptr);
}

// ---------------------------------------------------------------- drawing
void drawLabel(ImDrawList* drawList, ImVec2 center, const char* text, ImU32 accent) {
    ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
    const float size = 12.0f;
    const ImVec2 textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const ImVec2 min(center.x - textSize.x * 0.5f - 9.0f, center.y - 9.0f);
    const ImVec2 max(center.x + textSize.x * 0.5f + 9.0f, center.y + 9.0f);
    drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.90f), 8.0f);
    drawList->AddRect(min, max, theme::alpha(accent, 0.55f), 8.0f);
    drawList->AddText(font, size, ImVec2(min.x + 9.0f, min.y + (18.0f - textSize.y) * 0.5f), theme::kText, text);
}

// Box from min to max corner: see-through filled faces under a solid outline
// (the "glass block" look). Faces/edges with a corner behind the camera are skipped.
void drawBox(ImDrawList* drawList, const Vec3& lo, const Vec3& hi, ImU32 color, ImU32 fill) {
    Vec3 corners[8];
    for (int i = 0; i < 8; ++i) {
        corners[i] = Vec3{(i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z};
    }
    ImVec2 screen[8];
    bool visible[8];
    for (int i = 0; i < 8; ++i) {
        float depth = 0.0f;
        visible[i] = worldToScreen(corners[i], screen[i], depth);
    }
    // Corner index bits: 1 = +x, 2 = +y, 4 = +z.
    static constexpr int kFaces[6][4] = {{0, 2, 6, 4}, {1, 3, 7, 5}, {0, 1, 5, 4},
                                         {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 5, 7, 6}};
    for (const auto& face : kFaces) {
        if (visible[face[0]] && visible[face[1]] && visible[face[2]] && visible[face[3]]) {
            drawList->AddQuadFilled(screen[face[0]], screen[face[1]], screen[face[2]], screen[face[3]], fill);
        }
    }
    static constexpr int kEdges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                                          {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& edge : kEdges) {
        if (visible[edge[0]] && visible[edge[1]]) {
            drawList->AddLine(screen[edge[0]], screen[edge[1]], color, 1.6f);
        }
    }
}

} // namespace

void drawFilledBox(ImDrawList* drawList, const Vec3& lo, const Vec3& hi, ImU32 outline, ImU32 fill) {
    drawBox(drawList, lo, hi, outline, fill);
}

// ================================================================= finder::
namespace finder {

void clear() {
    g_entries.clear();
    g_entityHits.clear();
    g_serverHits.clear();
}

void tick(JNIEnv* env) {
    const client::Settings& s = client::settings();
    const Snapshot& snapshot = game().snapshot();
    if (!env || !s.finderEnabled || !snapshot.inWorld || !game().available()) {
        return;
    }
    const uint64_t tick = snapshot.tick;

    if (!fullyResolved() && tick >= g_nextResolveTick) {
        resolve(env);
        g_nextResolveTick = tick + 100;
    }
    refreshFilter();

    jobject world = game().currentWorld(env);
    if (!world) {
        return;
    }
    if (!g_world || !env->IsSameObject(world, g_world)) {
        if (g_world) env->DeleteGlobalRef(g_world);
        g_world = env->NewGlobalRef(world);
        resetWorld(env);
    }

    if (tick % 5 == 2) {
        scanEntities(env, world);
    }
    if (s.finderContainers) {
        if (tick % 20 == 7) {
            g_singlePlayer = scanServerContainers(env, world);
            if (!g_singlePlayer) {
                g_serverHits.clear();
            }
        }
        if (!g_singlePlayer && tick % 4 == 0) {
            recordOpenContainer(env, tick);
        }
    } else {
        g_serverHits.clear();
    }
    env->DeleteLocalRef(world);
}

void frame() {
    const client::Settings& s = client::settings();
    const Snapshot& snapshot = game().snapshot();
    g_entries.clear();
    if (!s.finderEnabled || !snapshot.inWorld) {
        return;
    }
    refreshFilter();
    const CameraState& camera = snapshot.camera;

    auto add = [&](FindSource source, double x, double y, double z, const Stack& stack, int age) {
        const double dx = x - camera.x;
        const double dy = y - camera.y;
        const double dz = z - camera.z;
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance > s.finderMaxDistance) {
            return;
        }
        FinderEntry entry;
        entry.source = source;
        entry.x = x;
        entry.y = y;
        entry.z = z;
        entry.distance = distance;
        entry.name = stack.name;
        entry.id = stack.id;
        entry.count = stack.count;
        entry.ageSeconds = age;
        g_entries.push_back(std::move(entry));
    };

    for (const Hit& hit : g_entityHits) {
        const bool wanted = (hit.source == FindSource::Dropped && s.finderDropped) ||
                            (hit.source == FindSource::Frame && s.finderFrames) ||
                            (hit.source == FindSource::ArmorStand && s.finderStands);
        if (wanted) add(hit.source, hit.x, hit.y, hit.z, hit.stack, -1);
    }
    if (s.finderContainers) {
        for (const Hit& hit : g_serverHits) {
            if (hit.source == FindSource::Storage && !s.finderStorage) continue;
            add(hit.source, hit.x, hit.y, hit.z, hit.stack, -1);
        }
        if (!g_singlePlayer) {
            for (const auto& [key, entry] : g_remembered) {
                const bool open = g_openValid && key == g_openKey;
                const int age = open ? -1 : static_cast<int>((snapshot.tick - entry.lastTick) / 20);
                for (const Stack& stack : entry.stacks) {
                    if (matches(stack.name, stack.id)) add(FindSource::Container, entry.x, entry.y, entry.z, stack, age);
                }
            }
        }
    }

    std::sort(g_entries.begin(), g_entries.end(),
              [](const FinderEntry& a, const FinderEntry& b) { return a.distance < b.distance; });
    if (g_entries.size() > 256) {
        g_entries.resize(256);
    }
}

void draw(ImDrawList* drawList, ImVec2 display) {
    const client::Settings& s = client::settings();
    if (!s.finderEnabled) {
        return;
    }
    const float pulse = 0.75f + 0.25f * static_cast<float>(std::sin(ImGui::GetTime() * 3.0));

    // One marker per position; containers stack several item lines into one label.
    struct Marker {
        const FinderEntry* first;
        int lines;
    };
    std::vector<Marker> markers;
    for (const FinderEntry& entry : g_entries) {
        bool merged = false;
        for (Marker& marker : markers) {
            const FinderEntry& m = *marker.first;
            if (m.source == entry.source && std::fabs(m.x - entry.x) < 0.01 && std::fabs(m.y - entry.y) < 0.01 &&
                std::fabs(m.z - entry.z) < 0.01) {
                ++marker.lines;
                merged = true;
                break;
            }
        }
        if (!merged) {
            markers.push_back({&entry, 1});
        }
        if (markers.size() >= 96) {
            break;
        }
    }

    for (const Marker& marker : markers) {
        const FinderEntry& e = *marker.first;
        const ImU32 color = findSourceColor(e.source);
        const float strength = e.ageSeconds < 0 ? 1.0f : 0.55f;  // remembered containers draw dimmer

        Vec3 lo{};
        Vec3 hi{};
        double labelY = e.y;
        switch (e.source) {
        case FindSource::Container:
        case FindSource::Storage:
            lo = Vec3{e.x - 0.5, e.y - 0.5, e.z - 0.5};
            hi = Vec3{e.x + 0.5, e.y + 0.5, e.z + 0.5};
            labelY = e.y + 0.9;
            break;
        case FindSource::ArmorStand:
            lo = Vec3{e.x - 0.3, e.y, e.z - 0.3};
            hi = Vec3{e.x + 0.3, e.y + 1.98, e.z + 0.3};
            labelY = e.y + 2.3;
            break;
        case FindSource::Frame:
            lo = Vec3{e.x - 0.35, e.y - 0.35, e.z - 0.35};
            hi = Vec3{e.x + 0.35, e.y + 0.35, e.z + 0.35};
            labelY = e.y + 0.7;
            break;
        case FindSource::Dropped:
            lo = Vec3{e.x - 0.2, e.y, e.z - 0.2};
            hi = Vec3{e.x + 0.2, e.y + 0.4, e.z + 0.2};
            labelY = e.y + 0.75;
            break;
        }

        if (s.finderBoxes) {
            drawBox(drawList, lo, hi, theme::alpha(color, 0.95f * strength), theme::alpha(color, 0.16f * strength));
        }

        ImVec2 anchor{};
        float depth = 0.0f;
        const bool anchorVisible = worldToScreen(Vec3{e.x, labelY, e.z}, anchor, depth);

        if (s.finderBeams && anchorVisible) {
            ImVec2 top{};
            float topDepth = 0.0f;
            if (worldToScreen(Vec3{e.x, labelY + 24.0, e.z}, top, topDepth)) {
                drawList->AddLine(anchor, top, theme::alpha(color, 0.30f * pulse * strength), 1.6f);
            }
        }
        if (s.finderTracers) {
            ImVec2 target{};
            float targetDepth = 0.0f;
            (void)targetDepth;
            if (tracerEnd(Vec3{e.x, (lo.y + hi.y) * 0.5, e.z}, target)) {
                // From the crosshair, like the reference pictures.
                drawList->AddLine(ImVec2(display.x * 0.5f, display.y * 0.5f), target,
                                  theme::alpha(color, 0.65f * strength), 1.2f);
            }
        }
        if (!anchorVisible) {
            continue;
        }

        char label[224];
        if (marker.lines > 1) {
            snprintf(label, sizeof(label), "%dx %s  +%d more  %.0fm", e.count, e.name.c_str(), marker.lines - 1,
                     e.distance);
        } else if (e.count > 1) {
            snprintf(label, sizeof(label), "%dx %s  %.0fm", e.count, e.name.c_str(), e.distance);
        } else {
            snprintf(label, sizeof(label), "%s  %.0fm", e.name.c_str(), e.distance);
        }
        drawLabel(drawList, anchor, label, theme::alpha(color, strength));
    }
}

} // namespace finder

// ========================================================= public surface
std::vector<FinderEntry> finderEntries() { return g_entries; }

void drawFinderPanel(ImVec2 display) {
    const client::Settings& s = client::settings();
    if (!s.finderEnabled || !s.finderPanel || s.menuVisible || !game().snapshot().inWorld) {
        return;
    }

    const float width = 360.0f;
    const int maxRows = 12;
    ImGui::SetNextWindowPos(ImVec2(display.x - width - 18.0f, 18.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 12.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4.0f, 3.0f));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_AlwaysAutoResize;
    if (ImGui::Begin("##vesperFinderPanel", nullptr, flags)) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 size = ImGui::GetWindowSize();
        drawList->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), theme::alpha(theme::kPanel, 0.82f), 14.0f);
        drawList->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), theme::alpha(theme::kAccentAmber, 0.30f), 14.0f);

        ImFont* medium = fonts().medium ? fonts().medium : ImGui::GetFont();
        ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();

        ImGui::PushFont(medium);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::kText), "FINDER");
        ImGui::PopFont();
        ImGui::SameLine();
        ImGui::PushFont(smallFont);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::kTextFaint), "%d match%s", static_cast<int>(g_entries.size()),
                           g_entries.size() == 1 ? "" : "es");

        if (g_entries.empty()) {
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::kTextFaint), "nothing in range matches the filter");
        } else if (ImGui::BeginTable("##finderRows", 4, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("item", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("where");
            ImGui::TableSetupColumn("xyz");
            ImGui::TableSetupColumn("dist");
            const int rows = std::min(maxRows, static_cast<int>(g_entries.size()));
            for (int i = 0; i < rows; ++i) {
                const FinderEntry& e = g_entries[i];
                const ImVec4 color = ImGui::ColorConvertU32ToFloat4(findSourceColor(e.source));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (e.count > 1) {
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::kText), "%dx %s", e.count, e.name.c_str());
                } else {
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::kText), "%s", e.name.c_str());
                }
                ImGui::TableNextColumn();
                ImGui::TextColored(color, "%s", findSourceLabel(e.source));
                ImGui::TableNextColumn();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::kTextDim), "%d %d %d",
                                   static_cast<int>(std::floor(e.x)), static_cast<int>(std::floor(e.y)),
                                   static_cast<int>(std::floor(e.z)));
                ImGui::TableNextColumn();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::kTextDim), "%.0fm", e.distance);
            }
            ImGui::EndTable();
            if (static_cast<int>(g_entries.size()) > maxRows) {
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::kTextFaint), "+%d more in the menu",
                                   static_cast<int>(g_entries.size()) - maxRows);
            }
        }
        ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
}

} // namespace vp::features

