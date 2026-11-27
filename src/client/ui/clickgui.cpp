#include "client/ui/clickgui.h"

#include "client/core/config.h"
#include "client/modules/module.h"
#include "client/features/features.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace vp::client::clickgui {
namespace {

using client::Category;
using client::kCategoryCount;
using client::Module;
using client::ModuleManager;

// Base sizes at 1080p; everything is multiplied by the frame's scale.
constexpr float kColumnWidth = 208.0f;
constexpr float kHeaderHeight = 34.0f;
constexpr float kRowHeight = 30.0f;
constexpr float kGap = 12.0f;
constexpr float kTop = 70.0f;  // leaves room for HUD lines and the lock banner

float g_scale = 1.0f;
float S(float value) { return value * g_scale; }

ImU32 accent() { return theme::accentFor(settings().accentIndex); }

// -------------------------------------------------------------------- state
// Only view state lives here; the modules themselves come from ModuleManager.
struct Column {
    bool open = true;
    bool dragged = false;  // header press turned into a drag, so do not collapse
    ImVec2 offset{};       // user drag from the default layout, in base (unscaled) units
};
Column g_columns[kCategoryCount];
std::unordered_map<const Module*, bool> g_expanded;

void note(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::alpha(theme::kTextDim, 0.85f)));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

// Key bind row shown at the top of every toggleable module's settings.
void bindRow(Module& module) {
    ModuleManager& manager = ModuleManager::instance();
    const bool listening = manager.listening() == &module;
    std::string label = listening ? std::string("press a key...")
                                  : "Bind: " + ModuleManager::keyName(module.key());
    if (ImGui::Button(label.c_str(), ImVec2(-1.0f, 0.0f))) {
        manager.beginListening(listening ? nullptr : &module);
    }
    if (listening) {
        note("Esc / Backspace clears");
    }
}

// ------------------------------------------------------------------ drawing
// Each column's draw list is split once: panel background, settings
// background, then content on top.
enum Layer { kLayerPanel = 0, kLayerSettings = 1, kLayerContent = 2 };

void drawGear(ImDrawList* drawList, ImVec2 center, ImU32 color) {
    const float r = S(4.2f);
    drawList->AddCircle(center, r, color, 12, S(1.3f));
    drawList->AddCircleFilled(center, S(1.5f), color, 8);
    for (int i = 0; i < 6; ++i) {
        const float a = static_cast<float>(i) * 3.14159265f / 3.0f;
        const ImVec2 dir(std::cos(a), std::sin(a));
        drawList->AddLine(ImVec2(center.x + dir.x * r, center.y + dir.y * r),
                          ImVec2(center.x + dir.x * S(6.0f), center.y + dir.y * S(6.0f)), color, S(1.5f));
    }
}

void drawLock(ImDrawList* drawList, ImVec2 center, ImU32 color) {
    const ImVec2 bodyMin(center.x - S(4.0f), center.y - S(1.0f));
    const ImVec2 bodyMax(center.x + S(4.0f), center.y + S(5.0f));
    drawList->AddRectFilled(bodyMin, bodyMax, color, S(1.0f));
    drawList->PathArcTo(ImVec2(center.x, center.y - S(1.0f)), S(2.8f), 3.14159265f, 2.0f * 3.14159265f, 8);
    drawList->PathStroke(color, 0, S(1.4f));
}

void drawArrow(ImDrawList* drawList, ImVec2 center, bool open, ImU32 color) {
    const float a = S(4.0f);
    if (open) {
        drawList->AddTriangleFilled(ImVec2(center.x - a, center.y - a * 0.5f), ImVec2(center.x + a, center.y - a * 0.5f),
                                    ImVec2(center.x, center.y + a * 0.75f), color);
    } else {
        drawList->AddTriangleFilled(ImVec2(center.x - a * 0.5f, center.y - a), ImVec2(center.x - a * 0.5f, center.y + a),
                                    ImVec2(center.x + a * 0.75f, center.y), color);
    }
}

