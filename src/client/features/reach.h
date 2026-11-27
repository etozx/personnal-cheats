#pragma once

#include <jni.h>

#include <string>

#include "client/modules/module.h"

namespace vp::features {

// Reach: extends entity attack range past the client's own 3.0 gate by calling
// attackEntity directly on a target we picked, instead of letting vanilla's
// crosshair raycast decide. Grim flags at 3.01, so the default is 3.0 and
// anything past 3.1 starts showing in logs.
class Reach final : public client::Module {
public:
    Reach();

    void onEnable(JNIEnv* env) override;
    void onDisable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

private:
    bool resolveIds(JNIEnv* env);
    double nearest(JNIEnv* env, jobject world, jobject player, double range, double minRange, float fov, jobject& out);
    std::string status_;
    int hits_ = 0;
};

} // namespace vp::features
