#include "client/features/blockesp.h"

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
#include <cstdio>

namespace vp::features {
namespace {

using namespace vp::mc;

constexpr int kBlocksPerTick = 4096;  // ~1 ms of JNI on a typical machine
constexpr size_t kMaxNodes = 1024;
constexpr int kWorldMinY = -64;
constexpr int kWorldMaxY = 319;

struct Ids {
    jmethodID tryParse = nullptr;      // Identifier.tryParse(String), static
    jclass identifier = nullptr;
    jmethodID containsId = nullptr;    // Registry.containsId(Identifier)
    jmethodID registryGet = nullptr;   // Registry.get(Identifier)
    jobject blockRegistry = nullptr;   // Registries.BLOCK (global)
    jmethodID isChunkLoaded = nullptr;     // WorldView.isChunkLoaded(int, int)
    jmethodID getChunk = nullptr;          // World.getChunk(int, int)
    jmethodID getBottomY = nullptr;        // HeightLimitView.getBottomY()
    jmethodID getTopY = nullptr;           // HeightLimitView.getTopYInclusive()
    jmethodID getSection = nullptr;        // Chunk.getSection(int index)
    jmethodID sectionIsEmpty = nullptr;    // ChunkSection.isEmpty()
    jmethodID sectionGetState = nullptr;   // ChunkSection.getBlockState(int, int, int), local 0..15
    jmethodID getBlock = nullptr;          // AbstractBlockState.getBlock()
    bool ok = false;
};
Ids g;

// Ore colours by keyword; anything else gets the accent.
uint32_t colorFor(const std::string& id) {
    struct Rule {
        const char* key;
        ImU32 color;
    };
    static const Rule kRules[] = {
        {"diamond", IM_COL32(90, 230, 235, 255)},  {"ancient_debris", IM_COL32(190, 120, 80, 255)},
        {"emerald", IM_COL32(70, 220, 110, 255)},  {"gold", IM_COL32(250, 210, 70, 255)},
        {"iron", IM_COL32(225, 190, 160, 255)},    {"redstone", IM_COL32(240, 70, 70, 255)},
        {"lapis", IM_COL32(70, 110, 240, 255)},    {"copper", IM_COL32(230, 140, 90, 255)},
        {"coal", IM_COL32(150, 150, 150, 255)},    {"quartz", IM_COL32(240, 235, 225, 255)},
        {"spawner", IM_COL32(186, 120, 255, 255)}, {"chest", IM_COL32(126, 176, 232, 255)},
    };
    for (const Rule& rule : kRules) {
        if (id.find(rule.key) != std::string::npos) return rule.color;
    }
    return theme::kAccent;
}

std::string trim(std::string text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
    text.erase(0, start);
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

} // namespace

BlockEsp::BlockEsp()
    : Module("BlockESP", "Highlights chosen blocks (ores, spawners) through walls.",
             client::Category::Render, &client::settings().blockEspEnabled) {}

bool BlockEsp::resolveIds(JNIEnv* env) {
    if (g.ok) return true;
    JavaVm& j = java();
    g.identifier = j.findClass(kIdentifier);
    g.tryParse = j.method(g.identifier, kIdentifierTryParse);
    jclass registry = j.findClass(kRegistry);
    g.containsId = j.method(registry, kRegistryContainsId);
    g.registryGet = j.method(registry, kRegistryGet);
    g.isChunkLoaded = j.method(j.findClass(kWorldView), kWorldIsChunkLoaded);
    g.getChunk = j.method(j.findClass(kWorld), kWorldGetChunk);
    jclass heightView = j.findClass(kHeightLimitView);
    g.getBottomY = j.method(heightView, kGetBottomY);
    g.getTopY = j.method(heightView, kGetTopYInclusive);
    g.getSection = j.method(j.findClass(kChunk), kChunkGetSection);
    jclass section = j.findClass(kChunkSection);
    g.sectionIsEmpty = j.method(section, kSectionIsEmpty);
    g.sectionGetState = j.method(section, kSectionGetBlockState);
    g.getBlock = j.method(j.findClass(kBlockState), kStateGetBlock);
    if (!g.blockRegistry) {
        jclass registries = j.findClass(kRegistries);
        jfieldID field = registries ? j.field(registries, kRegistriesBlock) : nullptr;
        jobject local = field ? env->GetStaticObjectField(registries, field) : nullptr;
        env->ExceptionClear();
        if (local) {
            g.blockRegistry = env->NewGlobalRef(local);
            env->DeleteLocalRef(local);
        }
    }
    g.ok = g.identifier && g.tryParse && g.containsId && g.registryGet && g.blockRegistry && g.isChunkLoaded &&
           g.getChunk && g.getBottomY && g.getTopY && g.getSection && g.sectionIsEmpty && g.sectionGetState &&
           g.getBlock;
    if (!g.ok) {
        status_ = "game classes not found";
    }
    return g.ok;
}

void BlockEsp::releaseTargets(JNIEnv* env) {
    for (Target& target : targets_) {
        if (target.block && env) env->DeleteGlobalRef(target.block);
        target.block = nullptr;
    }
    targets_.clear();
    if (lastMiss_ && env) env->DeleteGlobalRef(lastMiss_);
    lastMiss_ = nullptr;
}

// Turns the comma-separated list into Block objects, once per list change.
void BlockEsp::rebuildTargets(JNIEnv* env) {
    releaseTargets(env);
    appliedList_ = client::settings().blockEspList;

    std::string unknown;
    size_t start = 0;
    const std::string& list = appliedList_;
    while (start <= list.size() && targets_.size() < 32) {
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
                           env->CallBooleanMethod(g.blockRegistry, g.containsId, identifier) == JNI_TRUE;
        jobject block = known && !env->ExceptionCheck()
                            ? env->CallObjectMethod(g.blockRegistry, g.registryGet, identifier)
                            : nullptr;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            block = nullptr;
        }
        if (block) {
            Target target;
            target.id = id;
            target.label = id.substr(id.find(':') + 1);
            std::replace(target.label.begin(), target.label.end(), '_', ' ');
            target.block = env->NewGlobalRef(block);
            target.color = colorFor(id);
            targets_.push_back(std::move(target));
        } else {
            unknown += (unknown.empty() ? "" : ", ") + id.substr(id.find(':') + 1);
        }
        VP_JNI_POP(env, nullptr);
    }

