#include "client/features/spawnerfinder.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace vp::features {
namespace {

using namespace vp::mc;

constexpr size_t kMaxNodes = 2048;
constexpr int kChunksPerTick = 8;

struct Ids {
    jmethodID isChunkLoaded = nullptr;
    jmethodID getChunk = nullptr;
    jmethodID getBlockEntities = nullptr;
    jmethodID mapValues = nullptr;
    jmethodID iterableIterator = nullptr;
    jmethodID iterHasNext = nullptr;
    jmethodID iterNext = nullptr;
    jmethodID bePos = nullptr;
    jmethodID vx = nullptr;
    jmethodID vy = nullptr;
    jmethodID vz = nullptr;
    jmethodID blockPosOfFloored = nullptr;
    jmethodID getBlockState = nullptr;
    jmethodID getBlock = nullptr;
    jclass identifier = nullptr;
    jmethodID tryParse = nullptr;
    jmethodID containsId = nullptr;
    jmethodID registryGet = nullptr;
    jobject blockRegistry = nullptr;
    bool ok = false;
};
Ids g;

jclass blockPosClass_ = nullptr;

} // namespace

SpawnerFinder::SpawnerFinder()
    : Module("SpawnerFinder", "Spawner piles through walls", client::Category::World,
             &client::settings().spawnerFinderEnabled) {}

bool SpawnerFinder::resolveIds(JNIEnv* env) {
    if (g.ok) return true;
    JavaVm& j = java();
    g.isChunkLoaded = j.method(j.findClass(kWorldView), kWorldIsChunkLoaded);
    jclass world = j.findClass(kWorld);
    g.getChunk = world ? j.method(world, kWorldGetChunk) : nullptr;
    g.getBlockState = world ? j.method(world, kGetBlockState) : nullptr;
    g.getBlockEntities = j.method(j.findClass(kWorldChunk), kChunkGetBlockEntities);
    jclass map = j.findClass(kJavaMap);
    g.mapValues = map ? j.method(map, kMapValues) : nullptr;
    jclass iterable = j.findClass(kJavaIterable);
    g.iterableIterator = iterable ? j.method(iterable, kIterableIterator) : nullptr;
    jclass iterator = j.findClass(kJavaIterator);
    g.iterHasNext = iterator ? j.method(iterator, kIteratorHasNext) : nullptr;
    g.iterNext = iterator ? j.method(iterator, kIteratorNext) : nullptr;
    g.bePos = j.method(j.findClass(kBlockEntity), kBlockEntityGetPos);
    jclass vec3i = j.findClass(kVec3i);
    g.vx = vec3i ? j.method(vec3i, kVec3iGetX) : nullptr;
    g.vy = vec3i ? j.method(vec3i, kVec3iGetY) : nullptr;
    g.vz = vec3i ? j.method(vec3i, kVec3iGetZ) : nullptr;
    blockPosClass_ = j.findClass(kBlockPos);
    jclass blockPos = blockPosClass_;
    g.blockPosOfFloored = blockPos ? j.method(blockPos, kBlockPosOfFloored) : nullptr;
    g.getBlock = j.method(j.findClass(kBlockState), kStateGetBlock);
    g.identifier = j.findClass(kIdentifier);
    g.tryParse = g.identifier ? j.method(g.identifier, kIdentifierTryParse) : nullptr;
    jclass registry = j.findClass(kRegistry);
    g.containsId = registry ? j.method(registry, kRegistryContainsId) : nullptr;
    g.registryGet = registry ? j.method(registry, kRegistryGet) : nullptr;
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
    g.ok = g.isChunkLoaded && g.getChunk && g.getBlockState && g.getBlockEntities && g.mapValues &&
           g.iterableIterator && g.iterHasNext && g.iterNext && g.bePos && g.vx && g.vy && g.vz &&
           g.blockPosOfFloored && g.getBlock && g.identifier && g.tryParse && g.containsId && g.registryGet &&
           g.blockRegistry;
    if (!g.ok) status_ = "game classes not found";
    return g.ok;
}
void SpawnerFinder::releaseSpawner(JNIEnv* env) {
    if (spawner_ && env) env->DeleteGlobalRef(spawner_);
    if (trialSpawner_ && env) env->DeleteGlobalRef(trialSpawner_);
    spawner_ = nullptr;
    trialSpawner_ = nullptr;
}

