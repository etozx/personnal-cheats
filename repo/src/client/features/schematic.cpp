#include "client/features/schematic.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/core/jvm.h"
#include "client/features/features.h"
#include "shared/log.h"
#include "shared/math.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace vp::features {
namespace {

using namespace vp::mc;

// Read-only lookups: block state at a position, and the block's registry id.
struct Ids {
    jclass blockPos = nullptr;
    jmethodID ofFloored = nullptr;
    jmethodID getBlockState = nullptr;
    jmethodID getBlock = nullptr;
    jobject blockRegistry = nullptr;
    jmethodID registryGetId = nullptr;
    jmethodID toString = nullptr;
    bool ok = false;
};
Ids g;

bool resolve(JNIEnv* env) {
    if (g.ok) return true;
    JavaVm& j = java();
    g.blockPos = j.findClass(kBlockPos);
    g.ofFloored = j.method(g.blockPos, kBlockPosOfFloored);
    g.getBlockState = j.method(j.findClass(kBlockView), kGetBlockState);
    g.getBlock = j.method(j.findClass(kBlockState), kStateGetBlock);
    g.registryGetId = j.method(j.findClass(kRegistry), kRegistryGetId);
    if (!g.blockRegistry) {
        jclass registries = j.findClass(kRegistries);
        jfieldID field = registries ? j.field(registries, kRegistriesBlock) : nullptr;
        jobject local = field ? env->GetStaticObjectField(registries, field) : nullptr;
        if (local) {
            g.blockRegistry = env->NewGlobalRef(local);
            env->DeleteLocalRef(local);
        }
    }
    if (!g.toString) {
        jclass object = env->FindClass("java/lang/Object");
        if (object) {
            g.toString = env->GetMethodID(object, "toString", "()Ljava/lang/String;");
            env->DeleteLocalRef(object);
        }
    }
    env->ExceptionClear();
    g.ok = g.ofFloored && g.getBlockState && g.getBlock && g.blockRegistry && g.registryGetId && g.toString;
    return g.ok;
}

// Registry id of the block at an absolute position, "" on failure.
std::string blockIdAt(JNIEnv* env, jobject world, int x, int y, int z) {
    std::string id;
    VP_JNI_PUSH(env, 8);
    jobject pos = env->CallStaticObjectMethod(g.blockPos, g.ofFloored, x + 0.5, y + 0.5, z + 0.5);
    jobject state = pos ? env->CallObjectMethod(world, g.getBlockState, pos) : nullptr;
    jobject block = state ? env->CallObjectMethod(state, g.getBlock) : nullptr;
    jobject identifier = block ? env->CallObjectMethod(g.blockRegistry, g.registryGetId, block) : nullptr;
    auto* text = identifier ? static_cast<jstring>(env->CallObjectMethod(identifier, g.toString)) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    } else if (text) {
        id = JavaVm::toString(text);
    }
    VP_JNI_POP(env, nullptr);
    return id;
}

bool isAirId(const std::string& id) {
    return id.empty() || id == "minecraft:air" || id == "minecraft:cave_air" || id == "minecraft:void_air";
}

void drawWireBox(ImDrawList* drawList, const Vec3& lo, const Vec3& hi, ImU32 color, float thickness) {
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
    static constexpr int kEdges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                                          {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& edge : kEdges) {
        if (visible[edge[0]] && visible[edge[1]]) {
            drawList->AddLine(screen[edge[0]], screen[edge[1]], color, thickness);
        }
    }
}

std::string defaultSchematicPath() {
    char buffer[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buffer))) {
        return std::string(buffer) + "\\Vesper\\schematic.txt";
    }
    return "schematic.txt";
}

} // namespace

SchematicVisualizer::SchematicVisualizer()
    : Module("Schematic", "Wireframe blueprint to build by hand: amber missing, red wrong, green done",
             client::Category::Render, &client::settings().schematicEnabled) {
    snprintf(filePath_, sizeof(filePath_), "%s", defaultSchematicPath().c_str());
    loadMockTemplate();
}

// A 5x4x5 hut: cobblestone floor, oak plank walls with a door gap, glass windows, oak slab roof.
void SchematicVisualizer::loadMockTemplate() {
    blocks_.clear();
    for (int x = 0; x < 5; ++x) {
        for (int z = 0; z < 5; ++z) {
            blocks_.push_back({x, 0, z, "minecraft:cobblestone"});
            blocks_.push_back({x, 4, z, "minecraft:oak_slab"});
            const bool wall = x == 0 || x == 4 || z == 0 || z == 4;
            if (!wall) continue;
            for (int y = 1; y <= 3; ++y) {
                const bool door = z == 0 && x == 2 && y <= 2;
                const bool window = y == 2 && ((x == 0 || x == 4) && z == 2);
                if (door) continue;
                blocks_.push_back({x, y, z, window ? "minecraft:glass" : "minecraft:oak_planks"});
            }
        }
    }
    states_.assign(blocks_.size(), State::Unknown);
    nextCheck_ = 0;
    source_ = "built-in template";
}

