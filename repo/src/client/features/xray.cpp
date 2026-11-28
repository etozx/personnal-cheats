#include "client/features/xray.h"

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

constexpr int kBlocksPerTick = 3072;
constexpr size_t kMaxNodes = 1500;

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
    struct Rule { const char* key; ImU32 color; };
    static const Rule kRules[] = {
        {"diamond", IM_COL32(90, 230, 235, 255)}, {"ancient_debris", IM_COL32(190, 120, 80, 255)},
        {"emerald", IM_COL32(70, 220, 110, 255)}, {"gold", IM_COL32(250, 210, 70, 255)},
        {"iron", IM_COL32(225, 190, 160, 255)},   {"redstone", IM_COL32(240, 70, 70, 255)},
        {"lapis", IM_COL32(70, 110, 240, 255)},   {"copper", IM_COL32(230, 140, 90, 255)},
        {"coal", IM_COL32(150, 150, 150, 255)},   {"quartz", IM_COL32(240, 235, 225, 255)},
        {"amethyst", IM_COL32(190, 140, 240, 255)}, {"spawner", IM_COL32(186, 120, 255, 255)},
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
XRay::XRay()
    : Module("XRay", "Ores through walls, with an optional cave filter", client::Category::Render,
             &client::settings().xrayEnabled) {}

bool XRay::resolveIds(JNIEnv* env) {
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

void XRay::releaseTargets(JNIEnv* env) {
    for (Target& target : targets_) {
        if (target.block && env) env->DeleteGlobalRef(target.block);
        target.block = nullptr;
    }
    targets_.clear();
    if (lastMiss_ && env) env->DeleteGlobalRef(lastMiss_);
    lastMiss_ = nullptr;
}

void XRay::releaseSweep(JNIEnv* env) {
    if (env && section_) env->DeleteGlobalRef(section_);
    if (env && chunk_) env->DeleteGlobalRef(chunk_);
    section_ = nullptr;
    chunk_ = nullptr;
    chunkValid_ = false;
}

void XRay::restart() { sweeping_ = false; }
void XRay::rebuildTargets(JNIEnv* env) {
    releaseTargets(env);
    appliedList_ = client::settings().xrayList;

    std::string unknown;
    size_t start = 0;
    const std::string& list = appliedList_;
    while (start <= list.size() && targets_.size() < 48) {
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
    restart();
    char line[220];
    snprintf(line, sizeof(line), "%d block type%s", static_cast<int>(targets_.size()),
             targets_.size() == 1 ? "" : "s");
    status_ = line;
    if (!unknown.empty()) status_ += "  -  unknown: " + unknown;
}

void XRay::onEnable(JNIEnv*) {
    appliedList_.clear();
    found_.clear();
    pending_.clear();
    restart();
}

void XRay::onDisable(JNIEnv* env) {
    releaseTargets(env);
    releaseSweep(env);
    sweeping_ = false;
    found_.clear();
    pending_.clear();
    appliedList_.clear();
}

jobject XRay::blockAt(JNIEnv* env, jobject section, int lx, int ly, int lz) {
    jobject state = env->CallObjectMethod(section, g.sectionGetState, lx & 15, ly & 15, lz & 15);
    jobject block = state && !env->ExceptionCheck() ? env->CallObjectMethod(state, g.getBlock) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        block = nullptr;
    }
    if (state) env->DeleteLocalRef(state);
    return block;
}
void XRay::onRender3D(ImDrawList* drawList, ImVec2 display) {
    const client::Settings& s = client::settings();
    const CameraState& camera = game().snapshot().camera;

    struct Drawn { const Node* node; double distance; };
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
    for (const Drawn& drawn : order) {
        const Node& n = *drawn.node;
        const ImU32 color = targets_[n.target].color;
        const double inset = 0.01;
        drawFilledBox(drawList, Vec3{n.x + inset, n.y + inset, n.z + inset},
                      Vec3{n.x + 1 - inset, n.y + 1 - inset, n.z + 1 - inset}, theme::alpha(color, 0.95f),
                      theme::alpha(color, s.xrayFill));

        if (s.blockEspTracers) {
            ImVec2 end{};
            if (tracerEnd(Vec3{n.x + 0.5, n.y + 0.5, n.z + 0.5}, end)) {
                drawList->AddLine(ImVec2(display.x * 0.5f, display.y * 0.5f), end, theme::alpha(color, 0.55f), 1.2f);
            }
        }
        if (labels < 10) {
            ImVec2 anchor{};
            float depth = 0.0f;
            if (worldToScreen(Vec3{n.x + 0.5, n.y + 1.4, n.z + 0.5}, anchor, depth)) {
                char text[160];
                snprintf(text, sizeof(text), "%d %d %d  %.0fm", n.x, n.y, n.z, drawn.distance);
                ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
                const ImVec2 size = font->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, text);
                const ImVec2 min(anchor.x - size.x * 0.5f - 8.0f, anchor.y - 9.0f);
                const ImVec2 max(anchor.x + size.x * 0.5f + 8.0f, anchor.y + 9.0f);
                drawList->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.90f), 8.0f);
                drawList->AddRect(min, max, theme::alpha(color, 0.55f), 8.0f);
                drawList->AddText(font, 12.0f, ImVec2(min.x + 8.0f, min.y + (18.0f - size.y) * 0.5f), theme::kText, text);
                ++labels;
            }
        }
    }
}

