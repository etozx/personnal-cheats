#include "shared/gl/framebuffer.h"

namespace vp {

Framebuffer::~Framebuffer() { destroy(); }

bool Framebuffer::resize(int width, int height, bool linear) {
    if (width <= 0 || height <= 0) {
        return false;
    }
    if (fbo_ && width == width_ && height == height_) {
        return true;
    }
    destroy();
    if (!gl::available()) {
        return false;
    }

    width_ = width;
    height_ = height;
    texture_ = gl::createTexture(width, height, linear);
    gl::GenFramebuffers(1, &fbo_);
    gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);

    const bool complete = gl::CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!complete) {
        destroy();
        return false;
    }
    return true;
}

void Framebuffer::destroy() {
    if (fbo_ && gl::DeleteFramebuffers) {
        gl::DeleteFramebuffers(1, &fbo_);
    }
    if (texture_) {
        glDeleteTextures(1, &texture_);
    }
    fbo_ = 0;
    texture_ = 0;
    width_ = 0;
    height_ = 0;
}

void Framebuffer::bind() const {
    gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glViewport(0, 0, width_, height_);
}

void Framebuffer::unbind() { gl::BindFramebuffer(GL_FRAMEBUFFER, 0); }

void Framebuffer::clear(float r, float g, float b, float a) const {
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT);
}

} // namespace vp
