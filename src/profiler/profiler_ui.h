#pragma once

namespace vp::profiler::ui {

// Draws the standalone profiler window. `open` is cleared by the window close
// button. Call inside an active ImGui frame.
void drawPanel(bool* open);

} // namespace vp::profiler::ui
