#include <algorithm>
#include "shared/ui/widgets.h"

#include "shared/ui/fonts.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace vp::ui {
namespace {

struct AnimState {
    float hover = 0.0f;
    float press = 0.0f;
    theme::Spring on;
    float lastSeen = 0.0f;
};

struct Ripple {
    ImVec2 position;
    float startTime = 0.0f;
    ImU32 color = 0;
};

std::unordered_map<ImGuiID, AnimState> g_anim;
std::unordered_map<ImGuiID, std::vector<Ripple>> g_ripples;
std::unordered_map<ImGuiID, float> g_panels;

AnimState& animFor(ImGuiID id) {
    AnimState& state = g_anim[id];
    state.lastSeen = (float)ImGui::GetTime();
    return state;
}

float dt() { return ImGui::GetIO().DeltaTime; }

void centeredText(ImDrawList* drawList, ImFont* font, float size, ImVec2 center, ImU32 color, const char* text) {
    const ImVec2 textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    drawList->AddText(font, size, ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f), color, text);
}

void drawRipples(ImDrawList* drawList, ImGuiID id, ImVec2 min, ImVec2 max, float rounding) {
    auto it = g_ripples.find(id);
    if (it == g_ripples.end()) {
        return;
    }
    const float now = (float)ImGui::GetTime();
    std::vector<Ripple>& ripples = it->second;
    drawList->PushClipRect(min, max, true);
    for (size_t i = 0; i < ripples.size();) {
        const float age = now - ripples[i].startTime;
        if (age > 0.65f) {
            ripples.erase(ripples.begin() + static_cast<long long>(i));
            continue;
        }
        const float t = age / 0.65f;
        const float radius = 8.0f + theme::easeOutCubic(t) * 130.0f;
        drawList->AddCircleFilled(ripples[i].position, radius, theme::alpha(ripples[i].color, 0.30f * (1.0f - t)), 40);
        ++i;
    }
    drawList->PopClipRect();
    (void)rounding;
}

} // namespace

float panelAnimation(ImGuiID id, float speed) {
    float& value = g_panels[id];
    value = theme::damp(value, 1.0f, dt(), speed);
    return value;
}

void resetPanelAnimation(ImGuiID id) { g_panels[id] = 0.0f; }

void Card(ImVec2 min, ImVec2 max, ImU32 accent, float rounding, float intensity) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    theme::drawShadow(drawList, min, max, rounding, theme::alpha(IM_COL32_BLACK, 0.55f * intensity), 16.0f, 8);
    theme::drawGlass(drawList, min, max, rounding, theme::alpha(theme::mix(theme::kPanelSoft, accent, 0.05f),
                                                                   0.92f * intensity),
                     theme::alpha(theme::kPanel, 0.94f * intensity), 0.8f);
    // Accent sliver on the left edge.
    drawList->AddRectFilled(ImVec2(min.x + 1.0f, min.y + rounding * 0.55f),
                            ImVec2(min.x + 3.0f, max.y - rounding * 0.55f), theme::alpha(accent, 0.55f), 2.0f);
}

void SectionLabel(const char* text, ImU32 accent) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::PushFont(fonts().smallFont);
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    ImGui::PopFont();

    drawList->AddCircleFilled(ImVec2(pos.x + 3.0f, pos.y + textSize.y * 0.5f + 1.0f), 3.0f,
                              theme::alpha(accent, 0.9f), 16);
    ImGui::SetCursorScreenPos(ImVec2(pos.x + 12.0f, pos.y));
    ImGui::PushFont(fonts().smallFont);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec4(theme::kTextDim));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f, 6.0f));
}

