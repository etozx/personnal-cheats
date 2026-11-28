#include "shared/gl/backdrop.h"

#include "shared/log.h"

namespace vp {
namespace {

const char* kBlurFragment = R"GLSL(
#version 150
out vec4 fragColor;

uniform sampler2D uTexture;
uniform vec2 uTargetResolution;
uniform vec2 uDirection;
uniform float uRadius;
uniform float uSaturation;

void main() {
    vec2 uv = gl_FragCoord.xy / uTargetResolution;
    vec2 texel = uDirection * uRadius / uTargetResolution;

    vec4 sum = texture(uTexture, uv) * 0.2270270270;
    sum += (texture(uTexture, uv + texel * 1.3846153846) + texture(uTexture, uv - texel * 1.3846153846)) * 0.3162162162;
    sum += (texture(uTexture, uv + texel * 3.2307692308) + texture(uTexture, uv - texel * 3.2307692308)) * 0.0702702703;

    // The menu sits on a graphite world: the game behind is drained of colour so
    // the cherry accents are the only saturated thing on screen.
    float luma = dot(sum.rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 graded = mix(vec3(luma), sum.rgb, uSaturation);
    graded = mix(graded, vec3(0.055, 0.05, 0.055), 0.18);

    fragColor = vec4(graded, 1.0);
}
)GLSL";

} // namespace

bool Backdrop::init() {
    if (ready_) {
        return true;
    }
    if (!gl::available()) {
        return false;
    }
    if (!blurShader_.build(kFullscreenVertexShader, kBlurFragment, "backdrop-blur")) {
        return false;
    }
    gl::GenVertexArrays(1, &vao_);
    ready_ = true;
    return true;
}

void Backdrop::shutdown() {
    source_.destroy();
    blurA_.destroy();
    blurB_.destroy();
    blurShader_.destroy();
    if (vao_ && gl::DeleteVertexArrays) {
        gl::DeleteVertexArrays(1, &vao_);
    }
    vao_ = 0;
    ready_ = false;
}

bool Backdrop::capture(int framebufferWidth, int framebufferHeight) {
    if (!ready_ || framebufferWidth <= 0 || framebufferHeight <= 0) {
        return false;
    }
    if (!source_.resize(framebufferWidth, framebufferHeight, true) ||
        !blurA_.resize(framebufferWidth / 2, framebufferHeight / 2, true) ||
        !blurB_.resize(framebufferWidth / 2, framebufferHeight / 2, true)) {
        return false;
    }

    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glBindTexture(GL_TEXTURE_2D, source_.texture());
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, framebufferWidth, framebufferHeight);

    // Keep the captured frame out of filtering artifacts at the edges.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
}

void Backdrop::process() {
    if (!ready_ || !source_.valid() || !blurA_.valid() || !blurB_.valid()) {
        return;
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    gl::BindVertexArray(vao_);
    blurShader_.use();
    blurShader_.set("uTexture", 0);
    gl::ActiveTexture(GL_TEXTURE0);

    // Horizontal pass.
    blurA_.bind();
    glBindTexture(GL_TEXTURE_2D, source_.texture());
    blurShader_.set("uTargetResolution", static_cast<float>(blurA_.width()), static_cast<float>(blurA_.height()));
    blurShader_.set("uDirection", 1.0f, 0.0f);
    blurShader_.set("uRadius", radius_);
    blurShader_.set("uSaturation", 1.0f);
    gl::drawFullscreenTriangle();

    // Vertical pass.
    blurB_.bind();
    glBindTexture(GL_TEXTURE_2D, blurA_.texture());
    blurShader_.set("uTargetResolution", static_cast<float>(blurB_.width()), static_cast<float>(blurB_.height()));
    blurShader_.set("uDirection", 0.0f, 1.0f);
    blurShader_.set("uRadius", radius_);
    blurShader_.set("uSaturation", 0.15f);
    gl::drawFullscreenTriangle();

    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

} // namespace vp
