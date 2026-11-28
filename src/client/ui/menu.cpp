#include "client/ui/menu.h"
#include "client/ui/clickgui.h"

#include "client/core/config.h"
#include "client/core/game.h"
#include "client/features/features.h"
#include "shared/ui/fonts.h"
#include "shared/ui/theme.h"
#include "shared/ui/widgets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace vp::client::menu {
namespace {

enum class Tab { Esp, Freecam, Totem, Finder, Hider, Afk, Config };

struct NavEntry {
    const char* label;
    const char* caption;
    Tab tab;
    int glyph;
};

constexpr NavEntry kNav[] = {
    {"Overview", "ESP & boxes", Tab::Esp, 0},
    {"Freecam", "detached camera", Tab::Freecam, 1},
    {"Auto totem", "offhand rescue", Tab::Totem, 2},
    {"Finder", "items & containers", Tab::Finder, 3},
    {"Name hider", "stream safe", Tab::Hider, 4},
    {"AFK farm", "stay awake", Tab::Afk, 5},
    {"Settings", "theme & config", Tab::Config, 6},
};

Tab g_tab = Tab::Esp;
theme::Spring g_open;
theme::Spring g_rail;

constexpr float kRowHeight = 58.0f;
constexpr float kSliderHeight = 52.0f;
constexpr float kCardPadding = 8.0f;

ImU32 accent() { return theme::accentFor(settings().accentIndex); }

void drawGlyph(ImDrawList* drawList, ImVec2 center, int glyph, ImU32 color) {
    switch (glyph) {
    case 0: // rings
        drawList->AddCircle(center, 6.5f, color, 20, 1.6f);
        drawList->AddCircleFilled(center, 2.0f, color, 12);
        break;
    case 1: // arrow up
        drawList->AddTriangleFilled(ImVec2(center.x, center.y - 6.0f), ImVec2(center.x - 5.0f, center.y + 4.0f),
                                    ImVec2(center.x + 5.0f, center.y + 4.0f), color);
        break;
    case 2: // shield
        drawList->AddRectFilled(ImVec2(center.x - 5.0f, center.y - 6.0f), ImVec2(center.x + 5.0f, center.y + 2.0f),
                                color, 3.0f);
        drawList->AddTriangleFilled(ImVec2(center.x - 5.0f, center.y + 1.0f), ImVec2(center.x + 5.0f, center.y + 1.0f),
                                    ImVec2(center.x, center.y + 7.0f), color);
        break;
    case 3: // diamond
        drawList->AddQuadFilled(ImVec2(center.x, center.y - 6.5f), ImVec2(center.x + 6.0f, center.y),
                                ImVec2(center.x, center.y + 6.5f), ImVec2(center.x - 6.0f, center.y), color);
        break;
    case 4: // eye
        drawList->AddEllipse(center, ImVec2(7.0f, 4.2f), color, 0.0f, 20, 1.5f);
        drawList->AddCircleFilled(center, 2.0f, color, 10);
        break;
    case 5: // pulse
        drawList->AddLine(ImVec2(center.x - 7.0f, center.y), ImVec2(center.x - 2.0f, center.y), color, 1.6f);
        drawList->AddLine(ImVec2(center.x - 2.0f, center.y), ImVec2(center.x + 1.0f, center.y - 5.0f), color, 1.6f);
        drawList->AddLine(ImVec2(center.x + 1.0f, center.y - 5.0f), ImVec2(center.x + 3.0f, center.y + 5.0f), color,
                          1.6f);
        drawList->AddLine(ImVec2(center.x + 3.0f, center.y + 5.0f), ImVec2(center.x + 7.0f, center.y), color, 1.6f);
        break;
    default: // sliders
        drawList->AddLine(ImVec2(center.x - 6.0f, center.y - 4.0f), ImVec2(center.x + 6.0f, center.y - 4.0f), color,
                          1.5f);
        drawList->AddLine(ImVec2(center.x - 6.0f, center.y + 4.0f), ImVec2(center.x + 6.0f, center.y + 4.0f), color,
                          1.5f);
        drawList->AddCircleFilled(ImVec2(center.x + 2.0f, center.y - 4.0f), 2.2f, color, 10);
        drawList->AddCircleFilled(ImVec2(center.x - 3.0f, center.y + 4.0f), 2.2f, color, 10);
        break;
    }
}

void drawChip(ImDrawList* drawList, ImVec2 position, const char* text, ImU32 color, bool dot) {
    ImFont* font = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();
    const ImVec2 size = font->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, text);
    const ImVec2 min = position;
    const ImVec2 max(position.x + size.x + (dot ? 30.0f : 20.0f), position.y + 22.0f);
    drawList->AddRectFilled(min, max, theme::alpha(color, 0.12f), 11.0f);
    drawList->AddRect(min, max, theme::alpha(color, 0.28f), 11.0f);
    if (dot) {
        drawList->AddCircleFilled(ImVec2(min.x + 11.0f, min.y + 11.0f), 2.6f, theme::alpha(color, 0.95f), 12);
    }
    drawList->AddText(font, 12.0f, ImVec2(min.x + (dot ? 18.0f : 10.0f), min.y + 4.0f), theme::alpha(theme::kTextDim, 0.95f),
                      text);
}

