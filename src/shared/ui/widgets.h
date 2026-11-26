#pragma once

#include "imgui.h"
#include "shared/ui/theme.h"

namespace vp::ui {

// All widgets below are drawn from scratch: no square corners, spring animation
// on every state change, accent-tinted glows.

bool Toggle(const char* id, bool* value, ImU32 accent = theme::kAccent);
bool SliderFloat(const char* id, const char* label, float* value, float min, float max, const char* format = "%.2f");
bool SliderInt(const char* id, const char* label, int* value, int min, int max, const char* format = "%d");
bool Chip(const char* label, bool selected, ImU32 accent = theme::kAccent);
bool AccentButton(const char* id, const char* label, ImVec2 size, ImU32 from, ImU32 to, float rounding = 999.0f);
bool GhostButton(const char* id, const char* label, ImVec2 size);
bool Dropdown(const char* id, const char* label, int* value, const char* const* items, int count);

void Card(ImVec2 min, ImVec2 max, ImU32 accent, float rounding = 20.0f, float intensity = 1.0f);
void SectionLabel(const char* text, ImU32 accent = theme::kAccent);
void KeyHint(const char* key, const char* text, ImU32 accent = theme::kAccent);
void ProgressRing(ImDrawList* drawList, ImVec2 center, float radius, float progress, ImU32 color, float thickness);

// Tracks how far a panel's open animation has progressed (0..1).
float panelAnimation(ImGuiID id, float speed = 9.0f);
void resetPanelAnimation(ImGuiID id);

} // namespace vp::ui
