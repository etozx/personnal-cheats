#pragma once

#include <jni.h>

#include <string>

#include "client/modules/module.h"

namespace vp::features {

// KillAura: sorts nearby players by distance or health, rotates onto the best
// one (silently, one tick at a time) and attacks on a wall-clock CPS timer.
// Attack is gated on reach; there is no visibility raycast yet, so the module
// hits through walls at the cost of occasionally swinging at covered targets.
class KillAura final : public client::Module {
public:
    KillAura();

    void onEnable(JNIEnv* env) override;
    void onDisable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

private:
    bool resolveIds(JNIEnv* env);
    void attack(JNIEnv* env, jobject player, jobject interaction, jobject target);

    int hits_ = 0;
    double lastAttack_ = 0.0;
    std::string status_;
};

} // namespace vp::features
