#pragma once

#include "imgui.h"
#include "shared/gl/gl.h"

namespace vp::theme {

// Cherry palette: a desaturated graphite world with a single saturated
// blossom red. Nothing here borrows from Minecraft.
constexpr ImU32 kVoid = IM_COL32(8, 8, 9, 255);
constexpr ImU32 kPanel = IM_COL32(20, 20, 22, 238);
constexpr ImU32 kPanelSoft = IM_COL32(27, 27, 30, 214);
constexpr ImU32 kPanelLine = IM_COL32(255, 255, 255, 20);
constexpr ImU32 kAccent = IM_COL32(196, 42, 66, 255);       // cherry red
constexpr ImU32 kAccentAlt = IM_COL32(233, 166, 181, 255);  // blossom
constexpr ImU32 kAccentPink = IM_COL32(229, 100, 127, 255); // petal pink
constexpr ImU32 kAccentMint = IM_COL32(127, 209, 160, 255); // muted sage (ok states)
constexpr ImU32 kAccentAmber = IM_COL32(216, 166, 87, 255);
constexpr ImU32 kText = IM_COL32(242, 239, 240, 255);
constexpr ImU32 kTextDim = IM_COL32(169, 163, 166, 255);
constexpr ImU32 kTextFaint = IM_COL32(117, 111, 115, 255);
constexpr ImU32 kDanger = IM_COL32(229, 72, 77, 255);
constexpr ImU32 kSuccess = IM_COL32(127, 209, 160, 255);

ImU32 alpha(ImU32 color, float multiplier);
ImU32 mix(ImU32 a, ImU32 b, float t);
ImVec4 vec4(ImU32 color, float alphaMultiplier = 1.0f);
ImU32 accentFor(int index);

float easeOutCubic(float t);
float easeInOutCubic(float t);
float easeOutBack(float t);
float damp(float current, float target, float deltaTime, float speed);

struct Spring {
    float value = 0.0f;
    float target = 0.0f;
    float velocity = 0.0f;

    void step(float deltaTime, float stiffness = 220.0f, float damping = 24.0f);
    void snap(float v) {
        value = v;
        target = v;
        velocity = 0.0f;
    }
};

void applyStyle();

// Soft elevation shadow made of stacked rounded rects.
void drawShadow(ImDrawList* drawList, ImVec2 min, ImVec2 max, float rounding, ImU32 color, float spread,
                int layers = 9);

// Glass card: gradient fill, 1px gradient border and an inner top highlight.
void drawGlass(ImDrawList* drawList, ImVec2 min, ImVec2 max, float rounding, ImU32 topTint, ImU32 bottomTint,
               float borderStrength = 0.55f);

void drawGradientBorder(ImDrawList* drawList, ImVec2 min, ImVec2 max, float rounding, ImU32 from, ImU32 to,
                        float thickness);

// Vertical two-colour gradient with rounded corners.
void gradientRect(ImDrawList* drawList, ImVec2 min, ImVec2 max, ImU32 top, ImU32 bottom, float rounding);

void drawGradientText(ImDrawList* drawList, ImFont* font, float size, ImVec2 position, const char* text, ImU32 from,
                      ImU32 to);

void drawGlowDot(ImDrawList* drawList, ImVec2 center, float radius, ImU32 color);

// Draws an ImGui image cropped to the given screen rect using a flip in V.
void drawScreenImage(ImDrawList* drawList, GLuint texture, ImVec2 min, ImVec2 max, float rounding, ImU32 tint);

} // namespace vp::theme