    found_.clear();
    pending_.clear();
    restartSweep();
    char line[160];
    snprintf(line, sizeof(line), "%d block type%s", static_cast<int>(targets_.size()),
             targets_.size() == 1 ? "" : "s");
    status_ = line;
    if (!unknown.empty()) status_ += "  Ã‚Â·  unknown: " + unknown;
}

void BlockEsp::restartSweep() {
    sweeping_ = false;  // the next tick starts a new sweep around the player
}

void BlockEsp::onEnable(JNIEnv*) {
    appliedList_.clear();  // re-resolve on the first tick
    found_.clear();
    pending_.clear();
    restartSweep();
}

void BlockEsp::releaseSweep(JNIEnv* env) {
    if (env && section_) env->DeleteGlobalRef(section_);
    if (env && chunk_) env->DeleteGlobalRef(chunk_);
    section_ = nullptr;
    chunk_ = nullptr;
    chunkValid_ = false;
}

void BlockEsp::onDisable(JNIEnv* env) {
    releaseTargets(env);
    releaseSweep(env);
    sweeping_ = false;
    found_.clear();
    pending_.clear();
    appliedList_.clear();
}

// ------------------------------------------------------------ storage search
namespace {

struct StorageIds {
    jclass chest = nullptr;
    jclass trapped = nullptr;
    jclass barrel = nullptr;
    jclass hopper = nullptr;
    jclass shulker = nullptr;
    jclass ender = nullptr;
    jclass stand = nullptr;
    jmethodID getBlockEntities = nullptr;  // WorldChunk.getBlockEntities() -> Map
    jmethodID mapValues = nullptr;
    jmethodID iterator = nullptr;          // Iterable.iterator()
    jmethodID bePos = nullptr;             // BlockEntity.getPos()
    jmethodID vx = nullptr;
    jmethodID vy = nullptr;
    jmethodID vz = nullptr;
    bool ok = false;
};
StorageIds st;

const char* storageName(int kind) {
    static const char* kNames[] = {"Chest", "Trapped Chest", "Barrel", "Hopper", "Shulker Box", "Ender Chest",
                                   "Armor Stand"};
    return kNames[kind];
}

ImU32 storageColor(int kind) {
    static const ImU32 kColors[] = {
        IM_COL32(126, 176, 232, 255),  // chest
        IM_COL32(240, 110, 80, 255),   // trapped chest
        IM_COL32(200, 150, 95, 255),   // barrel
        IM_COL32(170, 175, 185, 255),  // hopper
        IM_COL32(186, 120, 255, 255),  // shulker
        IM_COL32(60, 200, 170, 255),   // ender chest
        IM_COL32(245, 140, 190, 255),  // armor stand
    };
    return kColors[kind];
}

} // namespace

bool BlockEsp::resolveStorageIds() {
    if (st.ok) return true;
    JavaVm& j = java();
    st.chest = j.findClass(kChestEntity);
    st.trapped = j.findClass(kTrappedChestEntity);
    st.barrel = j.findClass(kBarrelEntity);
    st.hopper = j.findClass(kHopperEntity);
    st.shulker = j.findClass(kShulkerBoxEntity);
    st.ender = j.findClass(kEnderChestEntity);
    st.stand = j.findClass(kArmorStandEntity);
    st.getBlockEntities = j.method(j.findClass(kWorldChunk), kChunkGetBlockEntities);
    st.mapValues = j.method(j.findClass(kJavaMap), kMapValues);
    st.iterator = j.method(j.findClass(kJavaIterable), kIterableIterator);
    st.bePos = j.method(j.findClass(kBlockEntity), kBlockEntityGetPos);
    jclass vec3i = j.findClass(kVec3i);
    st.vx = j.method(vec3i, kVec3iGetX);
    st.vy = j.method(vec3i, kVec3iGetY);
    st.vz = j.method(vec3i, kVec3iGetZ);
    // Chest classes are only loaded once the game has used one; the rest are required.
    st.ok = st.getBlockEntities && st.mapValues && st.iterator && st.bePos && st.vx && st.vy && st.vz;
    if (!st.ok) status_ = "storage classes not found";
    return st.ok;
}

void BlockEsp::tickStorage(JNIEnv* env, jobject world) {
    const client::Settings& s = client::settings();
    const Game::Ids& ids = game().ids();
    if (!ids.iterHasNext || !ids.iterNext) return;

    // Classes that were not loaded yet (no chest seen so far) are retried each pass.
    if (!st.chest) st.chest = java().findClass(kChestEntity);
    if (!st.trapped) st.trapped = java().findClass(kTrappedChestEntity);
    if (!st.barrel) st.barrel = java().findClass(kBarrelEntity);
    if (!st.hopper) st.hopper = java().findClass(kHopperEntity);
    if (!st.shulker) st.shulker = java().findClass(kShulkerBoxEntity);
    if (!st.ender) st.ender = java().findClass(kEnderChestEntity);

    if (!storageSweeping_) {
        const PlayerInfo& self = game().snapshot().self;
        const int pcx = static_cast<int>(std::floor(self.x)) >> 4;
        const int pcz = static_cast<int>(std::floor(self.z)) >> 4;
        const int r = std::clamp(s.blockEspStorageChunks, 2, 32);
        storageChunks_.clear();
        for (int dx = -r; dx <= r; ++dx) {
            for (int dz = -r; dz <= r; ++dz) {
                if (dx * dx + dz * dz <= r * r) storageChunks_.emplace_back(pcx + dx, pcz + dz);
            }
        }
        // Nearest chunks first, so close storage shows up at once.
        std::sort(storageChunks_.begin(), storageChunks_.end(), [&](const auto& a, const auto& b) {
            const int da = (a.first - pcx) * (a.first - pcx) + (a.second - pcz) * (a.second - pcz);
            const int db = (b.first - pcx) * (b.first - pcx) + (b.second - pcz) * (b.second - pcz);
            return da < db;
        });
        storageCursor_ = 0;
        storagePending_.clear();
        storageSweeping_ = true;
    }

    // 64 chunks a tick: a 12-chunk radius (~450 chunks) refreshes in about a third of a second.
    for (int n = 0; n < 64 && storageCursor_ < storageChunks_.size(); ++n) {
        const auto [cx, cz] = storageChunks_[storageCursor_++];
        VP_JNI_PUSH(env, 32);
        const bool loaded = env->CallBooleanMethod(world, g.isChunkLoaded, cx, cz) == JNI_TRUE;
        jobject chunk = loaded && !env->ExceptionCheck() ? env->CallObjectMethod(world, g.getChunk, cx, cz) : nullptr;
        jobject map = chunk && !env->ExceptionCheck() ? env->CallObjectMethod(chunk, st.getBlockEntities) : nullptr;
        jobject values = map && !env->ExceptionCheck() ? env->CallObjectMethod(map, st.mapValues) : nullptr;
        jobject iterator = values && !env->ExceptionCheck() ? env->CallObjectMethod(values, st.iterator) : nullptr;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            iterator = nullptr;
        }
        for (int guard = 0; iterator && guard < 1024; ++guard) {
            const bool more = env->CallBooleanMethod(iterator, ids.iterHasNext) == JNI_TRUE;
            if (env->ExceptionCheck() || !more) break;
            jobject be = env->CallObjectMethod(iterator, ids.iterNext);
            if (env->ExceptionCheck()) break;
            if (!be) continue;

            int kind = -1;
            auto is = [&](jclass c) { return c && env->IsInstanceOf(be, c) == JNI_TRUE; };
            if (s.blockEspChests && is(st.trapped)) kind = static_cast<int>(StorageKind::TrappedChest);
            else if (s.blockEspChests && is(st.chest)) kind = static_cast<int>(StorageKind::Chest);
            else if (s.blockEspChests && is(st.barrel)) kind = static_cast<int>(StorageKind::Barrel);
            else if (s.blockEspHoppers && is(st.hopper)) kind = static_cast<int>(StorageKind::Hopper);
            else if (s.blockEspShulkers && is(st.shulker)) kind = static_cast<int>(StorageKind::Shulker);
            else if (s.blockEspShulkers && is(st.ender)) kind = static_cast<int>(StorageKind::EnderChest);

            if (kind >= 0 && storagePending_.size() < 2048) {
                jobject pos = env->CallObjectMethod(be, st.bePos);
                if (pos && !env->ExceptionCheck()) {
                    const int x = env->CallIntMethod(pos, st.vx);
                    const int y = env->CallIntMethod(pos, st.vy);
                    const int z = env->CallIntMethod(pos, st.vz);
                    if (!env->ExceptionCheck()) {
                        storagePending_.push_back(StorageNode{static_cast<double>(x), static_cast<double>(y),
                                                              static_cast<double>(z), static_cast<StorageKind>(kind)});
                    }
                }
                if (pos) env->DeleteLocalRef(pos);
            }
            env->DeleteLocalRef(be);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
        VP_JNI_POP(env, nullptr);
    }

    if (storageCursor_ >= storageChunks_.size()) {
        storageFound_.swap(storagePending_);  // pass complete
        storagePending_.clear();
        storageSweeping_ = false;
    }
}

void BlockEsp::scanStands(JNIEnv* env, jobject world) {
    const client::Settings& s = client::settings();
    const Game::Ids& ids = game().ids();
    stands_.clear();
    if (!s.blockEspStands || !st.stand || !ids.getEntities || !ids.iterHasNext || !ids.iterNext || !ids.getX) return;
    const PlayerInfo& self = game().snapshot().self;
    const double range = std::clamp(s.blockEspStorageChunks, 2, 32) * 16.0;

    VP_JNI_PUSH(env, 16);
    jobject iterable = env->CallObjectMethod(world, ids.getEntities);
    jobject iterator = iterable && !env->ExceptionCheck() ? env->CallObjectMethod(iterable, st.iterator) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        iterator = nullptr;
    }
    for (int guard = 0; iterator && guard < 4096; ++guard) {
        const bool more = env->CallBooleanMethod(iterator, ids.iterHasNext) == JNI_TRUE;
        if (env->ExceptionCheck() || !more) break;
        jobject entity = env->CallObjectMethod(iterator, ids.iterNext);
        if (env->ExceptionCheck()) break;
        if (!entity) continue;
        if (env->IsInstanceOf(entity, st.stand) == JNI_TRUE) {
            const double x = env->CallDoubleMethod(entity, ids.getX);
            const double y = env->CallDoubleMethod(entity, ids.getY);
            const double z = env->CallDoubleMethod(entity, ids.getZ);
            const double dx = x - self.x;
            const double dz = z - self.z;
            if (!env->ExceptionCheck() && dx * dx + dz * dz <= range * range && stands_.size() < 512) {
                stands_.push_back(StorageNode{x, y, z, StorageKind::ArmorStand});
            }
        }
        env->DeleteLocalRef(entity);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    VP_JNI_POP(env, nullptr);
}

void BlockEsp::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    const client::Settings& s = client::settings();
    jobject world = game().currentWorld(env);
    if (!world) return;

