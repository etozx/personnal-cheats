#include "client/ui/hud.h"

#include "client/core/config.h"
#include "client/features/features.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"

#include <cmath>
#include <string>
#include <vector>

namespace vp::client::hud {
namespace {

theme::Spring g_pulse;

} // namespace

void draw(ImDrawList* drawList, ImVec2 display) {
    if (settings().menuVisible) {
        return;  // the click GUI covers the same corner; show the HUD only while playing
    }
    const float time = static_cast<float>(ImGui::GetTime());
    const ImU32 accent = theme::accentFor(settings().accentIndex);

    // Watermark pill.
    const ImVec2 origin(18.0f, 18.0f);
    const float width = 186.0f;
    const float height = 38.0f;
    const ImVec2 min = origin;
    const ImVec2 max(origin.x + width, origin.y + height);

    theme::drawShadow(drawList, min, max, height * 0.5f, theme::alpha(IM_COL32_BLACK, 0.45f), 10.0f, 5);
    vp::theme::gradientRect(drawList, min, max, theme::alpha(theme::kPanelSoft, 0.82f), theme::alpha(theme::kPanelSoft, 0.86f), height * 0.5f);
    drawList->AddRect(min, max, theme::alpha(accent, 0.32f), height * 0.5f);

    const float pulse = 0.55f + 0.45f * static_cast<float>(std::sin(time * 2.4f));
    drawList->AddCircleFilled(ImVec2(min.x + 20.0f, min.y + height * 0.5f), 9.0f,
                              theme::alpha(accent, 0.14f * pulse), 24);
    drawList->AddCircleFilled(ImVec2(min.x + 20.0f, min.y + height * 0.5f), 4.0f, theme::alpha(accent, 0.95f), 20);

    ImFont* bold = fonts().medium ? fonts().medium : ImGui::GetFont();
    ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();
    drawList->AddText(bold, 15.0f, ImVec2(min.x + 36.0f, min.y + 6.0f), theme::kText, "VESPER");
    drawList->AddText(smallFont, 12.0f, ImVec2(min.x + 36.0f, min.y + 22.0f), theme::alpha(theme::kTextFaint, 0.95f),
                      "1.21.11 Â· fabric");
    if (ImGui::GetIO().DisplaySize.x > 0.0f) {
        char tps[32];
        snprintf(tps, sizeof(tps), "%.0f tps", vp::features::status().tps);
        const ImVec2 size = smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, tps);
        drawList->AddText(smallFont, 12.0f, ImVec2(max.x - size.x - 14.0f, min.y + 13.0f),
                          theme::alpha(theme::kTextFaint, 0.8f), tps);
    }

    // Active modules.
    const std::vector<std::string> modules = vp::features::activeModules();
    float y = max.y + 10.0f;
    for (size_t i = 0; i < modules.size(); ++i) {
        const char* label = modules[i].c_str();
        const ImVec2 size = smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, label);
        const ImVec2 itemMin(min.x, y);
        const ImVec2 itemMax(min.x + size.x + 30.0f, y + 22.0f);
        drawList->AddRectFilled(itemMin, itemMax, theme::alpha(theme::kPanel, 0.62f), 11.0f);
        drawList->AddCircleFilled(ImVec2(itemMin.x + 11.0f, itemMin.y + 11.0f), 2.6f,
                                  theme::alpha(accent, 0.85f), 14);
        drawList->AddText(smallFont, 12.0f, ImVec2(itemMin.x + 20.0f, itemMin.y + 4.0f),
                          theme::alpha(theme::kTextDim, 0.95f), label);
        y += 26.0f;
        (void)i;
    }

    // Hint in the bottom-right corner.
    const char* hint = "PG DN  menu";
    const ImVec2 hintSize = smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, hint);
    const ImVec2 hintMax(display.x - 18.0f, display.y - 18.0f);
    const ImVec2 hintMin(hintMax.x - hintSize.x - 26.0f, hintMax.y - 24.0f);
    drawList->AddRectFilled(hintMin, hintMax, theme::alpha(theme::kPanel, 0.55f), 12.0f);
    drawList->AddText(smallFont, 12.0f, ImVec2(hintMin.x + 13.0f, hintMin.y + 5.0f),
                      theme::alpha(theme::kTextFaint, 0.9f), hint);

    g_pulse.snap(pulse);
}

} // namespace vp::client::hud