void KeyHint(const char* key, const char* text, ImU32 accent) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::PushFont(fonts().smallFont);
    const ImVec2 keySize = ImGui::CalcTextSize(key);
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    ImGui::PopFont();

    const float padX = 7.0f;
    const float height = 20.0f;
    const ImVec2 keyMin = pos;
    const ImVec2 keyMax(pos.x + keySize.x + padX * 2.0f, pos.y + height);
    drawList->AddRectFilled(keyMin, keyMax, theme::alpha(accent, 0.18f), 6.0f);
    drawList->AddRect(keyMin, keyMax, theme::alpha(accent, 0.45f), 6.0f);
    ImGui::SetCursorScreenPos(ImVec2(keyMin.x + padX, keyMin.y + (height - keySize.y) * 0.5f));
    ImGui::PushFont(fonts().smallFont);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec4(theme::kText));
    ImGui::TextUnformatted(key);
    ImGui::PopStyleColor();
    ImGui::PopFont();

    ImGui::SetCursorScreenPos(ImVec2(keyMax.x + 8.0f, keyMin.y + (height - textSize.y) * 0.5f));
    ImGui::PushFont(fonts().smallFont);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec4(theme::kTextFaint));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
}

void ProgressRing(ImDrawList* drawList, ImVec2 center, float radius, float progress, ImU32 color, float thickness) {
    const int segments = 64;
    const float clamped = progress < 0.0f ? 0.0f : (progress > 1.0f ? 1.0f : progress);
    drawList->PathClear();
    drawList->PathArcTo(center, radius, -1.5707963f, -1.5707963f + 6.2831853f * clamped, segments);
    drawList->PathStroke(theme::alpha(color, 0.95f), 0, thickness);
}

bool Toggle(const char* id, bool* value, ImU32 accent) {
    const ImGuiID uid = ImGui::GetID(id);
    AnimState& state = animFor(uid);

    const float height = 28.0f;
    const float width = 52.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(width, height));

    const bool hovered = ImGui::IsItemHovered();
    bool changed = false;
    if (ImGui::IsItemClicked()) {
        *value = !*value;
        changed = true;
    }

    state.hover = theme::damp(state.hover, hovered ? 1.0f : 0.0f, dt(), 18.0f);
    state.on.target = *value ? 1.0f : 0.0f;
    state.on.step(dt());

    const float t = state.on.value;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = pos;
    const ImVec2 max(pos.x + width, pos.y + height);

    if (t > 0.01f || state.hover > 0.01f) {
        theme::drawShadow(drawList, min, max, height * 0.5f, accent, 5.0f + 7.0f * state.hover * t, 4);
    }

    const ImU32 track = theme::mix(IM_COL32(46, 44, 46, 235), accent, t);
    drawList->AddRectFilled(min, max, theme::mix(track, theme::kPanelSoft, 0.25f), height * 0.5f);
    vp::theme::gradientRect(drawList, min, max, theme::alpha(track, 0.35f + 0.55f * t), theme::alpha(theme::mix(track, IM_COL32(0, 0, 0, 255), 0.15f), 0.9f), height * 0.5f);
    drawList->AddRect(min, max, theme::alpha(IM_COL32_WHITE, 0.05f + 0.10f * state.hover), height * 0.5f);

    const float knobRadius = height * 0.36f;
    const float centerX = min.x + height * 0.5f + (width - height) * theme::easeOutCubic(t);
    const ImVec2 knob(centerX, min.y + height * 0.5f);
    drawList->AddCircleFilled(ImVec2(knob.x + 0.5f, knob.y + 1.0f), knobRadius, theme::alpha(IM_COL32_BLACK, 0.28f), 28);
    drawList->AddCircleFilled(knob, knobRadius, IM_COL32(246, 243, 255, 255), 28);
    drawList->AddCircleFilled(ImVec2(knob.x - knobRadius * 0.22f, knob.y - knobRadius * 0.30f), knobRadius * 0.34f,
                              theme::alpha(IM_COL32_WHITE, 0.85f), 20);
    return changed;
}

