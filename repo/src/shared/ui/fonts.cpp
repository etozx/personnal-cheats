#include "shared/ui/fonts.h"

#include "shared/log.h"

namespace vp {
namespace {

// Windows ships several clean geometric/humanist sans faces; use the nicest one
// available instead of the pixel-ish ImGui default.
const char* kRegularCandidates[] = {
    "C:\\Windows\\Fonts\\segoeui.ttf",
    "C:\\Windows\\Fonts\\seguisb.ttf",
    "C:\\Windows\\Fonts\\bahnschrift.ttf",
    "C:\\Windows\\Fonts\\arial.ttf",
};

const char* kSemiboldCandidates[] = {
    "C:\\Windows\\Fonts\\seguisb.ttf",
    "C:\\Windows\\Fonts\\segoeuib.ttf",
    "C:\\Windows\\Fonts\\bahnschrift.ttf",
    "C:\\Windows\\Fonts\\arialbd.ttf",
};

const char* kBoldCandidates[] = {
    "C:\\Windows\\Fonts\\segoeuib.ttf",
    "C:\\Windows\\Fonts\\seguisb.ttf",
    "C:\\Windows\\Fonts\\arialbd.ttf",
};

template <typename T, size_t N>
constexpr size_t countOf(T (&)[N]) {
    return N;
}

ImFont* loadFirst(ImFontAtlas* atlas, const char* const* candidates, size_t count, float size) {
    for (size_t i = 0; i < count; ++i) {
        ImFontConfig config;
        config.OversampleH = 2;
        config.OversampleV = 2;
        config.PixelSnapH = false;
        config.RasterizerDensity = 1.35f;
        if (ImFont* font = atlas->AddFontFromFileTTF(candidates[i], size, &config)) {
            return font;
        }
    }
    return nullptr;
}

} // namespace

bool Fonts::load() {
    ImGuiIO& io = ImGui::GetIO();
    ImFontAtlas* atlas = io.Fonts;

    regular = loadFirst(atlas, kRegularCandidates, countOf(kRegularCandidates), 16.0f);
    medium = loadFirst(atlas, kSemiboldCandidates, countOf(kSemiboldCandidates), 16.0f);
    bold = loadFirst(atlas, kBoldCandidates, countOf(kBoldCandidates), 19.0f);
    smallFont = loadFirst(atlas, kRegularCandidates, countOf(kRegularCandidates), 13.0f);
    display = loadFirst(atlas, kBoldCandidates, countOf(kBoldCandidates), 30.0f);

    if (!regular) {
        regular = atlas->AddFontDefault();
        vp::logf("[ui] no system font found, using ImGui default");
    }
    if (!medium) medium = regular;
    if (!bold) bold = regular;
    if (!smallFont) smallFont = regular;
    if (!display) display = bold;

    atlas->Build();
    io.FontDefault = regular;
    return regular != nullptr;
}

Fonts& fonts() {
    static Fonts instance;
    return instance;
}

} // namespace vp