void SpawnerFinder::restart() {
    found_.clear();
    chunks_.clear();
    cursor_ = 0;
    passes_ = 0;

    const int radius = std::clamp(client::settings().spawnerFinderChunks, 2, 16);
    const PlayerInfo& self = game().snapshot().self;
    const int cx0 = static_cast<int>(std::floor(self.x)) >> 4;
    const int cz0 = static_cast<int>(std::floor(self.z)) >> 4;
    for (int dz = -radius; dz <= radius; ++dz) {
        for (int dx = -radius; dx <= radius; ++dx) {
            chunks_.push_back({cx0 + dx, cz0 + dz});
        }
    }
}

void SpawnerFinder::onEnable(JNIEnv* env) {
    releaseSpawner(env);
    restart();
}

void SpawnerFinder::onDisable(JNIEnv* env) {
    releaseSpawner(env);
    found_.clear();
    chunks_.clear();
    status_.clear();
}

void SpawnerFinder::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    if (!spawner_ || !trialSpawner_) {
        VP_JNI_PUSH(env, 16);
        auto resolveBlock = [&](const char* name) -> jobject {
            jstring text = env->NewStringUTF(name);
            jobject id = text ? env->CallStaticObjectMethod(g.identifier, g.tryParse, text) : nullptr;
            const bool known = id && !env->ExceptionCheck() &&
                               env->CallBooleanMethod(g.blockRegistry, g.containsId, id) == JNI_TRUE;
            jobject block = known && !env->ExceptionCheck()
                                ? env->CallObjectMethod(g.blockRegistry, g.registryGet, id)
                                : nullptr;
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                block = nullptr;
            }
            return block ? env->NewGlobalRef(block) : nullptr;
        };
        if (!spawner_) spawner_ = resolveBlock("minecraft:spawner");
        if (!trialSpawner_) trialSpawner_ = resolveBlock("minecraft:trial_spawner");
        VP_JNI_POP(env, nullptr);
        char line[96];
        snprintf(line, sizeof(line), "%s%s%s", spawner_ ? "spawner" : "",
                 spawner_ && trialSpawner_ ? " + " : "", trialSpawner_ ? "trial spawner" : "");
        status_ = line[0] ? line : "no spawner block";
    }
    if (chunks_.empty()) restart();
    jobject world = game().currentWorld(env);
    if (!world) return;
    tickScan(env, world);
    env->DeleteLocalRef(world);
}

void SpawnerFinder::tickScan(JNIEnv* env, jobject world) {
    if (chunks_.empty()) return;
    int budget = kChunksPerTick;
    while (budget-- > 0 && !chunks_.empty()) {
        if (cursor_ >= chunks_.size()) {
            cursor_ = 0;
            ++passes_;
            break;
        }
        const auto chunkPos = chunks_[cursor_++];
        VP_JNI_PUSH(env, 512);

        const bool loaded = env->CallBooleanMethod(world, g.isChunkLoaded, chunkPos.first, chunkPos.second) == JNI_TRUE;
        jobject chunk = loaded && !env->ExceptionCheck()
                            ? env->CallObjectMethod(world, g.getChunk, chunkPos.first, chunkPos.second)
                            : nullptr;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            chunk = nullptr;
        }
        if (!chunk) {
            VP_JNI_POP(env, nullptr);
            continue;
        }

        jobject map = env->CallObjectMethod(chunk, g.getBlockEntities);
        jobject values = map && !env->ExceptionCheck() ? env->CallObjectMethod(map, g.mapValues) : nullptr;
        jobject iterator = values && !env->ExceptionCheck()
                               ? env->CallObjectMethod(values, g.iterableIterator)
                               : nullptr;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            iterator = nullptr;
        }

        int guard = 0;
        auto visit = [&](jobject entity) {
            jobject pos = env->CallObjectMethod(entity, g.bePos);
            if (env->ExceptionCheck() || !pos) {
                env->ExceptionClear();
                return;
            }
            const jint x = env->CallIntMethod(pos, g.vx);
            const jint y = env->CallIntMethod(pos, g.vy);
            const jint z = env->CallIntMethod(pos, g.vz);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                return;
            }
            jobject blockPos = env->CallStaticObjectMethod(blockPosClass_, g.blockPosOfFloored,
                                                           static_cast<jdouble>(x) + 0.5,
                                                           static_cast<jdouble>(y) + 0.5,
                                                           static_cast<jdouble>(z) + 0.5);
            jobject state = blockPos && !env->ExceptionCheck()
                                ? env->CallObjectMethod(world, g.getBlockState, blockPos)
                                : nullptr;
            jobject block = state && !env->ExceptionCheck() ? env->CallObjectMethod(state, g.getBlock) : nullptr;
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                block = nullptr;
            }

            bool trial = false;
            bool hit = false;
            if (block && spawner_ && env->IsSameObject(block, spawner_)) hit = true;
            if (!hit && block && trialSpawner_ && env->IsSameObject(block, trialSpawner_)) {
                hit = true;
                trial = true;
            }
            if (hit && found_.size() < kMaxNodes) {
                bool duplicate = false;
                for (const Node& node : found_) {
                    if (node.x == x && node.y == y && node.z == z) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate) found_.push_back(Node{x, y, z, trial});
            }
        };

        while (iterator && guard++ < 4096) {
            VP_JNI_PUSH(env, 16);
            const bool hasNext = env->CallBooleanMethod(iterator, g.iterHasNext) == JNI_TRUE;
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                VP_JNI_POP(env, nullptr);
                break;
            }
            if (!hasNext) {
                VP_JNI_POP(env, nullptr);
                break;
            }
            jobject entity = env->CallObjectMethod(iterator, g.iterNext);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                VP_JNI_POP(env, nullptr);
                break;
            }
            if (entity) visit(entity);
            VP_JNI_POP(env, nullptr);
        }
        VP_JNI_POP(env, nullptr);
    }
}

