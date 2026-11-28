#pragma once

#include <jni.h>

#include "imgui.h"

// Item finder internals; the public surface (entries, panel) is in features.h.
namespace vp::features::finder {

// From the tick breakpoint, after Game::onTick. Read-only: no packets, no world writes.
void tick(JNIEnv* env);

// Once per frame: filters, measures and sorts the matches for drawing.
void frame();

// World markers (boxes, labels, beams, tracers) into the overlay draw list.
void draw(ImDrawList* drawList, ImVec2 display);

// Drops all results (module disabled).
void clear();

} // namespace vp::features::finder

