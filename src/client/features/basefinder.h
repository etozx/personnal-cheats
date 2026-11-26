#pragma once

#include <jni.h>

#include <cstdint>
#include <string>
#include <vector>

#include "client/modules/module.h"

namespace vp::features {

// BaseFinder: scores chunks by evidence of player activity, never by terrain.
// Each curated block carries a weight - artificial light and containers weigh
// heavily, crafted stone and glass barely - and a chunk is only scored once its
// whole column has been walked, so a partial pass reads as unknown instead of
// 0%. Overlay is a coloured chunk box with a probability and an evidence count;
// the strongest chunks also get their evidence blocks outlined.
class BaseFinder final : public client::Module {
public:
    BaseFinder();

    bool bindable() const override { return false; }
    void onEnable(JNIEnv* env) override;
    void onDisable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    void onRender3D(ImDrawList* drawList, ImVec2 display) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

    struct Evidence {
        int x = 0;
        int y = 0;
        int z = 0;
        uint8_t target = 0;
    };

private:
    struct Target {
        std::string id;
        jobject block = nullptr;
        int weight = 0;
    };

    struct ChunkScore {
        int cx = 0;
        int cz = 0;
        int score = 0;
        int count = 0;
        int top = 0;
        int bottom = 0;
        int remaining = 0;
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

    std::vector<Target> targets_;
    std::vector<ChunkScore> scores_;
    std::vector<Evidence> evidence_;
    std::vector<SectionKey> sections_;
    size_t sectionCursor_ = 0;
    jobject lastMiss_ = nullptr;

    int lo_[3] = {0, 0, 0};
    int hi_[3] = {0, 0, 0};
    int radius_ = 8;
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