// Draws a slow drift of cherry petals inside the panel. Purely decorative, so
// it sits under every label and stays low contrast.
void drawPetals(ImDrawList* drawList, ImVec2 min, ImVec2 max, float time) {
    const float width = max.x - min.x;
    const float height = max.y - min.y;
    if (width <= 0.0f || height <= 0.0f) {
        return;
    }
    drawList->PushClipRect(min, max, true);
    for (int i = 0; i < 20; ++i) {
        const float seed = static_cast<float>(i) * 12.9898f;
        const float speed = 9.0f + std::fmod(seed * 3.7f, 16.0f);
        const float phase = std::fmod(seed * 7.1f, 120.0f);
        const float fall = std::fmod(phase + time * speed, height + 80.0f) - 40.0f;
        const float sway = std::sin(time * (0.4f + std::fmod(seed, 1.0f)) + seed) * 30.0f;
        float x = std::fmod(std::fmod(seed * 47.3f, width) + sway + width, width);
        const float size = 2.2f + std::fmod(seed * 1.7f, 3.0f);
        const float rotation = time * (0.3f + std::fmod(seed * 0.3f, 1.0f)) + seed;
        const ImU32 color = theme::alpha(theme::mix(theme::kAccent, theme::kAccentPink, std::fmod(seed, 1.0f)),
                                         0.09f + 0.13f * std::fmod(seed * 0.7f, 1.0f));
        const ImVec2 center(min.x + x, min.y + fall);
        if (center.y < min.y - 10.0f || center.y > max.y + 10.0f) {
            continue;
        }
        drawList->AddEllipseFilled(center, ImVec2(size, size * 0.55f), color, rotation, 10);
    }
    drawList->PopClipRect();
}

// ------------------------------------------------------------------- rows
bool toggleRow(const char* id, const char* title, const char* subtitle, bool* value, float width) {
    ImGui::PushID(id);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const ImVec2 min = position;
    const ImVec2 max(position.x + width, position.y + kRowHeight);

    const bool hovered = ImGui::IsMouseHoveringRect(min, max, false);
    if (hovered) {
        drawList->AddRectFilled(min, max, theme::alpha(IM_COL32_WHITE, 0.035f), 14.0f);
    }

    ImFont* medium = fonts().medium ? fonts().medium : ImGui::GetFont();
    ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();
    drawList->AddText(medium, 15.0f, ImVec2(min.x + 14.0f, min.y + 10.0f), theme::kText, title);
    drawList->AddText(smallFont, 12.0f, ImVec2(min.x + 14.0f, min.y + 31.0f), theme::alpha(theme::kTextFaint, 0.95f),
                      subtitle);

    ImGui::SetCursorScreenPos(ImVec2(max.x - 68.0f, min.y + (kRowHeight - 28.0f) * 0.5f));
    const bool changed = ui::Toggle("##toggle", value, accent());

    ImGui::SetCursorScreenPos(ImVec2(position.x, position.y + kRowHeight));
    ImGui::PopID();
    return changed;
}

void sliderRow(const char* id, const char* title, float* value, float min, float max, const char* format,
               float width) {
    ImGui::PushID(id);
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x + 10.0f, ImGui::GetCursorScreenPos().y));
    ImGui::PushItemWidth(width - 24.0f);
    ui::SliderFloat("##slider", title, value, min, max, format);
    ImGui::PopItemWidth();
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x - 10.0f, ImGui::GetCursorScreenPos().y));
    ImGui::PopID();
}

void intSliderRow(const char* id, const char* title, int* value, int min, int max, const char* format, float width) {
    ImGui::PushID(id);
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x + 10.0f, ImGui::GetCursorScreenPos().y));
    ImGui::PushItemWidth(width - 24.0f);
    ui::SliderInt("##slider", title, value, min, max, format);
    ImGui::PopItemWidth();
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x - 10.0f, ImGui::GetCursorScreenPos().y));
    ImGui::PopID();
}