    if (s.blockEspStorage && resolveStorageIds()) {
        tickStorage(env, world);
        if (game().snapshot().tick % 10 == 0) scanStands(env, world);
    } else {
        storageFound_.clear();
        storagePending_.clear();
        stands_.clear();
        storageSweeping_ = false;
    }

    if (appliedList_ != s.blockEspList) rebuildTargets(env);
    if (targets_.empty()) {
        found_.clear();
    } else {
        tickOres(env, world);
    }
    env->DeleteLocalRef(world);
}

void BlockEsp::tickOres(JNIEnv* env, jobject world) {
    const client::Settings& s = client::settings();

    // ---- start a sweep: list the sections overlapping the cube around the player
    if (!sweeping_) {
        releaseSweep(env);
        const int bottomY = env->CallIntMethod(world, g.getBottomY);
        const int topY = env->CallIntMethod(world, g.getTopY);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return;
        }
        const PlayerInfo& self = game().snapshot().self;
        const int ox = static_cast<int>(std::floor(self.x));
        const int oy = static_cast<int>(std::floor(self.y));
        const int oz = static_cast<int>(std::floor(self.z));
        const int r = std::clamp(static_cast<int>(s.blockEspRange), 8, 64);
        lo_[0] = ox - r;
        lo_[1] = std::max(bottomY, oy - r);
        lo_[2] = oz - r;
        hi_[0] = ox + r;
        hi_[1] = std::min(topY, oy + r);
        hi_[2] = oz + r;
        bottomSection_ = bottomY >> 4;

        sections_.clear();
        for (int cx = lo_[0] >> 4; cx <= hi_[0] >> 4; ++cx) {
            for (int cz = lo_[2] >> 4; cz <= hi_[2] >> 4; ++cz) {
                for (int sy = lo_[1] >> 4; sy <= hi_[1] >> 4; ++sy) {  // a column's sections share one chunk
                    sections_.push_back(SectionKey{cx, sy, cz});
                }
            }
        }
        sectionCursor_ = 0;
        skippedNow_ = 0;
        scannedNow_ = 0;
        pending_.clear();
        sweeping_ = true;
    }

    int budget = kBlocksPerTick;
    while (budget > 0 && sweeping_) {
        VP_JNI_PUSH(env, 64);

        // ---- open the next non-empty section
        if (!section_) {
            if (sectionCursor_ >= sections_.size()) {
                found_.swap(pending_);  // sweep complete
                pending_.clear();
                skipped_ = skippedNow_;
                scanned_ = scannedNow_;
                releaseSweep(env);
                sweeping_ = false;
                VP_JNI_POP(env, nullptr);
                break;
            }
            const SectionKey key = sections_[sectionCursor_];
            budget -= 16;  // a section check costs a few JNI calls

            if (!chunkValid_ || chunkKey_[0] != key.cx || chunkKey_[1] != key.cz) {
                if (chunk_) env->DeleteGlobalRef(chunk_);
                chunk_ = nullptr;
                chunkKey_[0] = key.cx;
                chunkKey_[1] = key.cz;
                chunkValid_ = true;
                const bool loaded = env->CallBooleanMethod(world, g.isChunkLoaded, key.cx, key.cz) == JNI_TRUE;
                jobject chunk = loaded && !env->ExceptionCheck() ? env->CallObjectMethod(world, g.getChunk, key.cx, key.cz)
                                                                 : nullptr;
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    chunk = nullptr;
                }
                if (chunk) chunk_ = env->NewGlobalRef(chunk);
            }

            jobject section = chunk_ ? env->CallObjectMethod(chunk_, g.getSection, key.sy - bottomSection_) : nullptr;
            bool empty = true;
            if (!env->ExceptionCheck() && section) {
                empty = env->CallBooleanMethod(section, g.sectionIsEmpty) == JNI_TRUE;
            }
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                empty = true;
            }
            if (empty) {
                ++skippedNow_;  // all air (or not loaded): nothing to find here
                ++sectionCursor_;
                VP_JNI_POP(env, nullptr);
                continue;
            }

            section_ = env->NewGlobalRef(section);
            ++scannedNow_;
            const int base[3] = {key.cx << 4, key.sy << 4, key.cz << 4};
            for (int a = 0; a < 3; ++a) {
                sLo_[a] = std::max(lo_[a], base[a]);
                sHi_[a] = std::min(hi_[a], base[a] + 15);
                cursor_[a] = sLo_[a];
            }
        }

        // ---- read blocks of the open section by local x/y/z
        for (int batch = 0; batch < 16 && budget > 0 && section_; ++batch, --budget) {
            const int x = cursor_[0];
            const int y = cursor_[1];
            const int z = cursor_[2];

            jobject state = env->CallObjectMethod(section_, g.sectionGetState, x & 15, y & 15, z & 15);
            jobject block = state && !env->ExceptionCheck() ? env->CallObjectMethod(state, g.getBlock) : nullptr;
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                block = nullptr;
            }
            if (block && !(lastMiss_ && env->IsSameObject(block, lastMiss_))) {
                int hit = -1;
                for (size_t t = 0; t < targets_.size(); ++t) {
                    if (env->IsSameObject(block, targets_[t].block)) {
                        hit = static_cast<int>(t);
                        break;
                    }
                }
                if (hit >= 0) {
                    if (pending_.size() < kMaxNodes) {
                        pending_.push_back(Node{x, y, z, static_cast<uint8_t>(hit)});
                    }
                } else {
                    if (lastMiss_) env->DeleteGlobalRef(lastMiss_);
                    lastMiss_ = env->NewGlobalRef(block);
                }
            }
            if (state) env->DeleteLocalRef(state);
            if (block) env->DeleteLocalRef(block);

            // Advance inside the section: y fastest, then z, then x.
            if (++cursor_[1] > sHi_[1]) {
                cursor_[1] = sLo_[1];
                if (++cursor_[2] > sHi_[2]) {
                    cursor_[2] = sLo_[2];
                    if (++cursor_[0] > sHi_[0]) {
                        env->DeleteGlobalRef(section_);
                        section_ = nullptr;
                        ++sectionCursor_;
                    }
                }
            }
        }
        VP_JNI_POP(env, nullptr);
    }
}

