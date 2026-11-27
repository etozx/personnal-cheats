#pragma once

#include <jni.h>

#include <string>

#include "client/modules/module.h"

namespace vp::features {

// AimAssist: holds a lock on the nearest target inside an FOV cone and eases the
// view onto it instead of snapping. Reuses the rotation service, so the GCD snap
// and one-tick hold still apply underneath the lerp. Never attacks - that is
// KillAura's job.
class AimAssist final : public client::Module {
public:
    AimAssist();

    void onEnable(JNIEnv* env) override;
    void onDisable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

private:
    bool resolveIds(JNIEnv* env);
    bool pickTarget(JNIEnv* env, jobject world, jobject player, jobject& out, double& distance);
    void aimAt(JNIEnv* env, jobject player, jobject target, double distance);

    std::string status_;
    int locks_ = 0;
};

} // namespace vp::features