void drawModule(Module& module, float width) {
    ImGui::PushID(&module);
    bool& expanded = g_expanded[&module];
    const bool hasPanel = module.hasSettings() || module.toggleable();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + width, min.y + S(kRowHeight));

    ImGui::InvisibleButton("##row", ImVec2(width, S(kRowHeight)),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (module.toggleable()) {
            module.toggle();
        } else {
            expanded = !expanded;
        }
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && hasPanel) {
        expanded = !expanded;
    }

    ModuleManager& manager = ModuleManager::instance();
    const bool on = module.enabled();
    const bool locked = !manager.permitted(module);
    if (hovered) {
        if (module.description()[0]) {
            ImGui::SetTooltip("%s", module.description());
        }
    }

    // Row background: accent bar + tint when on, soft highlight on hover.
    if (on) {
        drawList->AddRectFilled(ImVec2(min.x + S(2.0f), min.y + S(1.0f)), ImVec2(max.x - S(2.0f), max.y - S(1.0f)), theme::alpha(accent(), locked ? 0.16f : (hovered ? 0.34f : 0.26f)), S(6.0f));
        drawList->AddRectFilled(ImVec2(min.x + S(2.0f), min.y + S(4.0f)), ImVec2(min.x + S(5.0f), max.y - S(4.0f)), theme::alpha(accent(), locked ? 0.45f : 1.0f), S(2.0f));
    } else if (hovered) {
        drawList->AddRectFilled(ImVec2(min.x + S(2.0f), min.y + S(1.0f)), ImVec2(max.x - S(2.0f), max.y - S(1.0f)), theme::alpha(IM_COL32_WHITE, 0.06f), S(6.0f));
    }

    ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
    const float textSize = S(14.0f);
    const ImU32 textColor = locked ? theme::alpha(theme::kTextDim, 0.55f)
                                   : (on ? theme::kText : theme::alpha(theme::kText, 0.72f));
    drawList->AddText(font, textSize, ImVec2(min.x + S(11.0f), min.y + (S(kRowHeight) - textSize) * 0.5f), textColor,
                      module.name());

    float right = max.x - S(8.0f);
    if (hasPanel) {
        drawGear(drawList, ImVec2(right - S(6.0f), min.y + S(kRowHeight) * 0.5f),
                 theme::alpha(theme::kText, expanded ? 0.95f : (hovered ? 0.7f : 0.4f)));
        right -= S(18.0f);
    }
    if (locked) {
        drawLock(drawList, ImVec2(right - S(5.0f), min.y + S(kRowHeight) * 0.5f - S(1.0f)),
                 theme::alpha(theme::kTextDim, 0.7f));
        right -= S(16.0f);
    }
    if (module.key() != 0) {
        const std::string key = ModuleManager::keyName(module.key());
        const float keySize = S(11.5f);
        const ImVec2 size = font->CalcTextSizeA(keySize, FLT_MAX, 0.0f, key.c_str());
        const ImVec2 keyMin(right - size.x - S(8.0f), min.y + S(5.0f));
        const ImVec2 keyMax(right, max.y - S(5.0f));
        drawList->AddRectFilled(keyMin, keyMax, theme::alpha(IM_COL32_BLACK, 0.45f), S(3.0f));
        drawList->AddText(font, keySize, ImVec2(keyMin.x + S(4.0f), keyMin.y + (keyMax.y - keyMin.y - keySize) * 0.5f),
                          theme::alpha(theme::kText, 0.75f), key.c_str());
    }

    if (expanded && hasPanel) {
        const ImVec2 start = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(start.x + S(10.0f), start.y + S(6.0f)));
        ImGui::BeginGroup();
        ImGui::PushItemWidth(width - S(20.0f));
        if (module.toggleable() && module.bindable()) {
            bindRow(module);
        }
        module.drawSettings();
        ImGui::PopItemWidth();
        ImGui::EndGroup();
        const float end = ImGui::GetItemRectMax().y + S(8.0f);
        drawList->ChannelsSetCurrent(kLayerSettings);
        drawList->AddRectFilled(ImVec2(start.x + S(2.0f), start.y), ImVec2(start.x + width - S(2.0f), end), theme::alpha(IM_COL32_BLACK, 0.38f), S(6.0f));
        drawList->AddRectFilled(ImVec2(start.x + S(2.0f), start.y + S(3.0f)), ImVec2(start.x + S(4.0f), end - S(3.0f)), theme::alpha(accent(), 0.7f), S(1.5f));
        drawList->ChannelsSetCurrent(kLayerContent);
        ImGui::SetCursorScreenPos(ImVec2(start.x, end));
    }
    ImGui::PopID();
}