namespace {
const char* categoryOf(const std::string& id) {
    if (id.find("spawner") != std::string::npos) return "spawner";
    if (id.find("ancient_debris") != std::string::npos || id.find("netherite") != std::string::npos) return "valuable";
    if (id.find("shulker") != std::string::npos || id.find("chest") != std::string::npos || id.find("barrel") != std::string::npos || id.find("hopper") != std::string::npos) return "storage";
    if (id.find("dropper") != std::string::npos || id.find("dispenser") != std::string::npos || id.find("observer") != std::string::npos || id.find("piston") != std::string::npos || id.find("redstone") != std::string::npos) return "redstone";
    if (id.find("ore") != std::string::npos || id.find("debris") != std::string::npos) return "ore";
    return "block";
}
void drawTag(ImDrawList* drawList, ImVec2 anchor, ImU32 color, const char* text) {
    ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
    const ImVec2 size = font->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, text);
    const ImVec2 min(anchor.x - size.x * 0.5f - 10.0f, anchor.y);
    const ImVec2 max(anchor.x + size.x * 0.5f + 10.0f, anchor.y + 22.0f);
    drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.94f), 8.0f);
    drawList->AddRect(min, max, theme::alpha(color, 0.85f), 8.0f);
    drawList->AddRectFilled(ImVec2(min.x, min.y), ImVec2(min.x + 4.0f, max.y), color, 8.0f);
    drawList->AddText(font, 13.0f, ImVec2(min.x + 12.0f, min.y + (22.0f - size.y) * 0.5f), theme::kText, text);
}
} // namespace

