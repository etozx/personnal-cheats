#include "client/features/lightfinder.h"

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

constexpr int kBlocksPerTick = 3072;
constexpr size_t kMaxNodes = 4000;
constexpr int kMaxChunks = 512;

struct Light {
    const char* id;
    int weight;
};

// Light-emitting blocks only. Glow lichen is excluded on purpose.
static const Light kLights[] = {
    {"soul_lantern", 8},  {"glowstone", 8},          {"sea_lantern", 8},
    {"ochre_froglight", 8}, {"verdant_froglight", 8}, {"pearlescent_froglight", 8},
    {"soul_torch", 7},    {"soul_wall_torch", 7},    {"lantern", 7},
    {"shroomlight", 7},   {"campfire", 7},           {"soul_campfire", 7},
    {"redstone_torch", 7}, {"end_rod", 7},           {"torch", 6},
    {"wall_torch", 6},    {"jack_o_lantern", 6},     {"copper_bulb", 6},
    {"candle", 5},
};

struct Ids {
    jmethodID tryParse = nullptr;
    jclass identifier = nullptr;
    jmethodID containsId = nullptr;
    jmethodID registryGet = nullptr;
    jobject blockRegistry = nullptr;
    jmethodID isChunkLoaded = nullptr;
    jmethodID getChunk = nullptr;
    jmethodID getBottomY = nullptr;
    jmethodID getTopY = nullptr;
    jmethodID getSection = nullptr;
    jmethodID sectionIsEmpty = nullptr;
    jmethodID sectionGetState = nullptr;
    jmethodID getBlock = nullptr;
    bool ok = false;
};
Ids g;

uint32_t colorFor(const std::string& id) {
    if (id.find("soul") != std::string::npos) return IM_COL32(90, 200, 220, 255);
    if (id.find("froglight") != std::string::npos) return IM_COL32(200, 240, 180, 255);
    if (id.find("redstone") != std::string::npos) return IM_COL32(240, 80, 80, 255);
    if (id.find("glowstone") != std::string::npos) return IM_COL32(250, 220, 130, 255);
    if (id.find("sea_lantern") != std::string::npos) return IM_COL32(200, 240, 240, 255);
    return IM_COL32(255, 190, 90, 255);
}

} // namespace

LightFinder::LightFinder()
    : Module("LightFinder", "Player-placed light underground", client::Category::World,
             &client::settings().lightFinderEnabled) {}

bool LightFinder::resolveIds(JNIEnv* env) {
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
    if (!g.ok) status_ = "game classes not found";
    return g.ok;
}
jobject LightFinder::blockAt(JNIEnv* env, jobject section, int lx, int ly, int lz) {
    jobject state = env->CallObjectMethod(section, g.sectionGetState, lx & 15, ly & 15, lz & 15);
    jobject block = state && !env->ExceptionCheck() ? env->CallObjectMethod(state, g.getBlock) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        block = nullptr;
    }
    if (state) env->DeleteLocalRef(state);
    return block;
}

void LightFinder::releaseTargets(JNIEnv* env) {
    for (Target& target : targets_) {
        if (target.block && env) env->DeleteGlobalRef(target.block);
        target.block = nullptr;
    }
    targets_.clear();
    if (lava_ && env) env->DeleteGlobalRef(lava_);
    lava_ = nullptr;
    if (lastMiss_ && env) env->DeleteGlobalRef(lastMiss_);
    lastMiss_ = nullptr;
}

void LightFinder::rebuildTargets(JNIEnv* env) {
    releaseTargets(env);
    std::string unknown;

    auto resolve = [&](const std::string& id) -> jobject {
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
        jobject global = block ? env->NewGlobalRef(block) : nullptr;
        VP_JNI_POP(env, nullptr);
        return global;
    };

    for (const Light& light : kLights) {
        const std::string id = std::string("minecraft:") + light.id;
        jobject block = resolve(id);
        if (block) {
            Target target;
            target.id = id;
            target.block = block;
            target.color = colorFor(id);
            target.weight = light.weight;
            targets_.push_back(std::move(target));
        } else {
            unknown += (unknown.empty() ? "" : ", ") + std::string(light.id);
        }
    }
    lava_ = resolve("minecraft:lava");

    char line[220];
    snprintf(line, sizeof(line), "%d light type%s%s", static_cast<int>(targets_.size()),
             targets_.size() == 1 ? "" : "s", lava_ ? "" : " (no lava)");
    status_ = line;
    if (!unknown.empty()) status_ += "  -  unknown: " + unknown;
}

