#pragma once

#include <jni.h>

#include <cstdint>
#include <string>
#include <vector>

#include "client/modules/module.h"

namespace vp::features {

// XRay: same time-sliced section sweep as BlockESP, hardcoded ore registry,
// per-item toggles and an optional cave mode that only reports ore with an
// adjacent air block. Read-only, no relight: nothing in the client's light
// data is mutated, so server-side light comparisons stay valid.
class XRay final : public client::Module {
public:
    XRay();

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
    };

    struct SectionKey {
        int cx = 0;
        int sy = 0;
        int cz = 0;
    };

    bool resolveIds(JNIEnv* env);
    void rebuildTargets(JNIEnv* env);
    void releaseTargets(JNIEnv* env);
    void releaseSweep(JNIEnv* env);
    void restart();
    void tickScan(JNIEnv* env, jobject world);
    jobject blockAt(JNIEnv* env, jobject section, int lx, int ly, int lz);

    std::vector<Target> targets_;
    std::string appliedList_;
    std::vector<Node> found_;
    std::vector<Node> pending_;
    jobject lastMiss_ = nullptr;

    int lo_[3] = {0, 0, 0};
    int hi_[3] = {0, 0, 0};
    int bottomSection_ = 0;
    std::vector<SectionKey> sections_;
    size_t sectionCursor_ = 0;
    jobject chunk_ = nullptr;
    int chunkKey_[2] = {0, 0};
    bool chunkValid_ = false;
    jobject section_ = nullptr;
    int sLo_[3] = {0, 0, 0};
    int sHi_[3] = {0, 0, 0};
    int cursor_[3] = {0, 0, 0};
    bool sweeping_ = false;
    int scanned_ = 0;
    std::string status_;
};

} // namespace vp::features