bool SliderFloat(const char* id, const char* label, float* value, float min, float max, const char* format) {
    const ImGuiID uid = ImGui::GetID(id);
    AnimState& state = animFor(uid);

    const float rowHeight = 48.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x > 40.0f ? ImGui::GetContentRegionAvail().x : 200.0f;
    ImGui::InvisibleButton(id, ImVec2(width, rowHeight));

    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();

    const float trackMinX = pos.x + 4.0f;
    const float trackMaxX = pos.x + width - 4.0f;
    const float trackWidth = trackMaxX - trackMinX;
    const float trackY = pos.y + rowHeight - 13.0f;

    bool changed = false;
    if (active) {
        const float mx = ImGui::GetIO().MousePos.x;
        float t = (mx - trackMinX) / (trackWidth > 1.0f ? trackWidth : 1.0f);
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        const float newValue = min + t * (max - min);
        if (newValue != *value) {
            *value = newValue;
            changed = true;
        }
    }

    state.hover = theme::damp(state.hover, (hovered || active) ? 1.0f : 0.0f, dt(), 20.0f);
    const float ratio = (max - min) > 0.0001f ? ((*value - min) / (max - min)) : 0.0f;
    const float clampedRatio = ratio < 0.0f ? 0.0f : (ratio > 1.0f ? 1.0f : ratio);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ImGui::PushFont(fonts().regular);
    drawList->AddText(fonts().regular, 15.0f, ImVec2(pos.x + 2.0f, pos.y + 2.0f), theme::alpha(theme::kText, 0.92f),
                      label);
    ImGui::PopFont();

    char buffer[64];
    snprintf(buffer, sizeof(buffer), format, *value);
    ImGui::PushFont(fonts().medium);
    const ImVec2 valueSize = fonts().medium->CalcTextSizeA(15.0f, FLT_MAX, 0.0f, buffer);
    drawList->AddText(fonts().medium, 15.0f, ImVec2(pos.x + width - valueSize.x - 2.0f, pos.y + 2.0f),
                      theme::alpha(theme::kAccentAlt, 0.9f), buffer);
    ImGui::PopFont();

    const ImVec2 trackMin(trackMinX, trackY);
    const ImVec2 trackMax(trackMaxX, trackY + 6.0f);
    drawList->AddRectFilled(trackMin, trackMax, IM_COL32(44, 42, 44, 220), 3.0f);
    if (clampedRatio > 0.001f) {
        vp::theme::gradientRect(drawList, trackMin, ImVec2(trackMinX + trackWidth * clampedRatio, trackY + 6.0f), theme::kAccent, theme::kAccent, 3.0f);
    }

    const float knobX = trackMinX + trackWidth * clampedRatio;
    const float knobRadius = 5.5f + state.hover * 1.6f;
    theme::drawShadow(drawList, ImVec2(knobX - knobRadius, trackY - knobRadius + 3.0f),
                      ImVec2(knobX + knobRadius, trackY + 3.0f + knobRadius), knobRadius, theme::kAccentAlt,
                      6.0f * state.hover, 3);
    drawList->AddCircleFilled(ImVec2(knobX, trackY + 3.0f), knobRadius, IM_COL32(250, 248, 255, 255), 24);
    return changed;
}

bool SliderInt(const char* id, const char* label, int* value, int min, int max, const char* format) {
    float temporary = static_cast<float>(*value);
    char buffer[128];
    snprintf(buffer, sizeof(buffer), "%s##int", id);
    if (SliderFloat(buffer, label, &temporary, static_cast<float>(min), static_cast<float>(max), format)) {
        const int rounded = static_cast<int>(std::lround(temporary));
        if (rounded != *value) {
            *value = rounded;
            return true;
        }
    }
    return false;
}