void LightFinder::releaseSweep(JNIEnv* env) {
    if (env && section_) env->DeleteGlobalRef(section_);
    if (env && chunk_) env->DeleteGlobalRef(chunk_);
    section_ = nullptr;
    chunk_ = nullptr;
    chunkValid_ = false;
}

void LightFinder::restart() {
    scores_.clear();
    lights_.clear();
    sections_.clear();
    sectionCursor_ = 0;
    activeScore_ = -1;
    scanned_ = 0;

    radius_ = std::clamp(client::settings().lightFinderChunks, 2, 12);
    const PlayerInfo& self = game().snapshot().self;
    const int cx0 = static_cast<int>(std::floor(self.x)) >> 4;
    const int cz0 = static_cast<int>(std::floor(self.z)) >> 4;

    for (int dz = -radius_; dz <= radius_; ++dz) {
        for (int dx = -radius_; dx <= radius_; ++dx) {
            if (scores_.size() >= kMaxChunks) break;
            ChunkScore score;
            score.cx = cx0 + dx;
            score.cz = cz0 + dz;
            score.top = lo_[1];
            score.bottom = hi_[1];
            scores_.push_back(score);
        }
    }

    const int sy0 = lo_[1] >> 4;
    const int sy1 = hi_[1] >> 4;
    for (size_t i = 0; i < scores_.size(); ++i) {
        for (int sy = sy0; sy <= sy1; ++sy) {
            sections_.push_back(SectionKey{scores_[i].cx, sy, scores_[i].cz, static_cast<int>(i)});
            ++scores_[i].remaining;
            ++scores_[i].total;
        }
    }
}

bool LightFinder::nearLava(int x, int y, int z) const {
    const int gap = std::clamp(client::settings().lightFinderLavaGap, 0, 8);
    if (gap <= 0) return false;
    const int g2 = gap * gap;
    for (const Node& lava : lavas_) {
        const int dx = lava.x - x;
        if (dx > gap || dx < -gap) continue;
        const int dy = lava.y - y;
        if (dy > gap || dy < -gap) continue;
        const int dz = lava.z - z;
        if (dz > gap || dz < -gap) continue;
        if (dx * dx + dy * dy + dz * dz <= g2) return true;
    }
    return false;
}
void LightFinder::onEnable(JNIEnv* env) {
    rebuildTargets(env);
    restart();
    sweeping_ = false;
}

void LightFinder::onDisable(JNIEnv* env) {
    releaseTargets(env);
    releaseSweep(env);
    sweeping_ = false;
    scores_.clear();
    lights_.clear();
    lavas_.clear();
    status_.clear();
}

void LightFinder::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    jobject world = game().currentWorld(env);
    if (!world) return;
    if (targets_.empty()) rebuildTargets(env);
    if (!targets_.empty()) tickScan(env, world);
    env->DeleteLocalRef(world);
}