void drawCategory(Category category, const std::vector<Module*>& modules, ImVec2 basePos) {
    Column& column = g_columns[static_cast<int>(category)];
    const char* title = client::categoryName(category);
    const float width = S(kColumnWidth);

    ImGui::SetNextWindowPos(ImVec2(basePos.x + S(column.offset.x), basePos.y + S(column.offset.y)), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoBackground |
                                   ImGuiWindowFlags_NoMove;
    char id[48];
    snprintf(id, sizeof(id), "##clickgui_%s", title);
    ImGui::Begin(id, nullptr, flags);
    ImGui::SetWindowFontScale(g_scale);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->ChannelsSplit(3);
    drawList->ChannelsSetCurrent(kLayerContent);

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float header = S(kHeaderHeight);

    // Header: click collapses, drag moves the column, double-click puts it back.
    ImGui::InvisibleButton("##header", ImVec2(width, header));
    if (ImGui::IsItemActivated()) {
        column.dragged = false;
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
        column.dragged = true;
        const ImVec2 delta = ImGui::GetIO().MouseDelta;
        column.offset.x += delta.x / g_scale;
        column.offset.y += delta.y / g_scale;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        column.offset = ImVec2(0.0f, 0.0f);
        column.open = true;
        column.dragged = true;  // the release that follows must not collapse it again
    }
    if (ImGui::IsItemDeactivated() && !column.dragged) {
        column.open = !column.open;
    }
    const bool headerHovered = ImGui::IsItemHovered();

    ImFont* bold = fonts().bold ? fonts().bold : ImGui::GetFont();
    const float titleSize = S(15.0f);
    drawList->AddText(bold, titleSize, ImVec2(origin.x + S(11.0f), origin.y + (header - titleSize) * 0.5f),
                      theme::kText, title);
    char count[8];
    snprintf(count, sizeof(count), "%d", static_cast<int>(modules.size()));
    ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();
    const ImVec2 countSize = smallFont->CalcTextSizeA(S(11.5f), FLT_MAX, 0.0f, count);
    drawList->AddText(smallFont, S(11.5f), ImVec2(origin.x + width - S(26.0f) - countSize.x, origin.y + (header - S(11.5f)) * 0.5f),
                      theme::alpha(theme::kTextDim, 0.6f), count);
    drawArrow(drawList, ImVec2(origin.x + width - S(13.0f), origin.y + header * 0.5f), column.open,
              theme::alpha(theme::kText, headerHovered ? 0.9f : 0.55f));

    if (column.open) {
        ImGui::Dummy(ImVec2(width, S(3.0f)));
        for (Module* module : modules) {
            drawModule(*module, width);
        }
        ImGui::Dummy(ImVec2(width, S(4.0f)));
    }

    const ImVec2 end(origin.x + width, ImGui::GetCursorScreenPos().y);
    drawList->ChannelsSetCurrent(kLayerPanel);
    const ImVec2 bottom(end.x, column.open ? end.y : origin.y + header);
    const float round = S(10.0f);
    // drop shadow, body, header, accent underline, hairline border
    drawList->AddRectFilled(ImVec2(origin.x + S(2.0f), origin.y + S(4.0f)), ImVec2(bottom.x + S(2.0f), bottom.y + S(5.0f)),
                            theme::alpha(IM_COL32_BLACK, 0.35f), round);
    drawList->AddRectFilled(origin, bottom, theme::alpha(IM_COL32(18, 18, 21, 255), 0.95f), round);
    drawList->AddRectFilled(origin, ImVec2(end.x, origin.y + header), theme::alpha(IM_COL32(28, 28, 32, 255), 0.98f), round,
                            column.open ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll);
    if (column.open) {
        drawList->AddRectFilled(ImVec2(origin.x, origin.y + header - S(2.0f)), ImVec2(end.x, origin.y + header),
                                theme::alpha(accent(), 0.95f));
    }
    drawList->AddRect(origin, bottom, theme::alpha(IM_COL32_WHITE, 0.10f), round);
    drawList->ChannelsMerge();
    ImGui::End();
}

// Explains why rows are greyed out, so a locked menu does not look broken.
void drawLockBanner(ImVec2 display) {
    const ModuleManager& manager = ModuleManager::instance();
    if (manager.lockReason().empty()) {
        return;
    }
    const client::ServerContext& context = manager.serverContext();
    std::string where = context.known && !context.address.empty() ? context.address : std::string("this server");
    const size_t port = where.rfind(':');
    if (port != std::string::npos && where.find(':') == port) where.resize(port);  // host:port -> host
    char text[256];
    snprintf(text, sizeof(text),
             "Modules paused: %s isn't on your allowlist. They run in single player and on servers you add "
             "under Client > ClickGUI.",
             where.c_str());
    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    ImFont* font = fonts().medium ? fonts().medium : ImGui::GetFont();
    const float size = S(13.0f);
    const ImVec2 textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const ImVec2 min((display.x - textSize.x) * 0.5f - S(16.0f), S(kTop) - S(44.0f));
    const ImVec2 max(min.x + textSize.x + S(32.0f), min.y + S(30.0f));
    drawList->AddRectFilled(min, max, theme::alpha(IM_COL32(18, 18, 21, 255), 0.95f), S(15.0f));
    drawList->AddRect(min, max, theme::alpha(theme::kAccentAmber, 0.6f), S(15.0f));
    drawLock(drawList, ImVec2(min.x + S(14.0f), (min.y + max.y) * 0.5f - S(1.0f)), theme::kAccentAmber);
    drawList->AddText(font, size, ImVec2(min.x + S(26.0f), min.y + (S(30.0f) - size) * 0.5f),
                      theme::alpha(theme::kText, 0.9f), text);
}

} // namespace