void XRay::drawSettings() {
    client::Settings& s = client::settings();
    ImGui::PushItemWidth(-1.0f);
    ImGui::InputTextWithHint("##xraylist", "diamond_ore, ancient_debris ...", s.xrayList, sizeof(s.xrayList));
    ImGui::SliderFloat("##xrrange", &s.xrayRange, 8.0f, 64.0f, "range %.0f blocks");
    ImGui::SliderFloat("##xrfill", &s.xrayFill, 0.0f, 0.5f, "fill %.2f");
    ImGui::PopItemWidth();
    ImGui::Checkbox("Cave mode (only ore next to air)", &s.xrayCave);
    ImGui::Checkbox("Tracers", &s.blockEspTracers);
    ImGui::Separator();
    if (ImGui::Button("Valuables only", ImVec2(-1.0f, 0.0f))) {
        snprintf(s.xrayList, sizeof(s.xrayList),
                 "diamond_ore,deepslate_diamond_ore,ancient_debris,emerald_ore,deepslate_emerald_ore,gold_ore,deepslate_gold_ore");
    }
    if (ImGui::Button("All ores", ImVec2(-1.0f, 0.0f))) {
        snprintf(s.xrayList, sizeof(s.xrayList),
                 "diamond_ore,deepslate_diamond_ore,ancient_debris,emerald_ore,deepslate_emerald_ore,gold_ore,deepslate_gold_ore,iron_ore,deepslate_iron_ore,redstone_ore,deepslate_redstone_ore,lapis_ore,deepslate_lapis_ore,copper_ore,deepslate_copper_ore,coal_ore,deepslate_coal_ore,nether_quartz_ore,nether_gold_ore,amethyst_cluster,spawner");
    }
    char line[96];
    snprintf(line, sizeof(line), "%d found", static_cast<int>(found_.size()));
    ImGui::TextDisabled("%s", line);
    if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
}


void XRay::onTick(JNIEnv* env) {
    if (!env || !resolveIds(env)) return;
    const client::Settings& s = client::settings();
    jobject world = game().currentWorld(env);
    if (!world) return;
    if (appliedList_ != s.xrayList) rebuildTargets(env);
    if (targets_.empty()) {
        found_.clear();
    } else {
        tickScan(env, world);
    }
    env->DeleteLocalRef(world);
}

void XRay::tickScan(JNIEnv* env, jobject world) {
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
        const int ox = static_cast<int>(std::floor(self.x));
        const int oy = static_cast<int>(std::floor(self.y));
        const int oz = static_cast<int>(std::floor(self.z));
        const int r = std::clamp(static_cast<int>(s.xrayRange), 8, 64);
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
                for (int sy = lo_[1] >> 4; sy <= hi_[1] >> 4; ++sy) {
                    sections_.push_back(SectionKey{cx, sy, cz});
                }
            }
        }
        sectionCursor_ = 0;
        pending_.clear();
        scanned_ = 0;
        sweeping_ = true;
    }

    int budget = kBlocksPerTick;
    while (budget > 0 && sweeping_) {
        VP_JNI_PUSH(env, 64);

        if (!section_) {
            if (sectionCursor_ >= sections_.size()) {
                found_.swap(pending_);
                pending_.clear();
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
                    bool keep = true;
                    if (s.xrayCave) {
                        static const int kOff[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
                        keep = false;
                        for (const auto& off : kOff) {
                            const int nx = x + off[0];
                            const int ny = y + off[1];
                            const int nz = z + off[2];
                            if (nx < sLo_[0] || nx > sHi_[0] || ny < sLo_[1] || ny > sHi_[1] || nz < sLo_[2] || nz > sHi_[2]) continue;
                            jobject nb = blockAt(env, section_, nx, ny, nz);
                            if (nb && env->IsSameObject(nb, lastMiss_)) keep = true;
                            if (nb) env->DeleteLocalRef(nb);
                            if (keep) break;
                        }
                    }
                    if (keep && pending_.size() < kMaxNodes) {
                        pending_.push_back(Node{x, y, z, static_cast<uint8_t>(hit)});
                    }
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
                        ++sectionCursor_;
                    }
                }
            }
        }
        VP_JNI_POP(env, nullptr);
    }
}

} // namespace vp::features
