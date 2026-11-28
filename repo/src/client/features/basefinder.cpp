#include "client/features/basefinder.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"
#include "shared/log.h"
#include "shared/math.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace vp::features {
namespace {

using namespace vp::mc;

constexpr int kBlocksPerTick = 3072;
constexpr size_t kMaxEvidence = 6000;
constexpr int kMaxChunks = 1024;

struct Weight {
    const char* id;
    int weight;
};

// Curated evidence. Anything below weight 3 is only counted in loose mode.
static const Weight kWeights[] = {
    {"beacon", 10},          {"netherite_block", 10},   {"diamond_block", 10},
    {"respawn_anchor", 9},   {"emerald_block", 9},      {"glowstone", 8},
    {"sea_lantern", 8},      {"shroomlight", 8},        {"ochre_froglight", 8},
    {"verdant_froglight", 8},{"pearlescent_froglight", 8}, {"soul_lantern", 8},
    {"hopper", 8},           {"shulker_box", 8},        {"enchanting_table", 8},
    {"lodestone", 8},        {"gold_block", 8},         {"soul_torch", 7},
    {"soul_wall_torch", 7},  {"lantern", 7},            {"campfire", 7},
    {"soul_campfire", 7},    {"redstone_torch", 7},     {"end_rod", 7},
    {"chest", 7},            {"trapped_chest", 7},      {"barrel", 7},
    {"ender_chest", 7},      {"iron_block", 7},         {"torch", 6},
    {"wall_torch", 6},       {"jack_o_lantern", 6},     {"budding_amethyst", 6},
    {"anvil", 6},            {"chipped_anvil", 6},      {"brewing_stand", 6},
    {"amethyst_cluster", 5}, {"crafting_table", 5},     {"furnace", 5},
    {"blast_furnace", 5},    {"damaged_anvil", 5},      {"bookshelf", 5},
    {"farmland", 5},         {"smoker", 4},             {"composter", 4},
    {"item_frame", 4},       {"bell", 4},               {"cauldron", 3},
    {"glass", 3},            {"glass_pane", 3},         {"mossy_cobblestone", 3},
    {"stone_bricks", 3},     {"iron_bars", 3},          {"ladder", 3},
    {"oak_sign", 3},         {"flower_pot", 3},         {"cobblestone", 2},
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

} // namespace
BaseFinder::BaseFinder()
    : Module("BaseFinder", "Scores chunks by player-placed evidence", client::Category::World,
             &client::settings().baseFinderEnabled) {}

bool BaseFinder::resolveIds(JNIEnv* env) {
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

void BaseFinder::releaseTargets(JNIEnv* env) {
    for (Target& target : targets_) {
        if (target.block && env) env->DeleteGlobalRef(target.block);
        target.block = nullptr;
    }
    targets_.clear();
    if (lastMiss_ && env) env->DeleteGlobalRef(lastMiss_);
    lastMiss_ = nullptr;
}

void BaseFinder::releaseSweep(JNIEnv* env) {
    if (env && section_) env->DeleteGlobalRef(section_);
    if (env && chunk_) env->DeleteGlobalRef(chunk_);
    section_ = nullptr;
    chunk_ = nullptr;
    chunkValid_ = false;
}

jobject BaseFinder::blockAt(JNIEnv* env, jobject section, int lx, int ly, int lz) {
    jobject state = env->CallObjectMethod(section, g.sectionGetState, lx & 15, ly & 15, lz & 15);
    jobject block = state && !env->ExceptionCheck() ? env->CallObjectMethod(state, g.getBlock) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        block = nullptr;
    }
    if (state) env->DeleteLocalRef(state);
    return block;
}

void BaseFinder::onEnable(JNIEnv*) {
    scores_.clear();
    evidence_.clear();
    sections_.clear();
    sectionCursor_ = 0;
    activeScore_ = -1;
    sweeping_ = false;
}

void BaseFinder::onDisable(JNIEnv* env) {
    releaseTargets(env);
    releaseSweep(env);
    scores_.clear();
    evidence_.clear();
    sections_.clear();
    sweeping_ = false;
}
void BaseFinder::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    jobject world = game().currentWorld(env);
    if (!world) return;