void LightFinder::tickScan(JNIEnv* env, jobject world) {
    const client::Settings& s = client::settings();

    if (!sweeping_) {
        releaseSweep(env);
        const int bottomY = env->CallIntMethod(world, g.getBottomY);
        const int topY = env->CallIntMethod(world, g.getTopY);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return;
        }
        const PlayerInfo& self = game().snapshot().self;
        const int px = static_cast<int>(std::floor(self.x));
        const int pz = static_cast<int>(std::floor(self.z));
        const int r = std::clamp(s.lightFinderChunks, 2, 12) * 16;
        lo_[0] = px - r;
        lo_[2] = pz - r;
        hi_[0] = px + r;
        hi_[2] = pz + r;
        lo_[1] = std::max(bottomY, -64);
        hi_[1] = std::min(topY, std::clamp(s.lightFinderMaxY, 0, 120));
        bottomSection_ = bottomY >> 4;
        restart();
        sweeping_ = true;
    }

    int budget = kBlocksPerTick;
    while (budget > 0 && sweeping_) {
        VP_JNI_PUSH(env, 64);

        if (!section_) {
            if (sectionCursor_ >= sections_.size()) {
                for (ChunkScore& score : scores_) {
                    score.score = 0;
                    score.count = 0;
                    score.types = 0;
                }
                for (const Node& node : lights_) {
                    const int index = (node.x >> 4) - (lo_[0] >> 4);
                    (void)index;
                    for (ChunkScore& score : scores_) {
                        if (score.cx != (node.x >> 4) || score.cz != (node.z >> 4)) continue;
                        score.score += targets_[node.target].weight * 4;
                        if (score.count < 4) score.score += 6;
                        if (node.y < 30) score.score += 4;
                        const uint32_t bit = 1u << (node.target & 31);
                        if (!(score.types & bit)) { score.types |= bit; score.score += 8; }
                        ++score.count;
                        if (score.top > node.y) score.top = node.y;
                        if (score.bottom < node.y) score.bottom = node.y;
                        break;
                    }
                }
                releaseSweep(env);
                sweeping_ = false;
                VP_JNI_POP(env, nullptr);
                break;
            }
            const SectionKey key = sections_[sectionCursor_];
            budget -= 16;

            if (!chunkValid_ || chunkKey_[0] != key.cx || chunkKey_[1] != key.cz) {
                if (chunk_) env->DeleteGlobalRef(chunk_);
                chunk_ = nullptr;
                chunkKey_[0] = key.cx;
                chunkKey_[1] = key.cz;
                chunkValid_ = true;
                const bool loaded = env->CallBooleanMethod(world, g.isChunkLoaded, key.cx, key.cz) == JNI_TRUE;
                jobject chunk = loaded && !env->ExceptionCheck()
                                    ? env->CallObjectMethod(world, g.getChunk, key.cx, key.cz)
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
                if (!chunk_ && key.score >= 0 && key.score < static_cast<int>(scores_.size())) ++scores_[key.score].unknown;
                ++sectionCursor_;
                VP_JNI_POP(env, nullptr);
                continue;
            }

            section_ = env->NewGlobalRef(section);
            activeScore_ = key.score;
            ++scanned_;
            const int base[3] = {key.cx << 4, key.sy << 4, key.cz << 4};
            for (int a = 0; a < 3; ++a) {
                sLo_[a] = std::max(lo_[a], base[a]);
                sHi_[a] = std::min(hi_[a], base[a] + 15);
                cursor_[a] = sLo_[a];
            }
        }
        for (int batch = 0; batch < 16 && budget > 0 && section_; ++batch, --budget) {
            const int x = cursor_[0];
            const int y = cursor_[1];
            const int z = cursor_[2];

            jobject block = blockAt(env, section_, x, y, z);
            if (block && !(lastMiss_ && env->IsSameObject(block, lastMiss_))) {
                int hit = -1;
                for (size_t t = 0; t < targets_.size(); ++t) {
                    if (env->IsSameObject(block, targets_[t].block)) {
                        hit = static_cast<int>(t);
                        break;
                    }
                }
                if (hit >= 0) {
                    if (lights_.size() < kMaxNodes) lights_.push_back(Node{x, y, z, static_cast<uint8_t>(hit)});
                } else if (lava_ && env->IsSameObject(block, lava_)) {
                    if (lavas_.size() < kMaxNodes) lavas_.push_back(Node{x, y, z, 0});
                    if (lastMiss_) env->DeleteGlobalRef(lastMiss_);
                    lastMiss_ = env->NewGlobalRef(block);
                } else {
                    if (lastMiss_) env->DeleteGlobalRef(lastMiss_);
                    lastMiss_ = env->NewGlobalRef(block);
                }
            }
            if (block) env->DeleteLocalRef(block);

            if (++cursor_[1] > sHi_[1]) {
                cursor_[1] = sLo_[1];
                if (++cursor_[2] > sHi_[2]) {
                    cursor_[2] = sLo_[2];
                    if (++cursor_[0] > sHi_[0]) {
                        env->DeleteGlobalRef(section_);
                        section_ = nullptr;
                        if (activeScore_ >= 0 && activeScore_ < static_cast<int>(scores_.size())) {
                            ChunkScore& score = scores_[activeScore_];
                            if (--score.remaining <= 0) score.complete = true;
                        }
                        activeScore_ = -1;
                        ++sectionCursor_;
                    }
                }
            }
        }
        VP_JNI_POP(env, nullptr);
    }
}
void LightFinder::onRender3D(ImDrawList* drawList, ImVec2 display) {
    const client::Settings& s = client::settings();

    struct Ranked { int index; int pct; };
    std::vector<Ranked> ranked;
    for (size_t i = 0; i < scores_.size(); ++i) {
        const ChunkScore& score = scores_[i];
        if (!score.complete) continue;
        const int coverage = score.total > 0 ? ((score.total - score.unknown) * 100) / score.total : 100;
        // Readable chunks rank on score. Chunks whose terrain was withheld rank on how
        // much could be read at all, so they still surface above genuinely dark ground.
        const int key = score.count > 0 ? 1000 + std::min(99, score.score) : coverage;
        if (score.count <= 0 && coverage >= 90) continue;
        ranked.push_back(Ranked{static_cast<int>(i), key});
    }
    if (ranked.empty()) return;
    std::sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) { return a.pct > b.pct; });
    std::sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) { return a.pct > b.pct; });
    if (ranked.size() > 20) ranked.resize(20);

    int labels = 0;
    for (size_t r = 0; r < ranked.size(); ++r) {
        const ChunkScore& score = scores_[ranked[r].index];
        const int pct = std::min(99, score.score);
        const int coverage = score.total > 0 ? ((score.total - score.unknown) * 100) / score.total : 100;
        const ImU32 color = coverage < 50 ? IM_COL32(150, 150, 170, 255)
                                         : (pct >= 70 ? theme::kAccentPink
                                                      : (pct >= 35 ? theme::kAccentAmber : IM_COL32(255, 190, 90, 255)));

        const double x0 = score.cx * 16.0;
        const double z0 = score.cz * 16.0;
        const double yLo = std::max(-64.0, static_cast<double>(score.top) - 1.0);
        const double yHi = std::min(320.0, static_cast<double>(score.bottom) + 1.0);
        drawFilledBox(drawList, Vec3{x0, yLo, z0}, Vec3{x0 + 16.0, yHi, z0 + 16.0}, theme::alpha(color, 0.8f),
                      theme::alpha(color, 0.08f));

        if (r < 5) {
            for (const Node& light : lights_) {
                if ((light.x >> 4) != score.cx || (light.z >> 4) != score.cz) continue;
                if (light.target >= targets_.size()) continue;
                drawFilledBox(drawList, Vec3{light.x + 0.25, light.y + 0.25, light.z + 0.25},
                              Vec3{light.x + 0.75, light.y + 0.75, light.z + 0.75},
                              theme::alpha(targets_[light.target].color, 0.95f),
                              theme::alpha(targets_[light.target].color, 0.4f));
            }
        }

        if (labels < 10 && s.lightFinderLabels) {
            ImVec2 anchor{};
            float depth = 0.0f;
            if (worldToScreen(Vec3{x0 + 8.0, yHi, z0 + 8.0}, anchor, depth)) {
                const char* verdict = coverage < 50 ? "unknown" : (pct >= 70 ? "base" : (pct >= 35 ? "cluster" : "sparse"));
                int counts[32] = {};
                for (const Node& other : lights_) {
                    if ((other.x >> 4) != score.cx || (other.z >> 4) != score.cz) continue;
                    if (other.target < 32) ++counts[other.target];
                }
                int best = -1;
                int bestCount = 0;
                for (int t = 0; t < 32 && t < static_cast<int>(targets_.size()); ++t) {
                    if (counts[t] > bestCount) { bestCount = counts[t]; best = t; }
                }
                const std::string dominant = best >= 0 && best < static_cast<int>(targets_.size())
                                                 ? targets_[best].id.substr(10)
                                                 : std::string("mixed");
                const CameraState& cam = game().snapshot().camera;
                const double cdx = x0 + 8.0 - cam.x;
                const double cdz = z0 + 8.0 - cam.z;
                const double cdist = std::sqrt(cdx * cdx + cdz * cdz);
                char text[256];
                snprintf(text, sizeof(text), "%s  %d%%  cov %d%%  %s x%d  y%d..%d  %.0fm  %d %d", verdict, pct, coverage,
                         dominant.c_str(), score.count, score.top, score.bottom, cdist, score.cx, score.cz);
                ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
                const ImVec2 size = font->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, text);
                const ImVec2 min(anchor.x - size.x * 0.5f - 8.0f, anchor.y - 10.0f);
                const ImVec2 max(anchor.x + size.x * 0.5f + 8.0f, anchor.y + 10.0f);
                drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.92f), 8.0f);
                drawList->AddRect(min, max, theme::alpha(color, 0.65f), 8.0f);
                drawList->AddText(font, 12.0f, ImVec2(min.x + 8.0f, min.y + (20.0f - size.y) * 0.5f),
                                  theme::kText, text);
                ++labels;
            }        }
    }
}

void LightFinder::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::SliderInt("##lfradius", &s.lightFinderChunks, 2, 12, "radius %d chunks");
    ImGui::SliderInt("##lfmaxy", &s.lightFinderMaxY, 0, 120, "max y %d");
    ImGui::SliderInt("##lfgap", &s.lightFinderLavaGap, 0, 8, "lava gap %d");
    ImGui::PopItemWidth();
    ImGui::Checkbox("Labels", &s.lightFinderLabels);
    ImGui::Separator();
    int found = static_cast<int>(lights_.size());
    ImGui::TextDisabled("%d light, %d chunk", found, static_cast<int>(scores_.size()));
    if (sweeping_) ImGui::TextDisabled("scanning...");
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
    if (ImGui::Button("Rescan", ImVec2(-1.0f, 0.0f))) {
        releaseSweep(nullptr);
        scores_.clear();
        lights_.clear();
        lavas_.clear();
        sections_.clear();
        sweeping_ = false;
    }
}

} // namespace vp::features
