#pragma once

#include "imgui.h"

namespace vp {

struct Fonts {
    ImFont* regular = nullptr;
    ImFont* medium = nullptr;
    ImFont* bold = nullptr;
    ImFont* smallFont = nullptr;
    ImFont* display = nullptr;

    bool load();
};

Fonts& fonts();

} // namespace vp