void BlockEsp::inspectCrosshair(ImDrawList* drawList, ImVec2 display) {
    const ImVec2 origin(display.x * 0.5f, display.y * 0.5f + 26.0f);
    auto fail = [&](const char* msg) { drawTag(drawList, origin, theme::kAccent, msg); };
    JNIEnv* env = java().threadEnv(false);
    if (!env || !g.ok || !g.getBlock || !g.blockRegistry || !g.identifier) { fail("crosshair unread"); return; }
    static bool ready = false;
    static int cooldown = 0;
    static jfieldID crosshair = nullptr;
    static jmethodID getType = nullptr, getPos = nullptr, getState = nullptr, getId = nullptr, toString = nullptr;
    static jmethodID vx = nullptr, vy = nullptr, vz = nullptr;
    static jobject blockType = nullptr;
    if (!ready) {
        if (cooldown > 0) { --cooldown; fail("crosshair unread"); return; }
        JavaVm& j = java();
        const Game::Ids& ids = game().ids();
        crosshair = ids.mcClass ? j.field(ids.mcClass, kFieldCrosshairTarget) : nullptr;
        getType = j.method(j.findClass(kHitResult), kHitResultGetType);
        getPos = j.method(j.findClass(kBlockHitResult), kBlockHitGetPos);
        getState = j.method(j.findClass(kBlockView), kGetBlockState);
        getId = j.method(j.findClass(kRegistry), kRegistryGetId);
        jclass vec = j.findClass(kVec3i);
        vx = j.method(vec, kVec3iGetX); vy = j.method(vec, kVec3iGetY); vz = j.method(vec, kVec3iGetZ);
        toString = env->GetMethodID(g.identifier, "toString", "()Ljava/lang/String;");
        env->ExceptionClear();
        jclass typeClass = j.findClass(kHitResultType);
        jfieldID field = typeClass ? j.field(typeClass, kHitTypeBlock) : nullptr;
        jobject local = field ? env->GetStaticObjectField(typeClass, field) : nullptr;
        env->ExceptionClear();
        if (local) { blockType = env->NewGlobalRef(local); env->DeleteLocalRef(local); }
        ready = crosshair && getType && getPos && getState && getId && toString && vx && vy && vz && blockType;
        if (!ready) { cooldown = 80; fail("crosshair unread"); return; }
    }
    jobject mc = game().mcObject();
    if (!mc) return;
    VP_JNI_PUSH(env, 24);
    jobject hit = env->GetObjectField(mc, crosshair);
    if (env->ExceptionCheck() || !hit) { env->ExceptionClear(); VP_JNI_POP(env, nullptr); fail("crosshair: nothing"); return; }
    jobject type = env->CallObjectMethod(hit, getType);
    if (env->ExceptionCheck() || !type || !env->IsSameObject(type, blockType)) { env->ExceptionClear(); VP_JNI_POP(env, nullptr); fail("crosshair: not a block"); return; }
    jobject pos = env->CallObjectMethod(hit, getPos);
    jobject world = game().currentWorld(env);
    jobject state = pos && world && !env->ExceptionCheck() ? env->CallObjectMethod(world, getState, pos) : nullptr;
    jobject block = state && !env->ExceptionCheck() ? env->CallObjectMethod(state, g.getBlock) : nullptr;
    jobject ident = block && !env->ExceptionCheck() ? env->CallObjectMethod(g.blockRegistry, getId, block) : nullptr;
    jstring text = ident && !env->ExceptionCheck() ? static_cast<jstring>(env->CallObjectMethod(ident, toString)) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); text = nullptr; }
    std::string id = "unknown";
    if (text) { const char* utf = env->GetStringUTFChars(text, nullptr); if (utf) { id = utf; env->ReleaseStringUTFChars(text, utf); } }
    const int x = pos ? env->CallIntMethod(pos, vx) : 0;
    const int y = pos ? env->CallIntMethod(pos, vy) : 0;
    const int z = pos ? env->CallIntMethod(pos, vz) : 0;
    bool tracked = false;
    if (block) { for (const Target& target : targets_) { if (target.block && env->IsSameObject(block, target.block)) { tracked = true; break; } } }
    VP_JNI_POP(env, nullptr);
    std::string pretty = id;
    const size_t colon = pretty.find(':');
    if (colon != std::string::npos) pretty = pretty.substr(colon + 1);
    for (char& ch : pretty) if (ch == '_') ch = ' ';
    const CameraState& cam = game().snapshot().camera;
    const double dx = x + 0.5 - cam.x, dy = y + 0.5 - cam.y, dz = z + 0.5 - cam.z;
    const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    char top[160]; char bot[192];
    snprintf(top, sizeof(top), "looking at  %s", pretty.c_str());
    snprintf(bot, sizeof(bot), "%s  |  %s  |  %.1fm  |  %d %d %d", categoryOf(id), tracked ? "tracked" : "not listed", dist, x, y, z);
    drawTag(drawList, origin, colorFor(id), top);
    drawTag(drawList, ImVec2(origin.x, origin.y + 26.0f), colorFor(id), bot);
}

