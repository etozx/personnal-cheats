#pragma once

#include <jni.h>

namespace vp::features::rotations {

// Silent rotation. A write is held for exactly one tick: begin() restores the
// previous tick's write, so the movement packet generated for the rotated tick
// carries the rotation, and the client's own yaw returns immediately after.
// Every angle is quantized to the configured step before it is written, so the
// deltas look mouse-generated rather than interpolated.
void begin(JNIEnv* env, jobject player);
void look(JNIEnv* env, float yaw, float pitch);
void reset(JNIEnv* env);
bool active();

} // namespace vp::features::rotations
