#include "shared/gl/depth.h"

namespace vp {
namespace {

const char* kDepthFragment = R"GLSL(
#version 150
out vec4 fragColor;

uniform sampler2D uDepth;
uniform vec2 uTargetResolution;

void main() {
    vec2 uv = gl_FragCoord.xy / uTargetResolution;
    float depth = texture(uDepth, uv).r;
    fragColor = vec4(depth, depth, depth, 1.0);
}
)GLSL";

constexpr int kSampleWidth = 160;
constexpr int kSampleHeight = 90;

int clampInt(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}

} // namespace

bool DepthSampler::init() {
    if (ready_) {
        return true;
    }
    if (!gl::available()) {
        return false;
    }
    if (!shader_.build(kFullscreenVertexShader, kDepthFragment, "depth-downsample")) {
        return false;
    }
    if (!target_.resize(kSampleWidth, kSampleHeight, false)) {
        return false;
    }
    gl::GenVertexArrays(1, &vao_);
    width_ = kSampleWidth;
    height_ = kSampleHeight;
    pixels_.assign(static_cast<size_t>(width_) * height_ * 4, 0.0f);
    ready_ = true;
    return true;
}

void DepthSampler::shutdown() {
    shader_.destroy();
    target_.destroy();
    if (vao_ && gl::DeleteVertexArrays) {
        gl::DeleteVertexArrays(1, &vao_);
    }
    vao_ = 0;
    pixels_.clear();
    ready_ = false;
    valid_ = false;
}

void DepthSampler::capture(GLuint depthTexture, int framebufferWidth, int framebufferHeight) {
    valid_ = false;
    if (!ready_ || depthTexture == 0 || framebufferWidth <= 0 || framebufferHeight <= 0) {
        return;
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    gl::BindVertexArray(vao_);
    shader_.use();
    shader_.set("uDepth", 0);
    shader_.set("uTargetResolution", static_cast<float>(width_), static_cast<float>(height_));
    gl::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, depthTexture);

    target_.bind();
    gl::drawFullscreenTriangle();

    gl::BindFramebuffer(GL_FRAMEBUFFER, target_.fbo());
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width_, height_, GL_RGBA, GL_FLOAT, pixels_.data());
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);

    float minimum = 1.0f;
    float maximum = 0.0f;
    for (size_t i = 0; i < pixels_.size(); i += 4) {
        const float value = pixels_[i];
        if (value < minimum) minimum = value;
        if (value > maximum) maximum = value;
    }
    // A flat buffer means the readback failed; don't hide anything in that case.
    valid_ = maximum > 0.0f && (maximum - minimum) > 0.0001f;
}

bool DepthSampler::occluded(float screenX, float screenY, float screenWidth, float screenHeight,
                            float ndcDepth) const {
    if (!valid_ || screenWidth <= 0.0f || screenHeight <= 0.0f) {
        return false;
    }
    const int x = clampInt(static_cast<int>(screenX / screenWidth * static_cast<float>(width_)), 0, width_ - 1);
    const int y = clampInt(static_cast<int>((1.0f - screenY / screenHeight) * static_cast<float>(height_)), 0,
                           height_ - 1);
    const float sceneDepth = pixels_[(static_cast<size_t>(y) * width_ + x) * 4];
    const float sampleDepth = ndcDepth * 0.5f + 0.5f;
    return sceneDepth < sampleDepth - 0.0018f;
}

} // namespace vp
