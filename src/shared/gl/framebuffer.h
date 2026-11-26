#pragma once

#include "shared/gl/gl.h"

namespace vp {

// Simple offscreen color target used for the blur chain and shader backgrounds.
class Framebuffer {
public:
    Framebuffer() = default;
    ~Framebuffer();

    Framebuffer(const Framebuffer&) = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;

    bool resize(int width, int height, bool linear = true);
    void destroy();

    void bind() const;
    static void unbind();
    void clear(float r, float g, float b, float a) const;

    GLuint texture() const { return texture_; }
    GLuint fbo() const { return fbo_; }
    int width() const { return width_; }
    int height() const { return height_; }
    bool valid() const { return fbo_ != 0 && texture_ != 0; }

private:
    GLuint fbo_ = 0;
    GLuint texture_ = 0;
    int width_ = 0;
    int height_ = 0;
};

} // namespace vp
