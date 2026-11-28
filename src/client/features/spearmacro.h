#pragma once

#include <jni.h>

#include <string>
#include <vector>

#include "client/modules/module.h"

namespace vp::features {

// SpearMacro: while a player is inside reach, holds the hotbar slot containing
// one of the configured weapons and restores the previous slot once the target
// leaves. The swap is a client-side selectedSlot write, the same thing a number
// key does, so no extra packet is generated.
class SpearMacro final : public client::Module {
public:
    SpearMacro();

    void onEnable(JNIEnv* env) override;
    void onDisable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

private:
    bool resolveIds(JNIEnv* env);
    void rebuildItems(JNIEnv* env);
    void releaseItems(JNIEnv* env);
    double nearestEnemy(JNIEnv* env, jobject world, jobject player, double range, jobject& out);

    std::vector<jobject> items_;
    std::string appliedList_;
    int savedSlot_ = -1;
    bool holding_ = false;
    unsigned long long swappedTick_ = 0;
    std::string status_;
};

} // namespace vp::features
