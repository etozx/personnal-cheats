#pragma once

#include "shared/gl/framebuffer.h"
#include "shared/gl/shader.h"

namespace vp {

// Animated fbm gradient rendered offscreen. Used as the injector background and
// as the soft glow used inside the in-game menu.
class Aurora {
public:
    bool init();
    void shutdown();

    void render(float timeSeconds, int width, int height, float red, float green, float blue, float intensity);

    GLuint texture() const { return fbo_.texture(); }
    int width() const { return fbo_.width(); }
    int height() const { return fbo_.height(); }
    bool valid() const { return fbo_.valid(); }

private:
    Framebuffer fbo_;
    Shader shader_;
    GLuint vao_ = 0;
    bool ready_ = false;
};

} // namespace vp