void BlockEsp::onRender3D(ImDrawList* drawList, ImVec2 display) {
    const client::Settings& s = client::settings();
    const CameraState& camera = game().snapshot().camera;
    inspectCrosshair(drawList, display);

    // Nearest first, so labels go to the closest blocks.
    struct Drawn {
        const Node* node;
        double distance;
    };
    std::vector<Drawn> order;
    order.reserve(found_.size());
    for (const Node& node : found_) {
        if (node.target >= targets_.size()) continue;
        const double dx = node.x + 0.5 - camera.x;
        const double dy = node.y + 0.5 - camera.y;
        const double dz = node.z + 0.5 - camera.z;
        order.push_back({&node, std::sqrt(dx * dx + dy * dy + dz * dz)});
    }
    std::sort(order.begin(), order.end(), [](const Drawn& a, const Drawn& b) { return a.distance < b.distance; });

    int labels = 0;
    const float focus = s.blockEspFocus;
    std::vector<ImVec2> usedLabels;
    int boxes = 0;
    int tracers = 0;
    for (const Drawn& drawn : order) {
        if (focus > 0.0f && drawn.distance > focus) break;
        if (boxes >= s.blockEspMaxBoxes) break;
        const Node& n = *drawn.node;
        const Target& target = targets_[n.target];
        const ImU32 color = target.color;
        const double inset = 0.01;
        drawFilledBox(drawList, Vec3{n.x + inset, n.y + inset, n.z + inset},
                      Vec3{n.x + 1 - inset, n.y + 1 - inset, n.z + 1 - inset}, theme::alpha(color, 0.95f),
                      theme::alpha(color, s.blockEspFill));
        ++boxes;

        if (s.blockEspTracers && tracers < s.blockEspMaxTracers) {
            ImVec2 end{};
            if (tracerEnd(Vec3{n.x + 0.5, n.y + 0.5, n.z + 0.5}, end)) {
                drawList->AddLine(ImVec2(display.x * 0.5f, display.y * 0.5f), end, theme::alpha(color, 0.55f), 1.2f);
                ++tracers;
            }
        }
        if (s.blockEspLabels && labels < s.blockEspMaxLabels) {
            ImVec2 anchor{};
            float depth = 0.0f;
            if (worldToScreen(Vec3{n.x + 0.5, n.y + 1.4, n.z + 0.5}, anchor, depth)) {
                char text[160];
                int cluster = 0;
                for (const Node& other : found_) {
                    if (other.target != n.target) continue;
                    const int ddx = other.x - n.x, ddy = other.y - n.y, ddz = other.z - n.z;
                    if (ddx * ddx + ddy * ddy + ddz * ddz <= 36) ++cluster;
                }
                snprintf(text, sizeof(text), "%s  %.0fm", target.label.c_str(), drawn.distance);
                ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
                const ImVec2 size = font->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, text);
                const ImVec2 min(anchor.x - size.x * 0.5f - 8.0f, anchor.y - 9.0f);
                const ImVec2 max(anchor.x + size.x * 0.5f + 8.0f, anchor.y + 9.0f);
                bool clash = false;
                for (const ImVec2& other : usedLabels) {
                    if (std::fabs(other.x - anchor.x) < 46.0f && std::fabs(other.y - anchor.y) < 20.0f) { clash = true; break; }
                }
                if (!clash) {
                    usedLabels.push_back(anchor);
                drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.90f), 8.0f);
                drawList->AddRect(min, max, theme::alpha(color, 0.55f), 8.0f);
                drawList->AddText(font, 12.0f, ImVec2(min.x + 8.0f, min.y + (18.0f - size.y) * 0.5f), theme::kText, text);
                ++labels;
                }
            }
        }
    }

    // ---- storage + armor stands
    if (!s.blockEspStorage) return;
    struct StoreDrawn {
        const StorageNode* node;
        double distance;
    };
    std::vector<StoreDrawn> stores;
    stores.reserve(storageFound_.size() + stands_.size());
    for (const auto* list : {&storageFound_, &stands_}) {
        for (const StorageNode& node : *list) {
            const bool stand = node.kind == StorageKind::ArmorStand;
            const double cx = stand ? node.x : node.x + 0.5;
            const double cz = stand ? node.z : node.z + 0.5;
            const double dx = cx - camera.x;
            const double dy = node.y + 0.5 - camera.y;
            const double dz = cz - camera.z;
            stores.push_back({&node, std::sqrt(dx * dx + dy * dy + dz * dz)});
        }
    }
    std::sort(stores.begin(), stores.end(),
              [](const StoreDrawn& a, const StoreDrawn& b) { return a.distance < b.distance; });

    int storeLabels = 0;
    for (const StoreDrawn& drawn : stores) {
        if (focus > 0.0f && drawn.distance > focus) break;
        if (boxes >= s.blockEspMaxBoxes) break;
        const StorageNode& n = *drawn.node;
        const int kind = static_cast<int>(n.kind);
        const ImU32 color = storageColor(kind);
        Vec3 lo{};
        Vec3 hi{};
        if (n.kind == StorageKind::ArmorStand) {
            lo = Vec3{n.x - 0.3, n.y, n.z - 0.3};
            hi = Vec3{n.x + 0.3, n.y + 1.98, n.z + 0.3};
        } else if (n.kind == StorageKind::Hopper || n.kind == StorageKind::Barrel || n.kind == StorageKind::Shulker) {
            lo = Vec3{n.x + 0.01, n.y + 0.01, n.z + 0.01};
            hi = Vec3{n.x + 0.99, n.y + 0.99, n.z + 0.99};
        } else {  // chests are a little smaller than a block
            lo = Vec3{n.x + 0.0625, n.y, n.z + 0.0625};
            hi = Vec3{n.x + 0.9375, n.y + 0.875, n.z + 0.9375};
        }
        drawFilledBox(drawList, lo, hi, theme::alpha(color, 0.95f), theme::alpha(color, s.blockEspFill));
        ++boxes;

        const Vec3 middle{(lo.x + hi.x) * 0.5, (lo.y + hi.y) * 0.5, (lo.z + hi.z) * 0.5};
        if (s.blockEspTracers && tracers < s.blockEspMaxTracers) {
            ImVec2 end{};
            if (tracerEnd(middle, end)) {
                drawList->AddLine(ImVec2(display.x * 0.5f, display.y * 0.5f), end, theme::alpha(color, 0.55f), 1.2f);
                ++tracers;
            }
        }
        if (s.blockEspLabels && storeLabels < s.blockEspMaxLabels) {
            ImVec2 anchor{};
            float depth = 0.0f;
            if (worldToScreen(Vec3{middle.x, hi.y + 0.45, middle.z}, anchor, depth)) {
                char text[160];
                snprintf(text, sizeof(text), "%s  %.0fm", storageName(kind), drawn.distance);
                ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
                const ImVec2 size = font->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, text);
                const ImVec2 min(anchor.x - size.x * 0.5f - 8.0f, anchor.y - 9.0f);
                const ImVec2 max(anchor.x + size.x * 0.5f + 8.0f, anchor.y + 9.0f);
                drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.90f), 8.0f);
                drawList->AddRect(min, max, theme::alpha(color, 0.55f), 8.0f);
                drawList->AddText(font, 12.0f, ImVec2(min.x + 8.0f, min.y + (18.0f - size.y) * 0.5f), theme::kText, text);
                ++storeLabels;
            }
        }
    }
}

