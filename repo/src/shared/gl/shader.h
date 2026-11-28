#pragma once

#include "shared/gl/gl.h"

namespace vp {

// Thin wrapper around a linked GLSL program.
class Shader {
public:
    Shader() = default;
    ~Shader();

    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    bool build(const char* vertexSource, const char* fragmentSource, const char* debugName);
    void destroy();
    bool valid() const { return program_ != 0; }
    GLuint id() const { return program_; }

    void use() const;
    void set(const char* name, int value) const;
    void set(const char* name, float value) const;
    void set(const char* name, float x, float y) const;
    void set(const char* name, float x, float y, float z) const;
    void set(const char* name, float x, float y, float z, float w) const;

private:
    GLuint program_ = 0;
};

// Vertex shader that emits a fullscreen triangle from gl_VertexID.
extern const char* kFullscreenVertexShader;

} // namespace vp