void draw(ImVec2 display) {
    // Scale with the window: 1.0 at 1080p, clamped, times the user's setting.
    g_scale = std::clamp(display.y / 1080.0f, 0.85f, 2.2f) * std::clamp(settings().menuScale, 0.6f, 1.6f);

    // Dim the game behind the menu so the columns read clearly.
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), display, theme::alpha(IM_COL32_BLACK, 0.45f));

    const ImVec4 accentVec = ImGui::ColorConvertU32ToFloat4(accent());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(5.0f), S(5.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(7.0f), S(4.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, S(4.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, S(10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, S(3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(6.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(IM_COL32(34, 34, 39, 255)));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImGui::ColorConvertU32ToFloat4(IM_COL32(44, 44, 50, 255)));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImGui::ColorConvertU32ToFloat4(IM_COL32(52, 52, 58, 255)));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, accentVec);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, accentVec);
    ImGui::PushStyleColor(ImGuiCol_CheckMark, accentVec);
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::ColorConvertU32ToFloat4(IM_COL32(40, 40, 46, 255)));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::ColorConvertU32ToFloat4(theme::alpha(accent(), 0.55f)));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::ColorConvertU32ToFloat4(theme::alpha(accent(), 0.75f)));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kText));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(IM_COL32(24, 24, 28, 250)));
    ImGui::PushFont(fonts().smallFont ? fonts().smallFont : ImGui::GetFont());

    // Columns for categories that have modules, centred along the top.
    std::vector<std::pair<Category, std::vector<Module*>>> columns;
    for (int c = 0; c < kCategoryCount; ++c) {
        const Category category = static_cast<Category>(c);
        std::vector<Module*> modules = ModuleManager::instance().inCategory(category);
        if (!modules.empty()) {
            columns.emplace_back(category, std::move(modules));
        }
    }
    const float total = static_cast<float>(columns.size()) * S(kColumnWidth + kGap) - S(kGap);
    float x = std::max(S(12.0f), (display.x - total) * 0.5f);
    for (const auto& [category, modules] : columns) {
        drawCategory(category, modules, ImVec2(x, S(kTop)));
        x += S(kColumnWidth + kGap);
    }

    drawLockBanner(display);

    ImGui::PopFont();
    ImGui::PopStyleColor(11);
    ImGui::PopStyleVar(7);
}

} // namespace vp::client::clickgui

