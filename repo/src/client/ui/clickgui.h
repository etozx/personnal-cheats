#pragma once

#include "imgui.h"

namespace vp::client::clickgui {

// Category columns with module rows: left click toggles, right click opens the
// module's settings, headers collapse on click and drag the column.
void draw(ImVec2 display);

} // namespace vp::client::clickgui

