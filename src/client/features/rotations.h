#pragma once

#include <jni.h>

namespace vp::features::rotations {

// Silent rotation. begin() captures the vanilla angle once per tick, look()
// writes an absolute target and end() optionally puts the vanilla angle back so
// the player's own view does not move. The applied angle persists across ticks,
// so a smoothed rotation converges instead of restarting every tick.
void begin(JNIEnv* env);
void look(JNIEnv* env, float yaw, float pitch);
void end(JNIEnv* env, bool restore);
void reset(JNIEnv* env);
bool active();

} // namespace vp::features::rotations