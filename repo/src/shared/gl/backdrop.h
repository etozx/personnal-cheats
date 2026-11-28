#pragma once

#include "shared/gl/framebuffer.h"
#include "shared/gl/shader.h"

namespace vp {

// Screen-space frosted glass: copies the back buffer and runs a separable
// gaussian blur at half resolution. The resulting texture is handed to ImGui,
// which draws it clipped behind rounded panels.
class Backdrop {
public:
    bool init();
    void shutdown();

    // Grabs the current back buffer (call with the default framebuffer bound).
    bool capture(int framebufferWidth, int framebufferHeight);
    void process();

    GLuint texture() const { return blurB_.texture(); }
    int width() const { return blurB_.width(); }
    int height() const { return blurB_.height(); }
    bool valid() const { return ready_; }

private:
    Framebuffer source_;
    Framebuffer blurA_;
    Framebuffer blurB_;
    Shader blurShader_;
    GLuint vao_ = 0;
    bool ready_ = false;
    float radius_ = 3.4f;
};

} // namespace vp