bool Chip(const char* label, bool selected, ImU32 accent) {
    const ImGuiID uid = ImGui::GetID(label);
    AnimState& state = animFor(uid);

    ImGui::PushFont(fonts().medium);
    const ImVec2 textSize = fonts().medium->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, label);
    ImGui::PopFont();

    const ImVec2 size(textSize.x + 30.0f, 30.0f);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(label, size);

    const bool hovered = ImGui::IsItemHovered();
    bool clicked = false;
    if (ImGui::IsItemClicked()) {
        clicked = true;
        g_ripples[uid].push_back({ImGui::GetIO().MousePos, (float)ImGui::GetTime(), accent});
    }

    state.hover = theme::damp(state.hover, hovered ? 1.0f : 0.0f, dt(), 18.0f);
    state.on.target = selected ? 1.0f : 0.0f;
    state.on.step(dt());
    const float t = state.on.value;

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = pos;
    const ImVec2 max(pos.x + size.x, pos.y + size.y);

    const ImU32 fill = theme::mix(IM_COL32(40, 38, 40, 170), theme::alpha(accent, 0.26f), t);
    drawList->AddRectFilled(min, max, theme::mix(fill, theme::alpha(accent, 0.10f), state.hover * 0.6f), size.y * 0.5f);
    drawList->AddRect(min, max, theme::alpha(theme::mix(IM_COL32_WHITE, accent, t), 0.08f + 0.35f * t), size.y * 0.5f);
    drawRipples(drawList, uid, min, max, size.y * 0.5f);

    ImGui::PushFont(fonts().medium);
    const ImU32 textColor = theme::mix(theme::kTextDim, theme::kText, 0.35f + 0.65f * t);
    centeredText(drawList, fonts().medium, 14.0f, ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f), textColor,
                 label);
    ImGui::PopFont();
    return clicked;
}

bool AccentButton(const char* id, const char* label, ImVec2 size, ImU32 from, ImU32 to, float rounding) {
    const ImGuiID uid = ImGui::GetID(id);
    AnimState& state = animFor(uid);

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);

    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    bool clicked = false;
    if (ImGui::IsItemClicked()) {
        clicked = true;
        g_ripples[uid].push_back({ImGui::GetIO().MousePos, (float)ImGui::GetTime(), IM_COL32_WHITE});
    }

    state.hover = theme::damp(state.hover, hovered ? 1.0f : 0.0f, dt(), 16.0f);
    state.press = theme::damp(state.press, active ? 1.0f : 0.0f, dt(), 22.0f);

    const float scale = 1.0f - state.press * 0.02f;
    const ImVec2 center(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
    ImVec2 min(center.x - size.x * 0.5f * scale, center.y - size.y * 0.5f * scale);
    ImVec2 max(center.x + size.x * 0.5f * scale, center.y + size.y * 0.5f * scale);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    theme::drawShadow(drawList, min, max, rounding, theme::alpha(from, 0.55f), 10.0f + state.hover * 14.0f, 9);

    vp::theme::gradientRect(drawList, min, max, from, to, rounding);

    // Slow sheen, brighter on hover so the button responds before the click.
    const float time = static_cast<float>(ImGui::GetTime());
    const float sweep = std::fmod(time * 0.32f, 1.6f) - 0.3f;
    const float bandX = min.x + (max.x - min.x) * sweep;
    const float band = size.x * (0.28f + 0.10f * state.hover);
    drawList->PushClipRect(min, max, true);
    vp::theme::gradientRect(drawList, ImVec2(bandX, min.y), ImVec2(bandX + band, max.y),
                            theme::alpha(IM_COL32_WHITE, 0.0f),
                            theme::alpha(IM_COL32_WHITE, 0.10f + 0.12f * state.hover), 0.0f);
    drawList->PopClipRect();

    // Top inner highlight so the face reads as raised.
    drawList->AddRectFilled(min, ImVec2(max.x, min.y + 1.0f), theme::alpha(IM_COL32_WHITE, 0.16f), rounding,
                            ImDrawFlags_RoundCornersTop);

    drawRipples(drawList, uid, min, max, rounding);
    drawList->AddRect(min, max, theme::alpha(IM_COL32_WHITE, 0.12f + 0.22f * state.hover), rounding);

    ImGui::PushFont(fonts().bold);
    centeredText(drawList, fonts().bold, 17.0f, center, IM_COL32(252, 250, 255, 255), label);
    ImGui::PopFont();
    return clicked;
}