// Plain text, one block per line: "x y z minecraft:block_id". '#' starts a comment.
bool SchematicVisualizer::loadFile(const std::string& path) {
    std::ifstream file(path);
    if (!file) {
        status_ = "cannot open " + path;
        return false;
    }
    std::vector<SchematicBlock> loaded;
    std::string line;
    while (std::getline(file, line)) {
        const size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream in(line);
        SchematicBlock block;
        if (in >> block.x >> block.y >> block.z >> block.id) {
            if (block.id.find(':') == std::string::npos) block.id = "minecraft:" + block.id;
            loaded.push_back(block);
        }
        if (loaded.size() >= 20000) break;
    }
    if (loaded.empty()) {
        status_ = "no blocks found in file";
        return false;
    }
    blocks_ = std::move(loaded);
    states_.assign(blocks_.size(), State::Unknown);
    nextCheck_ = 0;
    source_ = path;
    status_ = "loaded " + std::to_string(blocks_.size()) + " blocks";
    return true;
}

void SchematicVisualizer::anchorAtPlayer() {
    const PlayerInfo& self = game().snapshot().self;
    anchor_[0] = static_cast<int>(std::floor(self.x));
    anchor_[1] = static_cast<int>(std::floor(self.y));
    anchor_[2] = static_cast<int>(std::floor(self.z));
    anchored_ = true;
    std::fill(states_.begin(), states_.end(), State::Unknown);
}

void SchematicVisualizer::onEnable(JNIEnv*) {
    if (!anchored_) anchorRequested_ = true;  // first enable anchors at the player
}

void SchematicVisualizer::onTick(JNIEnv* env) {
    if (anchorRequested_) {
        anchorAtPlayer();
        anchorRequested_ = false;
    }
    if (!anchored_ || blocks_.empty() || !resolve(env)) return;

    jobject world = game().currentWorld(env);
    if (!world) return;
    // Up to 256 lookups a tick, round-robin, so even large schematics stay cheap.
    const size_t budget = std::min<size_t>(256, blocks_.size());
    for (size_t n = 0; n < budget; ++n) {
        const size_t i = nextCheck_++ % blocks_.size();
        const SchematicBlock& b = blocks_[i];
        const std::string actual = blockIdAt(env, world, anchor_[0] + b.x, anchor_[1] + b.y, anchor_[2] + b.z);
        states_[i] = actual == b.id ? State::Correct : (isAirId(actual) ? State::Missing : State::Wrong);
    }
    env->DeleteLocalRef(world);
}

void SchematicVisualizer::onRender3D(ImDrawList* drawList, ImVec2) {
    if (!anchored_) return;
    const CameraState& camera = game().snapshot().camera;
    const float a = std::clamp(opacity_, 0.05f, 1.0f);
    const double range2 = static_cast<double>(range_) * range_;

    for (size_t i = 0; i < blocks_.size(); ++i) {
        const State state = states_[i];
        if (state == State::Unknown || (state == State::Correct && !showCorrect_)) continue;
        const SchematicBlock& b = blocks_[i];
        const double x = anchor_[0] + b.x;
        const double y = anchor_[1] + b.y;
        const double z = anchor_[2] + b.z;
        const double dx = x + 0.5 - camera.x, dy = y + 0.5 - camera.y, dz = z + 0.5 - camera.z;
        if (dx * dx + dy * dy + dz * dz > range2) continue;

        ImU32 color = theme::alpha(theme::kAccentAmber, a);               // missing
        if (state == State::Wrong) color = theme::alpha(theme::kDanger, a);
        if (state == State::Correct) color = theme::alpha(theme::kAccentMint, a * 0.35f);
        const double inset = 0.02;  // keeps lines off the block faces so they do not z-fight visually
        drawWireBox(drawList, Vec3{x + inset, y + inset, z + inset}, Vec3{x + 1 - inset, y + 1 - inset, z + 1 - inset},
                    color, state == State::Correct ? 1.0f : 1.6f);
    }
}

void SchematicVisualizer::drawSettings() {
    ImGui::SliderFloat("##opacity", &opacity_, 0.05f, 1.0f, "opacity %.2f");
    ImGui::SliderFloat("##srange", &range_, 8.0f, 160.0f, "draw range %.0f m");
    ImGui::Checkbox("Show finished blocks", &showCorrect_);

    if (ImGui::Button("Anchor at my feet", ImVec2(-1.0f, 0.0f))) {
        anchorRequested_ = true;  // applied at the next tick start
    }
    // Nudge the anchor one block at a time.
    const char* axes[3] = {"X", "Y", "Z"};
    for (int axis = 0; axis < 3; ++axis) {
        ImGui::PushID(axis);
        if (ImGui::SmallButton("-")) { anchor_[axis] -= 1; std::fill(states_.begin(), states_.end(), State::Unknown); }
        ImGui::SameLine();
        ImGui::Text("%s %d", axes[axis], anchor_[axis]);
        ImGui::SameLine();
        if (ImGui::SmallButton("+")) { anchor_[axis] += 1; std::fill(states_.begin(), states_.end(), State::Unknown); }
        ImGui::PopID();
    }

    ImGui::PushItemWidth(-1.0f);
    ImGui::InputText("##schematicfile", filePath_, sizeof(filePath_));
    ImGui::PopItemWidth();
    if (ImGui::Button("Load file", ImVec2(-1.0f, 0.0f))) loadFile(filePath_);
    if (ImGui::Button("Use built-in template", ImVec2(-1.0f, 0.0f))) {
        loadMockTemplate();
        status_.clear();
    }

    int missing = 0, wrong = 0, done = 0;
    for (State s : states_) {
        missing += s == State::Missing;
        wrong += s == State::Wrong;
        done += s == State::Correct;
    }
    ImGui::TextDisabled("%d done Â· %d missing Â· %d wrong", done, missing, wrong);
    ImGui::TextDisabled("%s", status_.empty() ? source_.c_str() : status_.c_str());
}

} // namespace vp::features

