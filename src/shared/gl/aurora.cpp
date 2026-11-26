#include "shared/gl/aurora.h"

namespace vp {
namespace {

const char* kAuroraFragment = R"GLSL(
#version 150
out vec4 fragColor;

uniform vec2 uResolution;
uniform float uTime;
uniform vec3 uAccent;
uniform float uIntensity;

float hash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash(i);
    float b = hash(i + vec2(1.0, 0.0));
    float c = hash(i + vec2(0.0, 1.0));
    float d = hash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm(vec2 p) {
    float value = 0.0;
    float amplitude = 0.5;
    for (int i = 0; i < 5; ++i) {
        value += amplitude * noise(p);
        p *= 2.03;
        amplitude *= 0.5;
    }
    return value;
}

void main() {
    vec2 uv = gl_FragCoord.xy / uResolution;
    vec2 p = (gl_FragCoord.xy - 0.5 * uResolution) / uResolution.y;
    float t = uTime * 0.055;

    float n1 = fbm(p * 2.1 + vec2(t, -t * 0.72));
    float n2 = fbm(p * 3.6 - vec2(t * 1.25, t * 0.4) + n1 * 0.8);

    float glowA = smoothstep(1.15, 0.0, length(p - vec2(-0.52, 0.28)));
    float glowB = smoothstep(0.95, 0.0, length(p - vec2(0.62, -0.34)));
    float glowC = smoothstep(0.55, 0.0, length(p - vec2(0.05, 0.62)));

    vec3 deep = vec3(0.035, 0.027, 0.062);
    vec3 mid = mix(uAccent, vec3(0.34, 0.24, 0.72), 0.45);
    vec3 hot = vec3(0.52, 0.82, 0.98);

    vec3 col = deep;
    col = mix(col, mid, n1 * 0.55);
    col = mix(col, hot, smoothstep(0.42, 1.0, n2) * 0.28);
    col += mid * glowA * 0.42;
    col += hot * glowB * 0.22;
    col += mid * glowC * 0.14;

    col *= 1.0 - 0.58 * pow(length(uv - 0.5) * 1.25, 1.6);
    col += (hash(gl_FragCoord.xy + uTime * 60.0) - 0.5) * 0.012;

    fragColor = vec4(col * uIntensity, 1.0);
}
)GLSL";

} // namespace

bool Aurora::init() {
    if (ready_) {
        return true;
    }
    if (!gl::available()) {
        return false;
    }
    if (!shader_.build(kFullscreenVertexShader, kAuroraFragment, "aurora")) {
        return false;
    }
    gl::GenVertexArrays(1, &vao_);
    ready_ = true;
    return true;
}

void Aurora::shutdown() {
    fbo_.destroy();
    shader_.destroy();
    if (vao_ && gl::DeleteVertexArrays) {
        gl::DeleteVertexArrays(1, &vao_);
    }
    vao_ = 0;
    ready_ = false;
}

void Aurora::render(float timeSeconds, int width, int height, float red, float green, float blue,
                    float intensity) {
    if (!ready_ || width <= 0 || height <= 0) {
        return;
    }
    // Half resolution is plenty for a soft gradient and keeps the cost trivial.
    if (!fbo_.resize(width / 2 > 32 ? width / 2 : 32, height / 2 > 32 ? height / 2 : 32, true)) {
        return;
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    gl::BindVertexArray(vao_);
    shader_.use();
    shader_.set("uResolution", static_cast<float>(fbo_.width()), static_cast<float>(fbo_.height()));
    shader_.set("uTime", timeSeconds);
    shader_.set("uAccent", red, green, blue);
    shader_.set("uIntensity", intensity);

    fbo_.bind();
    gl::drawFullscreenTriangle();
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

} // namespace vp