bool GhostButton(const char* id, const char* label, ImVec2 size) {
    const ImGuiID uid = ImGui::GetID(id);
    AnimState& state = animFor(uid);

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    bool clicked = false;
    if (ImGui::IsItemClicked()) {
        clicked = true;
    }

    state.hover = theme::damp(state.hover, hovered ? 1.0f : 0.0f, dt(), 16.0f);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = pos;
    const ImVec2 max(pos.x + size.x, pos.y + size.y);
    const float rounding = size.y * 0.5f;
    drawList->AddRectFilled(min, max, theme::alpha(IM_COL32_WHITE, 0.035f + 0.05f * state.hover), rounding);
    drawList->AddRect(min, max, theme::alpha(theme::kTextDim, 0.10f + 0.18f * state.hover), rounding);

    ImGui::PushFont(fonts().medium);
    centeredText(drawList, fonts().medium, 14.0f, ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f),
                 theme::mix(theme::kTextDim, theme::kText, state.hover), label);
    ImGui::PopFont();
    return clicked;
}

bool Dropdown(const char* id, const char* label, int* value, const char* const* items, int count) {
    const ImGuiID uid = ImGui::GetID(id);
    AnimState& state = animFor(uid);
    (void)uid;

    const float width = ImGui::GetContentRegionAvail().x > 60.0f ? ImGui::GetContentRegionAvail().x : 220.0f;
    const float rowHeight = 40.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    if (label && *label) {
        ImGui::PushFont(fonts().smallFont);
        ImGui::PushStyleColor(ImGuiCol_Text, theme::vec4(theme::kTextDim));
        ImGui::TextUnformatted(label);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }

    const ImVec2 headerPos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(width, rowHeight));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();

    state.hover = theme::damp(state.hover, hovered ? 1.0f : 0.0f, dt(), 16.0f);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = headerPos;
    const ImVec2 max(headerPos.x + width, headerPos.y + rowHeight);
    drawList->AddRectFilled(min, max, theme::alpha(IM_COL32(255, 255, 255, 255), 0.04f + 0.04f * state.hover),
                            12.0f);
    drawList->AddRect(min, max, theme::alpha(theme::kTextDim, 0.12f), 12.0f);

    ImGui::PushFont(fonts().regular);
    const char* selected = (value && *value >= 0 && *value < count) ? items[*value] : "";
    drawList->AddText(fonts().regular, 15.0f, ImVec2(min.x + 14.0f, min.y + (rowHeight - 18.0f) * 0.5f),
                      theme::kText, selected);
    ImGui::PopFont();
    drawList->AddTriangleFilled(ImVec2(max.x - 22.0f, min.y + rowHeight * 0.5f - 3.0f),
                                ImVec2(max.x - 12.0f, min.y + rowHeight * 0.5f - 3.0f),
                                ImVec2(max.x - 17.0f, min.y + rowHeight * 0.5f + 3.0f), theme::kTextDim);

    bool changed = false;
    if (clicked) {
        ImGui::OpenPopup(id);
    }

    ImGui::SetNextWindowPos(ImVec2(min.x, max.y + 6.0f));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
    if (ImGui::BeginPopup(id)) {
        for (int i = 0; i < count; ++i) {
            ImGui::PushID(i);
            const ImVec2 itemPos = ImGui::GetCursorScreenPos();
            const float itemWidth = ImGui::GetContentRegionAvail().x;
            ImGui::InvisibleButton("row", ImVec2(itemWidth, 32.0f));
            const bool itemHovered = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) {
                *value = i;
                changed = true;
                ImGui::CloseCurrentPopup();
            }
            ImDrawList* popupList = ImGui::GetWindowDrawList();
            if (itemHovered) {
                popupList->AddRectFilled(itemPos, ImVec2(itemPos.x + itemWidth, itemPos.y + 32.0f),
                                         theme::alpha(theme::kAccent, 0.20f), 8.0f);
            }
            ImGui::PushFont(fonts().regular);
            popupList->AddText(fonts().regular, 15.0f, ImVec2(itemPos.x + 10.0f, itemPos.y + 7.0f),
                               i == *value ? theme::kAccentAlt : theme::kText, items[i]);
            ImGui::PopFont();
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }
    (void)pos;
    return changed;
}

} // namespace vp::ui




