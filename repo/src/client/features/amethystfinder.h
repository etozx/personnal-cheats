#pragma once

#include <jni.h>

#include <cstdint>
#include <string>
#include <vector>

#include "client/modules/module.h"

namespace vp::features {

// AmethystFinder: scores chunks by player-placed light underground. Lava is the
// only natural underground light and is a fluid rather than a block, so a
// whitelist of light-emitting blocks excludes it already; a y ceiling keeps
// surface torches out, and sources near lava are dropped as player-lit pools.
// Glow lichen is deliberately absent - it grows naturally in caves.
class AmethystFinder final : public client::Module {
public:
    AmethystFinder();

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
        uint8_t target = 0;
    };

private:
    struct Target {
        std::string id;
        jobject block = nullptr;
        uint32_t color = 0;
        int weight = 0;
    };

    struct ChunkScore {
        int cx = 0;
        int cz = 0;
        int score = 0;
        int count = 0;
        uint32_t types = 0;
        int unknown = 0;
        int top = 0;
        int bottom = 0;
        int remaining = 0;
        int total = 0;
        bool complete = false;
    };

    struct SectionKey {
        int cx = 0;
        int sy = 0;
        int cz = 0;
        int score = 0;
    };

    bool resolveIds(JNIEnv* env);
    void rebuildTargets(JNIEnv* env);
    void releaseTargets(JNIEnv* env);
    void releaseSweep(JNIEnv* env);
    void restart();
    void tickScan(JNIEnv* env, jobject world);
    jobject blockAt(JNIEnv* env, jobject section, int lx, int ly, int lz);
    bool nearLava(int x, int y, int z) const;

    std::vector<Target> targets_;
    jobject lava_ = nullptr;
    std::vector<ChunkScore> scores_;
    std::vector<Node> lights_;
    std::vector<Node> lavas_;
    std::vector<SectionKey> sections_;
    size_t sectionCursor_ = 0;
    jobject lastMiss_ = nullptr;

    int lo_[3] = {0, 0, 0};
    int hi_[3] = {0, 0, 0};
    int radius_ = 6;
    int bottomSection_ = 0;
    jobject chunk_ = nullptr;
    int chunkKey_[2] = {0, 0};
    bool chunkValid_ = false;
    jobject section_ = nullptr;
    int sLo_[3] = {0, 0, 0};
    int sHi_[3] = {0, 0, 0};
    int cursor_[3] = {0, 0, 0};
    int activeScore_ = -1;
    bool sweeping_ = false;
    int scanned_ = 0;
    std::string status_;
};

} // namespace vp::features