void keyRow(const char* title, const char* key, float width) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    ImFont* medium = fonts().medium ? fonts().medium : ImGui::GetFont();
    ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();
    drawList->AddText(medium, 14.0f, ImVec2(position.x + 14.0f, position.y + 16.0f), theme::alpha(theme::kTextDim, 0.95f),
                      title);
    const ImVec2 keySize = smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, key);
    const ImVec2 keyMin(position.x + width - keySize.x - 32.0f, position.y + 13.0f);
    const ImVec2 keyMax(position.x + width - 14.0f, position.y + 35.0f);
    drawList->AddRectFilled(keyMin, keyMax, theme::alpha(accent(), 0.16f), 8.0f);
    drawList->AddRect(keyMin, keyMax, theme::alpha(accent(), 0.32f), 8.0f);
    drawList->AddText(smallFont, 12.0f, ImVec2(keyMin.x + 9.0f, keyMin.y + 4.0f), theme::kText, key);
    ImGui::SetCursorScreenPos(ImVec2(position.x, position.y + 48.0f));
}

void infoRow(const char* title, const char* value, float width, ImU32 color) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    ImFont* medium = fonts().medium ? fonts().medium : ImGui::GetFont();
    drawList->AddText(medium, 13.0f, ImVec2(position.x + 14.0f, position.y + 6.0f),
                      theme::alpha(theme::kTextFaint, 0.95f), title);
    const ImVec2 size = medium->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, value);
    drawList->AddText(medium, 13.0f, ImVec2(position.x + width - size.x - 14.0f, position.y + 6.0f), color, value);
    ImGui::SetCursorScreenPos(ImVec2(position.x, position.y + 26.0f));
}

// ------------------------------------------------------------------ cards
struct Card {
    ImVec2 origin{};
    float width = 0.0f;
    float height = 0.0f;
};

Card beginCard(float width, float height) {
    Card card;
    card.origin = ImGui::GetCursorScreenPos();
    card.width = width;
    card.height = height;

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = card.origin;
    const ImVec2 max(card.origin.x + width, card.origin.y + height);
    theme::drawShadow(drawList, min, max, 18.0f, theme::alpha(IM_COL32_BLACK, 0.35f), 12.0f, 6);
    theme::drawGlass(drawList, min, max, 18.0f, theme::alpha(theme::kPanelSoft, 0.55f),
                     theme::alpha(theme::kPanel, 0.72f), 0.5f);

    ImGui::SetCursorScreenPos(ImVec2(min.x, min.y + kCardPadding));
    return card;
}

void endCard(const Card& card) {
    ImGui::SetCursorScreenPos(ImVec2(card.origin.x, card.origin.y + card.height + 14.0f));
}

void sectionTitle(const char* title, const char* caption) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    ImFont* bold = fonts().bold ? fonts().bold : ImGui::GetFont();
    ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();

    drawList->AddText(bold, 19.0f, ImVec2(position.x, position.y), theme::kText, title);
    drawList->AddText(smallFont, 12.0f, ImVec2(position.x, position.y + 25.0f), theme::alpha(theme::kTextFaint, 0.95f),
                      caption);
    drawList->AddRectFilled(ImVec2(position.x, position.y + 42.0f), ImVec2(position.x + 46.0f, position.y + 45.0f),
                            theme::alpha(accent(), 0.8f), 2.0f);
    ImGui::SetCursorScreenPos(ImVec2(position.x, position.y + 58.0f));
}