    const bool loose = client::settings().baseFinderLoose;
    int expected = 0;
    for (const Weight& weight : kWeights) {
        if (loose || weight.weight >= 3) ++expected;
    }
    if (targets_.empty() || static_cast<int>(targets_.size()) != std::min(expected, 64)) rebuildTargets(env);

    if (!targets_.empty()) tickScan(env, world);
    env->DeleteLocalRef(world);
}

void BaseFinder::tickScan(JNIEnv* env, jobject world) {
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
        const int r = std::clamp(client::settings().baseFinderChunks, 2, 16) * 16;
        lo_[0] = px - r;
        lo_[2] = pz - r;
        hi_[0] = px + r;
        hi_[2] = pz + r;
        lo_[1] = std::max(bottomY, -64);
        hi_[1] = std::min(topY, 80);
        bottomSection_ = bottomY >> 4;
        restart();
        sweeping_ = true;
    }

    int budget = kBlocksPerTick;
    while (budget > 0 && sweeping_) {
        VP_JNI_PUSH(env, 64);

        if (!section_) {
            if (sectionCursor_ >= sections_.size()) {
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
                if (hit >= 0 && activeScore_ >= 0 && activeScore_ < static_cast<int>(scores_.size())) {
                    ChunkScore& score = scores_[activeScore_];
                    score.score += targets_[hit].weight;
                    ++score.count;
                    if (score.top > y) score.top = y;
                    if (score.bottom < y) score.bottom = y;
                    if (evidence_.size() < kMaxEvidence) {
                        evidence_.push_back(Evidence{x, y, z, static_cast<uint8_t>(hit)});
                    }
                } else if (hit < 0) {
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
void BaseFinder::onRender3D(ImDrawList* drawList, ImVec2 display) {
    const client::Settings& s = client::settings();
    const int threshold = std::clamp(s.baseFinderThreshold, 1, 99);

    struct Ranked { int index; int pct; };
    std::vector<Ranked> ranked;
    for (size_t i = 0; i < scores_.size(); ++i) {
        const ChunkScore& score = scores_[i];
        if (!score.complete || score.score <= 0) continue;
        const int pct = std::min(99, score.score * 2);
        if (pct < threshold) continue;
        ranked.push_back(Ranked{static_cast<int>(i), pct});
    }
    if (ranked.empty()) return;
    std::sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) { return a.pct > b.pct; });
    if (ranked.size() > 24) ranked.resize(24);

    int labels = 0;
    for (size_t r = 0; r < ranked.size(); ++r) {
        const ChunkScore& score = scores_[ranked[r].index];
        const int pct = ranked[r].pct;
        const ImU32 color = pct >= 70 ? theme::kAccentPink : (pct >= 40 ? theme::kAccentAmber : theme::kAccent);

        const double x0 = score.cx * 16.0;
        const double z0 = score.cz * 16.0;
        const double yLo = std::max(-64.0, static_cast<double>(score.top) - 1.0);
        const double yHi = std::min(320.0, static_cast<double>(score.bottom) + 1.0);
        drawFilledBox(drawList, Vec3{x0, yLo, z0}, Vec3{x0 + 16.0, yHi, z0 + 16.0}, theme::alpha(color, 0.85f),
                      theme::alpha(color, 0.10f));

        if (r < 5) {
            for (const Evidence& ev : evidence_) {
                if ((ev.x >> 4) != score.cx || (ev.z >> 4) != score.cz) continue;
                if (ev.target >= targets_.size()) continue;
                drawFilledBox(drawList, Vec3{ev.x + 0.02, ev.y + 0.02, ev.z + 0.02},
                              Vec3{ev.x + 0.98, ev.y + 0.98, ev.z + 0.98},
                              theme::alpha(targets_[ev.target].weight >= 7 ? theme::kAccentPink : color, 0.9f),
                              theme::alpha(color, 0.25f));
            }
        }

        if (labels < 12 && s.baseFinderLabels) {
            ImVec2 anchor{};
            float depth = 0.0f;
            if (worldToScreen(Vec3{x0 + 8.0, yHi, z0 + 8.0}, anchor, depth)) {
                char text[128];
                snprintf(text, sizeof(text), "%d%%  %d evidence  chunk %d %d", pct, score.count, score.cx, score.cz);
                ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
                const ImVec2 size = font->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, text);
                const ImVec2 min(anchor.x - size.x * 0.5f - 8.0f, anchor.y - 10.0f);
                const ImVec2 max(anchor.x + size.x * 0.5f + 8.0f, anchor.y + 10.0f);
                drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.92f), 8.0f);
                drawList->AddRect(min, max, theme::alpha(color, 0.65f), 8.0f);
                drawList->AddText(font, 12.0f, ImVec2(min.x + 8.0f, min.y + (20.0f - size.y) * 0.5f),
                                  theme::kText, text);
                ++labels;
            }
        }
    }

    if (!sweeping_ && !scores_.empty()) {
        int done = 0;
        for (const ChunkScore& score : scores_) {
            if (score.complete) ++done;
        }
        char text[96];
        snprintf(text, sizeof(text), "%d / %d chunks scanned", done, static_cast<int>(scores_.size()));
        ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
        drawList->AddText(font, 12.0f, ImVec2(display.x * 0.5f - 70.0f, 24.0f), theme::alpha(theme::kText, 0.7f), text);
    }
}
void BaseFinder::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::SliderInt("##bfradius", &s.baseFinderChunks, 2, 16, "radius %d chunks");
    ImGui::SliderInt("##bfthresh", &s.baseFinderThreshold, 5, 90, "threshold %d%%");
    ImGui::PopItemWidth();
    ImGui::Checkbox("Loose (count weak evidence)", &s.baseFinderLoose);
    ImGui::Checkbox("Labels", &s.baseFinderLabels);
    ImGui::Separator();
    int done = 0;
    for (const ChunkScore& score : scores_) {
        if (score.complete) ++done;
    }
    ImGui::TextDisabled("%d scanned, %d types", done, static_cast<int>(targets_.size()));
    if (sweeping_) ImGui::TextDisabled("scanning...");
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
    if (ImGui::Button("Rescan", ImVec2(-1.0f, 0.0f))) {
        scores_.clear();
        evidence_.clear();
        sections_.clear();
        sectionCursor_ = 0;
        sweeping_ = false;
    }
}

void BaseFinder::rebuildTargets(JNIEnv* env) {
    releaseTargets(env);
    const bool loose = client::settings().baseFinderLoose;

    for (const Weight& weight : kWeights) {
        if (targets_.size() >= 64) break;
        if (!loose && weight.weight < 3) continue;

        std::string id = std::string("minecraft:") + weight.id;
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
            target.block = env->NewGlobalRef(block);
            target.weight = weight.weight;
            targets_.push_back(std::move(target));
        }
        VP_JNI_POP(env, nullptr);
    }
    char line[120];
    snprintf(line, sizeof(line), "%d evidence type%s", static_cast<int>(targets_.size()),
             targets_.size() == 1 ? "" : "s");
    status_ = line;
}

void BaseFinder::restart() {
    scores_.clear();
    evidence_.clear();
    sections_.clear();
    sectionCursor_ = 0;
    activeScore_ = -1;
    scanned_ = 0;

    radius_ = std::clamp(client::settings().baseFinderChunks, 2, 16);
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
        }
    }
}
} // namespace vp::features
