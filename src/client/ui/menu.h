#pragma once

#include "imgui.h"

namespace vp::client::menu {

// `backdropTexture` is the blurred screen capture (0 when unavailable).
// Returns true when the user closed the menu.
bool draw(unsigned int backdropTexture, ImVec2 display);

} // namespace vp::client::menu

