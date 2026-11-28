#pragma once

#include <jni.h>

// AutoTool, FastPlace and Scaffold.
namespace vp::features::world {

// Called from each module's onTick (tick breakpoint, or the once-per-tick
// render fallback). Each does at most one thing per tick, through the game's
// own methods.
void tickFastPlace(JNIEnv* env);
void tickAutoTool(JNIEnv* env);
void tickScaffold(JNIEnv* env);
void tickNoFall(JNIEnv* env);
void tickMaceSmash(JNIEnv* env);
void resetMaceSmash();

// Forget the slot AutoTool switched away from (module disabled).
void resetAutoTool();

} // namespace vp::features::world

