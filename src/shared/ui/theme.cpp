#include "shared/ui/theme.h"

#include "shared/gl/gl.h"

#include <cmath>
#include <cstdio>

namespace vp::theme {

ImU32 alpha(ImU32 color, float multiplier) {
    if (multiplier < 0.0f) multiplier = 0.0f;
    if (multiplier > 1.0f) multiplier = 1.0f;
    const ImU32 a = static_cast<ImU32>(((color >> IM_COL32_A_SHIFT) & 0xFF) * multiplier);
    return (color & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
}

ImU32 mix(ImU32 a, ImU32 b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    const int ar = (a >> IM_COL32_R_SHIFT) & 0xFF;
    const int ag = (a >> IM_COL32_G_SHIFT) & 0xFF;
    const int ab = (a >> IM_COL32_B_SHIFT) & 0xFF;
    const int aa = (a >> IM_COL32_A_SHIFT) & 0xFF;
    const int br = (b >> IM_COL32_R_SHIFT) & 0xFF;
    const int bg = (b >> IM_COL32_G_SHIFT) & 0xFF;
    const int bb = (b >> IM_COL32_B_SHIFT) & 0xFF;
    const int ba = (b >> IM_COL32_A_SHIFT) & 0xFF;
    return IM_COL32(static_cast<int>(ar + (br - ar) * t), static_cast<int>(ag + (bg - ag) * t),
                    static_cast<int>(ab + (bb - ab) * t), static_cast<int>(aa + (ba - aa) * t));
}

ImVec4 vec4(ImU32 color, float alphaMultiplier) {
    const ImVec4 base = ImGui::ColorConvertU32ToFloat4(alpha(color, alphaMultiplier));
    return base;
}

ImU32 accentFor(int index) {
    switch (index & 3) {
    case 0: return kAccent;      // cherry
    case 1: return kAccentPink;  // petal
    case 2: return IM_COL32(178, 38, 44, 255); // oxblood
    default: return kAccentAlt;  // blossom
    }
}

float easeOutCubic(float t) {
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

float easeInOutCubic(float t) {
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) / 2.0f;
}

float easeOutBack(float t) {
    constexpr float c1 = 1.70158f;
    constexpr float c3 = c1 + 1.0f;
    const float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

float damp(float current, float target, float deltaTime, float speed) {
    const float factor = 1.0f - std::exp(-speed * deltaTime);
    return current + (target - current) * factor;
}

void Spring::step(float deltaTime, float stiffness, float damping) {
    // Sub-step for stability when a frame is slow.
    const float step = deltaTime > 0.05f ? 0.05f / 3.0f : deltaTime;
    for (int i = 0; i < (deltaTime > 0.05f ? 3 : 1); ++i) {
        const float accel = (target - value) * stiffness - velocity * damping;
        velocity += accel * step;
        value += velocity * step;
    }
}

void applyStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 22.0f;
    style.ChildRounding = 18.0f;
    style.FrameRounding = 12.0f;
    style.PopupRounding = 16.0f;
    style.ScrollbarRounding = 12.0f;
    style.GrabRounding = 10.0f;
    style.TabRounding = 12.0f;
    style.WindowPadding = ImVec2(0.0f, 0.0f);
    style.FramePadding = ImVec2(14.0f, 9.0f);
    style.CellPadding = ImVec2(10.0f, 8.0f);
    style.ItemSpacing = ImVec2(10.0f, 10.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    style.ScrollbarSize = 8.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 0.0f;
    style.FrameBorderSize = 0.0f;
    style.PopupBorderSize = 0.0f;
    style.AntiAliasedLines = true;
    style.AntiAliasedFill = true;
    style.WindowTitleAlign = ImVec2(0.0f, 0.5f);

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = vec4(kText);
    colors[ImGuiCol_TextDisabled] = vec4(kTextDim);
    colors[ImGuiCol_WindowBg] = vec4(kPanel);
    colors[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    colors[ImGuiCol_PopupBg] = vec4(IM_COL32(18, 18, 20, 250));
    colors[ImGuiCol_Border] = vec4(kPanelLine);
    colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    colors[ImGuiCol_FrameBg] = vec4(IM_COL32(32, 32, 35, 185));
    colors[ImGuiCol_FrameBgHovered] = vec4(IM_COL32(45, 44, 47, 205));
    colors[ImGuiCol_FrameBgActive] = vec4(IM_COL32(56, 54, 57, 225));
    colors[ImGuiCol_Button] = vec4(IM_COL32(38, 37, 40, 190));
    colors[ImGuiCol_ButtonHovered] = vec4(alpha(kAccent, 0.30f));
    colors[ImGuiCol_ButtonActive] = vec4(alpha(kAccent, 0.45f));
    colors[ImGuiCol_Header] = vec4(alpha(kAccent, 0.22f));
    colors[ImGuiCol_HeaderHovered] = vec4(alpha(kAccent, 0.30f));
    colors[ImGuiCol_HeaderActive] = vec4(alpha(kAccent, 0.40f));
    colors[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    colors[ImGuiCol_ScrollbarGrab] = vec4(alpha(kAccent, 0.28f));
    colors[ImGuiCol_ScrollbarGrabHovered] = vec4(alpha(kAccent, 0.45f));
    colors[ImGuiCol_ScrollbarGrabActive] = vec4(alpha(kAccent, 0.60f));
    colors[ImGuiCol_CheckMark] = vec4(kAccent);
    colors[ImGuiCol_SliderGrab] = vec4(kAccent);
    colors[ImGuiCol_SliderGrabActive] = vec4(kAccentAlt);
    colors[ImGuiCol_Separator] = vec4(kPanelLine);
}

void gradientRect(ImDrawList* drawList, ImVec2 min, ImVec2 max, ImU32 top, ImU32 bottom, float rounding) {
    if (rounding <= 0.5f || (max.y - min.y) <= rounding * 2.0f) {
        drawList->AddRectFilledMultiColor(min, max, top, top, bottom, bottom);
        return;
    }
    drawList->AddRectFilled(min, max, mix(top, bottom, 0.5f), rounding);
    drawList->AddRectFilledMultiColor(ImVec2(min.x, min.y + rounding), ImVec2(max.x, max.y - rounding), top, top,
                                      bottom, bottom);
}

void drawShadow(ImDrawList* drawList, ImVec2 min, ImVec2 max, float rounding, ImU32 color, float spread,
                int layers) {
    if (layers <= 0 || spread <= 0.0f) {
        return;
    }
    for (int i = layers; i >= 1; --i) {
        const float t = static_cast<float>(i) / static_cast<float>(layers);
        const float offset = spread * t;
        const float a = (1.0f - t) * 0.16f + 0.012f;
        drawList->AddRectFilled(ImVec2(min.x - offset, min.y - offset + 2.0f),
                                ImVec2(max.x + offset, max.y + offset + 2.0f), alpha(color, a), rounding + offset);
    }
}

void drawGlass(ImDrawList* drawList, ImVec2 min, ImVec2 max, float rounding, ImU32 topTint, ImU32 bottomTint,
               float borderStrength) {
    // 1px gradient edge, then the inset glass fill on top of it.
    vp::theme::gradientRect(drawList, min, max, alpha(kAccent, 0.55f * borderStrength), alpha(kAccentAlt, 0.18f), rounding);

    const ImVec2 innerMin(min.x + 1.0f, min.y + 1.0f);
    const ImVec2 innerMax(max.x - 1.0f, max.y - 1.0f);
    vp::theme::gradientRect(drawList, innerMin, innerMax, topTint, mix(topTint, bottomTint, 0.55f), rounding - 1.0f);

    // Inner top highlight for the glass look.
    drawList->AddLine(ImVec2(innerMin.x + rounding * 0.6f, innerMin.y + 1.0f),
                      ImVec2(innerMax.x - rounding * 0.6f, innerMin.y + 1.0f), alpha(IM_COL32_WHITE, 0.06f), 1.0f);
}

void drawGradientBorder(ImDrawList* drawList, ImVec2 min, ImVec2 max, float rounding, ImU32 from, ImU32 to,
                        float thickness) {
    // Strokes the four edges only. Filling the rect here would paint the whole
    // panel in the accent colour, which is not what a border means.
    const float r = rounding > 0.0f ? rounding : 0.0f;
    const ImVec2 topMin(min.x + r, min.y);
    const ImVec2 topMax(max.x - r, min.y + thickness);
    drawList->AddRectFilledMultiColor(topMin, topMax, from, to, to, from);

    const ImVec2 bottomMin(min.x + r, max.y - thickness);
    const ImVec2 bottomMax(max.x - r, max.y);
    drawList->AddRectFilledMultiColor(bottomMin, bottomMax, from, to, to, from);

    drawList->AddRectFilled(ImVec2(min.x, min.y + r), ImVec2(min.x + thickness, max.y - r), from);
    drawList->AddRectFilled(ImVec2(max.x - thickness, min.y + r), ImVec2(max.x, max.y - r), to);
}

void drawGradientText(ImDrawList* drawList, ImFont* font, float size, ImVec2 position, const char* text, ImU32 from,
                      ImU32 to) {
    if (!font || !text) {
        return;
    }
    const float total = ImGui::CalcTextSize(text).x;
    if (total <= 0.0f) {
        return;
    }
    float cursor = 0.0f;
    for (const char* c = text; *c; ++c) {
        const char glyph[2] = {*c, '\0'};
        const float advance = font->CalcTextSizeA(size, FLT_MAX, 0.0f, glyph).x;
        const ImU32 color = mix(from, to, (cursor + advance * 0.5f) / total);
        drawList->AddText(font, size, ImVec2(position.x + cursor, position.y), color, glyph);
        cursor += advance;
    }
}

void drawGlowDot(ImDrawList* drawList, ImVec2 center, float radius, ImU32 color) {
    for (int i = 6; i >= 1; --i) {
        const float t = static_cast<float>(i) / 6.0f;
        drawList->AddCircleFilled(center, radius * (1.0f + t * 1.6f), alpha(color, 0.10f * (1.0f - t)), 32);
    }
    drawList->AddCircleFilled(center, radius, color, 24);
}

void drawScreenImage(ImDrawList* drawList, GLuint texture, ImVec2 min, ImVec2 max, float rounding, ImU32 tint) {
    if (texture == 0) {
        return;
    }
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (display.x <= 0.0f || display.y <= 0.0f) {
        return;
    }
    const ImVec2 uv0(min.x / display.x, 1.0f - max.y / display.y);
    const ImVec2 uv1(max.x / display.x, 1.0f - min.y / display.y);
    drawList->AddImageRounded(static_cast<ImTextureID>(texture), min, max, uv0, uv1, tint, rounding);
}

} // namespace vp::theme
