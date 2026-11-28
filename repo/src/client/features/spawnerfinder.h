#pragma once

#include <jni.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "client/modules/module.h"

namespace vp::features {

// SpawnerFinder: spawners are block entities, so this reads the chunk's block
// entity map and type-tests each entry against the block at its position,
// rather than sweeping 28 million blocks. No per-tick budget, no y band, full
// render distance every pass.
class SpawnerFinder final : public client::Module {
public:
    SpawnerFinder();

    bool bindable() const override { return false; }
    void onEnable(JNIEnv* env) override;
    void onDisable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    void onRender3D(ImDrawList* drawList, ImVec2 display) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

    struct Node {
        int x = 0;
        int y = 0;
        int z = 0;
        bool trial = false;
    };

private:
    bool resolveIds(JNIEnv* env);
    void releaseSpawner(JNIEnv* env);
    void restart();
    void tickScan(JNIEnv* env, jobject world);

    jobject spawner_ = nullptr;
    jobject trialSpawner_ = nullptr;
    std::vector<Node> found_;
    std::vector<std::pair<int, int>> chunks_;
    size_t cursor_ = 0;
    int passes_ = 0;
    std::string status_;
};

} // namespace vp::features