void BlockEsp::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::InputTextWithHint("##blocklist", "diamond_ore, ancient_debris ...", s.blockEspList, sizeof(s.blockEspList));
    ImGui::SliderFloat("##berange", &s.blockEspRange, 8.0f, 64.0f, "range %.0f blocks");
    ImGui::SliderFloat("##befill", &s.blockEspFill, 0.0f, 0.5f, "fill %.2f");
    ImGui::PopItemWidth();
    ImGui::SliderFloat("##befocus", &s.blockEspFocus, 8.0f, 64.0f, "draw within %.0f blocks");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Anything past this is scanned but not drawn - keeps the screen readable");
    ImGui::SliderInt("##bemax", &s.blockEspMaxBoxes, 16, 400, "max boxes %d");
    ImGui::SliderInt("##betrace", &s.blockEspMaxTracers, 0, 40, "max tracers %d");
    ImGui::SliderInt("##belabel", &s.blockEspMaxLabels, 0, 30, "max labels %d");
    ImGui::Checkbox("Tracers", &s.blockEspTracers);
    ImGui::Checkbox("Labels + coords", &s.blockEspLabels);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Name and distance, nearest blocks only, no overlap");

    ImGui::Separator();
    ImGui::Checkbox("Auto search storage", &s.blockEspStorage);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Finds chests, barrels, hoppers, shulkers, ender chests and armor stands\n"
                          "in every loaded chunk around you (up to your render distance)");
    }
    if (s.blockEspStorage) {
        ImGui::Checkbox("Chests + barrels", &s.blockEspChests);
        ImGui::Checkbox("Hoppers", &s.blockEspHoppers);
        ImGui::Checkbox("Shulkers + ender chests", &s.blockEspShulkers);
        ImGui::Checkbox("Armor stands", &s.blockEspStands);
        ImGui::PushItemWidth(-1.0f);
        ImGui::SliderInt("##bechunks", &s.blockEspStorageChunks, 2, 32, "range %d chunks");
        ImGui::PopItemWidth();
        int counts[7] = {};
        for (const StorageNode& n : storageFound_) ++counts[static_cast<int>(n.kind)];
        counts[6] = static_cast<int>(stands_.size());
        ImGui::TextDisabled("%d chests  %d barrels  %d hoppers", counts[0] + counts[1], counts[2], counts[3]);
        ImGui::TextDisabled("%d shulkers  %d ender chests  %d stands", counts[4], counts[5], counts[6]);
    }
    ImGui::Separator();
    ImGui::TextDisabled("Ores / block list");

    char line[96];
    snprintf(line, sizeof(line), "%d found%s", static_cast<int>(found_.size()),
             found_.size() >= kMaxNodes ? " (capped)" : "");
    ImGui::TextDisabled("%s", line);
    snprintf(line, sizeof(line), "last sweep: %d sections read, %d empty skipped", scanned_, skipped_);
    ImGui::TextDisabled("%s", line);
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
    ImGui::TextDisabled("Remote worlds: received chunks only");
}

} // namespace vp::features