// ------------------------------------------------------------------ tabs
void drawEspTab(float width) {
    Settings& s = settings();
    sectionTitle("Overview", "what you see and how far you see it");

    {
        const float height = kCardPadding * 2 + kRowHeight + kSliderHeight * 2;
        Card card = beginCard(width, height);
        toggleRow("esp", "ESP", "Player boxes, health, names and tracers", &s.espEnabled, width);
        sliderRow("dist", "Max distance", &s.espMaxDistance, 16.0f, 512.0f, "%.0f m", width);
        sliderRow("boxw", "Box width", &s.espBoxWidth, 0.5f, 2.0f, "%.2fx", width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + kRowHeight * 6;
        Card card = beginCard(width, height);
        toggleRow("players", "Players", "Draw other players", &s.espPlayers, width);
        toggleRow("boxes", "Boxes", "Rounded frames with corner accents", &s.espBoxes, width);
        toggleRow("tracers", "Tracers", "Lines from the screen edge to each player", &s.espTracers, width);
        toggleRow("health", "Health bars", "Vertical bar beside the box", &s.espHealth, width);
        toggleRow("names", "Names", "Name and distance pill above the box", &s.espNames, width);
        toggleRow("walls", "See through blocks", "Off uses the game's depth buffer to hide occluded boxes",
                  &s.espThroughWalls, width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + kRowHeight;
        Card card = beginCard(width, height);
        toggleRow("items", "Dropped items", "Mark item entities in the world", &s.espItems, width);
        endCard(card);
    }
}

void drawFreecamTab(float width) {
    Settings& s = settings();
    const features::Status status = features::status();
    sectionTitle("Freecam", "detach the camera and fly through your build");

    {
        const float height = kCardPadding * 2 + kRowHeight + kSliderHeight;
        Card card = beginCard(width, height);
        toggleRow("freecam", "Freecam", status.cameraOverride ? "Camera override is available"
                                                             : "Camera override unavailable - try restarting",
                  &s.freecamEnabled, width);
        sliderRow("speed", "Flight speed", &s.freecamSpeed, 0.2f, 5.0f, "%.2fx", width);
        toggleRow("clamp", "Stay near body", "Keep the camera within 64 blocks of you", &s.freecamClamp, width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + 48.0f * 5;
        Card card = beginCard(width, height);
        keyRow("Forward / back", "W  S", width);
        keyRow("Strafe", "A  D", width);
        keyRow("Up / down", "SPACE  SHIFT", width);
        keyRow("Rotate", "ARROWS", width);
        keyRow("Characters keep moving", "vanilla input", width);
        endCard(card);
    }
}

void drawTotemTab(float width) {
    Settings& s = settings();
    const features::Status status = features::status();
    sectionTitle("Auto totem", "keep a totem in your offhand without stutter");

    {
        const float height = kCardPadding * 2 + kRowHeight + kSliderHeight + kSliderHeight;
        Card card = beginCard(width, height);
        toggleRow("totem", "Auto totem", "Swap a totem into the offhand at tick start", &s.autoTotemEnabled, width);
        intSliderRow("delay", "Swap cooldown", &s.autoTotemDelay, 1, 20, "%d ticks", width);
        sliderRow("health", "Only below health", &s.autoTotemHealth, 1.0f, 20.0f, "%.0f hp", width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + 26.0f * 2;
        Card card = beginCard(width, height);
        infoRow("State", status.totemState.empty() ? "idle" : status.totemState.c_str(), width, theme::kAccentAlt);
        infoRow("Timer", "actions run at the start of a game tick", width, theme::alpha(theme::kTextDim, 0.95f));
        endCard(card);
    }
}

// One finder result: source dot, item, source tag, coordinates, distance.
void finderRow(const features::FinderEntry& entry, float width) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    ImFont* medium = fonts().medium ? fonts().medium : ImGui::GetFont();
    ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();

    const ImU32 color = features::findSourceColor(entry.source);
    drawList->AddCircleFilled(ImVec2(position.x + 18.0f, position.y + 13.0f), 3.2f, color, 14);

    char item[160];
    if (entry.count > 1) {
        snprintf(item, sizeof(item), "%dx %s", entry.count, entry.name.c_str());
    } else {
        snprintf(item, sizeof(item), "%s", entry.name.c_str());
    }
    drawList->AddText(medium, 13.0f, ImVec2(position.x + 30.0f, position.y + 6.0f), theme::kText, item);

    char where[64];
    if (entry.ageSeconds > 0) {
        snprintf(where, sizeof(where), "%s Â· seen %ds ago", features::findSourceLabel(entry.source), entry.ageSeconds);
    } else {
        snprintf(where, sizeof(where), "%s", features::findSourceLabel(entry.source));
    }
    drawList->AddText(smallFont, 12.0f, ImVec2(position.x + width * 0.46f, position.y + 7.0f), theme::alpha(color, 0.95f),
                      where);

    char right[64];
    snprintf(right, sizeof(right), "%d %d %d   %.0fm", static_cast<int>(std::floor(entry.x)),
             static_cast<int>(std::floor(entry.y)), static_cast<int>(std::floor(entry.z)), entry.distance);
    const ImVec2 size = smallFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, right);
    drawList->AddText(smallFont, 12.0f, ImVec2(position.x + width - size.x - 14.0f, position.y + 7.0f),
                      theme::alpha(theme::kTextDim, 0.95f), right);
    ImGui::SetCursorScreenPos(ImVec2(position.x, position.y + 26.0f));
}

void drawFinderTab(float width) {
    Settings& s = settings();
    sectionTitle("Finder", "find items you lost or are looking for");

    {
        const float height = kCardPadding * 2 + kRowHeight + kSliderHeight;
        Card card = beginCard(width, height);
        toggleRow("finder", "Item finder", "Scan for items that match the filter list", &s.finderEnabled, width);
        sliderRow("range", "Scan radius", &s.finderMaxDistance, 16.0f, 256.0f, "%.0f m", width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + kRowHeight * 4;
        Card card = beginCard(width, height);
        toggleRow("dropped", "Dropped items", "Item entities lying in the world", &s.finderDropped, width);
        toggleRow("containers", "Containers",
                  "Single player: every loaded container. Servers: containers you have opened",
                  &s.finderContainers, width);
        toggleRow("frames", "Item frames", "Items shown in item frames and glow frames", &s.finderFrames, width);
        toggleRow("stands", "Armor stands", "Armor and held items on armor stands", &s.finderStands, width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + kRowHeight * 4;
        Card card = beginCard(width, height);
        toggleRow("boxes", "Boxes", "Outline each match in the world", &s.finderBoxes, width);
        toggleRow("beams", "Light beams", "Vertical beam above each match", &s.finderBeams, width);
        toggleRow("tracers", "Tracers", "Line from the bottom of the screen to each match", &s.finderTracers, width);
        toggleRow("panel", "List panel", "Nearest matches in the top-right corner while playing", &s.finderPanel, width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + 84.0f;
        Card card = beginCard(width, height);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 position = ImGui::GetCursorScreenPos();
        ImFont* medium = fonts().medium ? fonts().medium : ImGui::GetFont();
        ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();
        drawList->AddText(medium, 15.0f, ImVec2(position.x + 14.0f, position.y + 6.0f), theme::kText, "Filter");
        drawList->AddText(smallFont, 12.0f, ImVec2(position.x + 70.0f, position.y + 9.0f),
                          theme::alpha(theme::kTextFaint, 0.95f),
                          "comma separated, matches item id or name - empty finds everything");

        ImGui::SetCursorScreenPos(ImVec2(position.x + 14.0f, position.y + 32.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.0f, 9.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(theme::alpha(IM_COL32_BLACK, 0.35f)));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImGui::ColorConvertU32ToFloat4(theme::alpha(IM_COL32_BLACK, 0.45f)));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImGui::ColorConvertU32ToFloat4(theme::alpha(IM_COL32_BLACK, 0.55f)));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::kText));
        ImGui::PushItemWidth(width - 28.0f);
        ImGui::InputTextWithHint("##finderFilter", "diamond, netherite, elytra, shulker_box", s.finderFilter,
                                 sizeof(s.finderFilter));
        ImGui::PopItemWidth();
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(2);
        ImGui::SetCursorScreenPos(ImVec2(position.x, position.y + 84.0f));
        endCard(card);
    }

    const std::vector<features::FinderEntry> found = features::finderEntries();
    const size_t rows = std::min<size_t>(found.size(), 40);
    const float height = kCardPadding * 2 + 26.0f * static_cast<float>(rows == 0 ? 1 : rows + (found.size() > rows ? 1 : 0));
    Card card = beginCard(width, height);
    if (found.empty()) {
        infoRow("Nothing in range", "drop or frame a matching item to test", width,
                theme::alpha(theme::kTextFaint, 0.9f));
    } else {
        for (size_t i = 0; i < rows; ++i) {
            finderRow(found[i], width);
        }
        if (found.size() > rows) {
            char more[48];
            snprintf(more, sizeof(more), "%d further away", static_cast<int>(found.size() - rows));
            infoRow("More", more, width, theme::alpha(theme::kTextFaint, 0.9f));
        }
    }
    endCard(card);
}

void drawHiderTab(float width) {
    Settings& s = settings();
    sectionTitle("Name hider", "stop stream snipers reading the tab list");

    {
        const float height = kCardPadding * 2 + kRowHeight * 2;
        Card card = beginCard(width, height);
        toggleRow("hider", "Hide usernames", "Covers every player nametag with a frosted censor pill",
                  &s.nameHiderEnabled, width);
        toggleRow("own", "Hide my name too", "Censor your own nametag as well", &s.nameHiderOwnName, width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + 26.0f;
        Card card = beginCard(width, height);
        infoRow("Also applies to", "ESP name labels", width, theme::kAccentPink);
        endCard(card);
    }
}

void drawAfkTab(float width) {
    Settings& s = settings();
    sectionTitle("AFK farm", "stay active on servers where afking is allowed");

    {
        const float height = kCardPadding * 2 + kRowHeight + kSliderHeight;
        Card card = beginCard(width, height);
        toggleRow("afk", "AFK farm", "Swing, micro-rotate and keep the session alive", &s.afkEnabled, width);
        intSliderRow("swing", "Swing interval", &s.afkSwingInterval, 5, 200, "%d ticks", width);
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + kRowHeight * 3;
        Card card = beginCard(width, height);
        toggleRow("jitter", "Look jitter", "Tiny view changes so the client is never perfectly idle",
                  &s.afkJitter, width);
        toggleRow("jump", "Hop", "Jump every couple of seconds", &s.afkJump, width);
        toggleRow("forward", "Hold forward", "Walk continuously through vanilla key state", &s.afkForward, width);
        endCard(card);
    }
}

void drawConfigTab(float width) {
    Settings& s = settings();
    const features::Status status = features::status();
    sectionTitle("Interface", "cherry accent colour, keybinds and runtime state");

    {
        const float height = kCardPadding * 2 + 44.0f;
        Card card = beginCard(width, height);
        ImGui::SetCursorScreenPos(ImVec2(card.origin.x + 14.0f, card.origin.y + 14.0f));
        const char* names[] = {"cherry", "petal", "oxblood", "blossom"};
        for (int i = 0; i < 4; ++i) {
            ImGui::PushID(i);
            ImGui::SetCursorScreenPos(ImVec2(card.origin.x + 14.0f + i * 108.0f, card.origin.y + 14.0f));
            if (ui::Chip(names[i], s.accentIndex == i, theme::accentFor(i))) {
                s.accentIndex = i;
                saveConfig();
            }
            ImGui::PopID();
        }
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + 26.0f * 4;
        Card card = beginCard(width, height);
        infoRow("Tick hook", status.tickHook ? "active (tick start)" : "fallback (render thread)", width,
                status.tickHook ? theme::kSuccess : theme::kAccentAmber);
        infoRow("Camera override", status.cameraOverride ? "available" : "unavailable", width,
                status.cameraOverride ? theme::kSuccess : theme::kDanger);
        infoRow("Depth occlusion", status.depthSampler ? "sampling" : "off", width,
                status.depthSampler ? theme::kAccentAlt : theme::alpha(theme::kTextFaint, 0.95f));
        infoRow("World", (std::to_string(status.players) + " players Â· " + std::to_string(status.items) + " items").c_str(),
                width, theme::alpha(theme::kTextDim, 0.95f));
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + 44.0f;
        Card card = beginCard(width, height);
        ImGui::SetCursorScreenPos(ImVec2(card.origin.x + 14.0f, card.origin.y + 14.0f));
        if (ui::GhostButton("##save", "save config", ImVec2(140.0f, 34.0f))) {
            saveConfig();
        }
        ImGui::SetCursorScreenPos(ImVec2(card.origin.x + 166.0f, card.origin.y + 14.0f));
        if (ui::GhostButton("##reload", "reload", ImVec2(100.0f, 34.0f))) {
            loadConfig();
        }
        ImGui::SetCursorScreenPos(ImVec2(card.origin.x + 282.0f, card.origin.y + 14.0f));
        if (ui::GhostButton("##unload", "unload", ImVec2(100.0f, 34.0f))) {
            // Unloading is handled by the DELETE keybind; surface it here for clarity.
        }
        endCard(card);
    }

    {
        const float height = kCardPadding * 2 + kRowHeight;
        Card card = beginCard(width, height);
        toggleRow("classic", "Classic menu", "Off switches back to the category-column click GUI", &s.classicMenu,
                  width);
        endCard(card);
    }
}

void drawRail(ImVec2 origin, float width, float height) {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ImFont* medium = fonts().medium ? fonts().medium : ImGui::GetFont();
    ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();

    float y = origin.y;
    for (const NavEntry& entry : kNav) {
        const bool selected = entry.tab == g_tab;
        const ImVec2 min(origin.x, y);
        const ImVec2 max(origin.x + width, y + 52.0f);
        ImGui::PushID(entry.label);
        ImGui::SetCursorScreenPos(min);
        ImGui::InvisibleButton("##nav", ImVec2(width, 52.0f));
        const bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) {
            g_tab = entry.tab;
            ui::resetPanelAnimation(ImGui::GetID("##contentPanel"));
        }
        ImGui::PopID();

        if (selected) {
            theme::drawShadow(drawList, min, max, 14.0f, theme::alpha(accent(), 0.35f), 8.0f, 5);
            vp::theme::gradientRect(drawList, min, max, theme::alpha(accent(), 0.24f), theme::alpha(accent(), 0.20f), 14.0f);
            drawList->AddRectFilled(ImVec2(min.x, min.y + 12.0f), ImVec2(min.x + 3.0f, max.y - 12.0f),
                                    theme::alpha(accent(), 0.95f), 2.0f);
        } else if (hovered) {
            drawList->AddRectFilled(min, max, theme::alpha(IM_COL32_WHITE, 0.035f), 14.0f);
        }

        const ImU32 iconColor = selected ? theme::kText : theme::alpha(theme::kTextDim, hovered ? 0.95f : 0.7f);
        drawGlyph(drawList, ImVec2(min.x + 26.0f, min.y + 26.0f), entry.glyph, iconColor);
        drawList->AddText(medium, 14.0f, ImVec2(min.x + 46.0f, min.y + 12.0f),
                          selected ? theme::kText : theme::alpha(theme::kTextDim, 0.9f), entry.label);
        drawList->AddText(smallFont, 11.0f, ImVec2(min.x + 46.0f, min.y + 30.0f),
                          theme::alpha(theme::kTextFaint, selected ? 0.9f : 0.6f), entry.caption);

        y += 56.0f;
    }

    // Footer inside the rail.
    const ImVec2 footer(origin.x, origin.y + height - 64.0f);
    drawList->AddRectFilled(ImVec2(footer.x, footer.y), ImVec2(footer.x + width, footer.y + 1.0f),
                            theme::alpha(theme::kPanelLine, 0.9f));
    drawList->AddText(smallFont, 11.0f, ImVec2(footer.x, footer.y + 12.0f), theme::alpha(theme::kTextFaint, 0.8f),
                      "PAGE DOWN  toggle menu");
    drawList->AddText(smallFont, 11.0f, ImVec2(footer.x, footer.y + 30.0f), theme::alpha(theme::kTextFaint, 0.8f),
                      "DELETE  unload client");
}

} // namespace

bool draw(unsigned int backdropTexture, ImVec2 display) {
    if (!settings().classicMenu) {
        clickgui::draw(display);
        return false;  // closed with Page Down
    }
    Settings& s = settings();
    bool closeRequested = false;
    const float dt = ImGui::GetIO().DeltaTime;

    const float width = std::min(1040.0f, display.x * 0.94f);
    const float height = std::min(660.0f, display.y * 0.92f);
    const ImVec2 position((display.x - width) * 0.5f, (display.y - height) * 0.5f);

    g_open.target = 1.0f;
    g_open.step(dt, 130.0f, 20.0f);
    const float open = std::clamp(g_open.value, 0.0f, 1.0f);

    ImGui::SetNextWindowPos(position);
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, open);
    ImGui::Begin("##vesper-menu", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = position;
    const ImVec2 max(position.x + width, position.y + height);

    // Blurred (desaturated) world behind the menu, then a graphite scrim.
    if (backdropTexture != 0) {
        theme::drawScreenImage(drawList, backdropTexture, min, max, 26.0f, IM_COL32(255, 255, 255, 255));
    }
    vp::theme::gradientRect(drawList, min, max, theme::alpha(IM_COL32(10, 10, 11, 226), 0.93f),
                            theme::alpha(IM_COL32(13, 12, 13, 236), 0.95f), 26.0f);
    drawPetals(drawList, min, max, static_cast<float>(ImGui::GetTime()));

    theme::drawShadow(drawList, min, max, 26.0f, theme::alpha(IM_COL32_BLACK, 0.65f), 30.0f, 12);
    theme::drawGradientBorder(drawList, min, max, 26.0f, theme::alpha(accent(), 0.55f),
                              theme::alpha(theme::kAccentAlt, 0.35f), 1.0f);
    drawList->AddRect(min, max, theme::alpha(IM_COL32_WHITE, 0.05f), 26.0f);

    // Header.
    const float headerHeight = 76.0f;
    ImFont* bold = fonts().bold ? fonts().bold : ImGui::GetFont();
    ImFont* smallFont = fonts().smallFont ? fonts().smallFont : ImGui::GetFont();

    const ImVec2 logoMin(min.x + 26.0f, min.y + 20.0f);
    const ImVec2 logoMax(logoMin.x + 36.0f, logoMin.y + 36.0f);
    vp::theme::gradientRect(drawList, logoMin, logoMax, theme::alpha(accent(), 0.95f), theme::alpha(accent(), 0.95f), 12.0f);
    drawList->AddText(bold, 18.0f, ImVec2(logoMin.x + 11.0f, logoMin.y + 8.0f), IM_COL32(255, 255, 255, 255), "V");

    theme::drawGradientText(drawList, bold, 21.0f, ImVec2(logoMin.x + 50.0f, logoMin.y + 2.0f), "VESPER",
                            theme::kText, theme::alpha(theme::kAccentAlt, 0.9f));
    drawList->AddText(smallFont, 11.0f, ImVec2(logoMin.x + 50.0f, logoMin.y + 24.0f),
                      theme::alpha(theme::kTextFaint, 0.95f), "1.21.11 Â· fabric Â· external overlay");

    const features::Status status = features::status();
    float chipX = min.x + 300.0f;
    drawChip(drawList, ImVec2(chipX, min.y + 26.0f), status.tickHook ? "tick hook" : "render fallback",
             status.tickHook ? theme::kSuccess : theme::kAccentAmber, true);
    chipX += 116.0f;
    drawChip(drawList, ImVec2(chipX, min.y + 26.0f), status.cameraOverride ? "freecam ready" : "freecam off",
             status.cameraOverride ? theme::kAccentAlt : theme::kTextFaint, true);
    chipX += 130.0f;
    drawChip(drawList, ImVec2(chipX, min.y + 26.0f), status.depthSampler ? "depth" : "depth off",
             status.depthSampler ? theme::kAccent : theme::kTextFaint, true);

    ImGui::SetCursorScreenPos(ImVec2(max.x - 56.0f, min.y + 22.0f));
    if (ui::GhostButton("##close", "x", ImVec2(32.0f, 32.0f))) {
        closeRequested = true;
    }

    drawList->AddRectFilled(ImVec2(min.x + 24.0f, min.y + headerHeight), ImVec2(max.x - 24.0f, min.y + headerHeight + 1.0f),
                            theme::alpha(IM_COL32_WHITE, 0.06f));

    // Rail.
    const float railWidth = 224.0f;
    const ImVec2 railOrigin(min.x + 18.0f, min.y + headerHeight + 16.0f);
    drawRail(railOrigin, railWidth, height - headerHeight - 24.0f);

    // Content.
    const float contentX = min.x + railWidth + 42.0f;
    const float contentWidth = max.x - contentX - 26.0f;
    const float contentY = min.y + headerHeight + 16.0f;
    const float contentHeight = height - headerHeight - 32.0f;

    ImGui::SetCursorScreenPos(ImVec2(contentX - 10.0f, contentY));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 4.0f));
    ImGui::BeginChild("##contentPanel", ImVec2(contentWidth + 20.0f, contentHeight),
                      ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    const float panel = ui::panelAnimation(ImGui::GetID("##contentPanel"));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, open * panel);

    ImGui::SetCursorScreenPos(ImVec2(contentX, contentY + (1.0f - theme::easeOutCubic(panel)) * 14.0f));

    switch (g_tab) {
    case Tab::Esp: drawEspTab(contentWidth); break;
    case Tab::Freecam: drawFreecamTab(contentWidth); break;
    case Tab::Totem: drawTotemTab(contentWidth); break;
    case Tab::Finder: drawFinderTab(contentWidth); break;
    case Tab::Hider: drawHiderTab(contentWidth); break;
    case Tab::Afk: drawAfkTab(contentWidth); break;
    case Tab::Config: drawConfigTab(contentWidth); break;
    }

    ImGui::Dummy(ImVec2(1.0f, 24.0f));
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // Footer accent line.
    drawList->AddRectFilledMultiColor(ImVec2(min.x + 24.0f, max.y - 2.0f), ImVec2(max.x - 24.0f, max.y),
                                      theme::alpha(accent(), 0.0f), theme::alpha(accent(), 0.55f),
                                      theme::alpha(theme::kAccentAlt, 0.55f), theme::alpha(theme::kAccentAlt, 0.0f));

    ImGui::End();
    ImGui::PopStyleVar(2);
    return closeRequested;
}

} // namespace vp::client::menu

