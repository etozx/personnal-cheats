#pragma once

#include <jni.h>

#include <string>
#include <vector>

#include "client/modules/module.h"

namespace vp::features {

// Schematic overlay: a translucent wireframe blueprint anchored in the world,
// coloured by whether each block is missing (amber), wrong (red) or done
// (faint green). Read-only: it queries block states and draws; it never places.
class SchematicVisualizer final : public client::Module {
public:
    SchematicVisualizer();

    void onEnable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    void onRender3D(ImDrawList* drawList, ImVec2 display) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

private:
    struct SchematicBlock {
        int x = 0;  // relative to the anchor
        int y = 0;
        int z = 0;
        std::string id;  // e.g. "minecraft:oak_planks"
    };
    enum class State { Unknown, Missing, Wrong, Correct };

    void loadMockTemplate();
    bool loadFile(const std::string& path);
    void anchorAtPlayer();

    std::vector<SchematicBlock> blocks_;
    std::vector<State> states_;  // parallel to blocks_, refreshed from onTick
    std::string source_ = "built-in template";
    int anchor_[3] = {0, 0, 0};
    bool anchored_ = false;
    bool anchorRequested_ = false;
    float opacity_ = 0.6f;
    bool showCorrect_ = true;
    float range_ = 64.0f;
    size_t nextCheck_ = 0;  // round-robin index so large schematics spread their JNI reads over ticks
    char filePath_[260] = {};
    std::string status_;
};

} // namespace vp::features

