#pragma once

#include "shared/gl/framebuffer.h"
#include "shared/gl/shader.h"

#include <vector>

namespace vp {

// Downsamples Minecraft's depth attachment into a small buffer on the GPU and
// reads it back once per frame, so ESP can honour "see through blocks: off"
// without touching the game's render pipeline.
class DepthSampler {
public:
    bool init();
    void shutdown();

    // `depthTexture` is Minecraft's depth attachment (Framebuffer.depthAttachment).
    void capture(GLuint depthTexture, int framebufferWidth, int framebufferHeight);

    // True when geometry sits in front of the sample point (occluded).
    bool occluded(float screenX, float screenY, float screenWidth, float screenHeight, float ndcDepth) const;

    bool valid() const { return valid_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    Framebuffer target_;
    Shader shader_;
    GLuint vao_ = 0;
    std::vector<float> pixels_;
    int width_ = 0;
    int height_ = 0;
    bool ready_ = false;
    bool valid_ = false;
};

} // namespace vp