void SpawnerFinder::onRender3D(ImDrawList* drawList, ImVec2 display) {
    (void)display;
    const CameraState& camera = game().snapshot().camera;

    struct Drawn { const Node* node; double distance; };
    std::vector<Drawn> order;
    order.reserve(found_.size());
    for (const Node& node : found_) {
        const double dx = node.x + 0.5 - camera.x;
        const double dy = node.y + 0.5 - camera.y;
        const double dz = node.z + 0.5 - camera.z;
        order.push_back({&node, std::sqrt(dx * dx + dy * dy + dz * dz)});
    }
    std::sort(order.begin(), order.end(), [](const Drawn& a, const Drawn& b) { return a.distance < b.distance; });

    int labels = 0;
    for (const Drawn& drawn : order) {
        const Node& node = *drawn.node;
        const ImU32 color = node.trial ? IM_COL32(150, 210, 255, 255) : IM_COL32(186, 120, 255, 255);
        drawFilledBox(drawList, Vec3{node.x + 0.02, node.y + 0.02, node.z + 0.02},
                      Vec3{node.x + 0.98, node.y + 0.98, node.z + 0.98}, theme::alpha(color, 0.95f),
                      theme::alpha(color, 0.3f));
        if (labels < 8) {
            ImVec2 anchor{};
            float depth = 0.0f;
            if (worldToScreen(Vec3{node.x + 0.5, node.y + 1.4, node.z + 0.5}, anchor, depth)) {
                char text[128];
                snprintf(text, sizeof(text), "%s %d %d %d  %.0fm", node.trial ? "trial" : "spawner", node.x, node.y,
                         node.z, drawn.distance);
                ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
                const ImVec2 size = font->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, text);
                const ImVec2 min(anchor.x - size.x * 0.5f - 8.0f, anchor.y - 9.0f);
                const ImVec2 max(anchor.x + size.x * 0.5f + 8.0f, anchor.y + 9.0f);
                drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.92f), 8.0f);
                drawList->AddRect(min, max, theme::alpha(color, 0.6f), 8.0f);
                drawList->AddText(font, 12.0f, ImVec2(min.x + 8.0f, min.y + (18.0f - size.y) * 0.5f),
                                  theme::kText, text);
                ++labels;
            }
        }
    }
}

void SpawnerFinder::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::SliderInt("##sfradius", &s.spawnerFinderChunks, 2, 16, "radius %d chunks");
    ImGui::PopItemWidth();
    ImGui::Separator();
    ImGui::TextDisabled("%d found  -  pass %d", static_cast<int>(found_.size()), passes_);
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
    if (ImGui::Button("Rescan", ImVec2(-1.0f, 0.0f))) restart();
}

} // namespace vp::features
