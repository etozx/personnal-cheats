#include "shared/gl/shader.h"

#include "shared/log.h"

namespace vp {

const char* kFullscreenVertexShader = R"GLSL(
#version 150
void main() {
    vec2 pos = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

namespace {

GLuint compileStage(GLenum type, const char* source, const char* debugName) {
    const GLuint shader = gl::CreateShader(type);
    gl::ShaderSource(shader, 1, &source, nullptr);
    gl::CompileShader(shader);

    GLint ok = GL_FALSE;
    gl::GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048]{};
        gl::GetShaderInfoLog(shader, sizeof(log), nullptr, log);
        vp::logf("[gl] %s stage failed to compile:\n%s", debugName, log);
        gl::DeleteShader(shader);
        return 0;
    }
    return shader;
}

} // namespace

Shader::~Shader() { destroy(); }

bool Shader::build(const char* vertexSource, const char* fragmentSource, const char* debugName) {
    destroy();
    if (!gl::available()) {
        return false;
    }

    const GLuint vs = compileStage(GL_VERTEX_SHADER, vertexSource, debugName);
    const GLuint fs = compileStage(GL_FRAGMENT_SHADER, fragmentSource, debugName);
    if (!vs || !fs) {
        if (vs) gl::DeleteShader(vs);
        if (fs) gl::DeleteShader(fs);
        return false;
    }

    program_ = gl::CreateProgram();
    gl::AttachShader(program_, vs);
    gl::AttachShader(program_, fs);
    gl::LinkProgram(program_);
    gl::DeleteShader(vs);
    gl::DeleteShader(fs);

    GLint ok = GL_FALSE;
    gl::GetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048]{};
        gl::GetProgramInfoLog(program_, sizeof(log), nullptr, log);
        vp::logf("[gl] %s program failed to link:\n%s", debugName, log);
        gl::DeleteProgram(program_);
        program_ = 0;
        return false;
    }
    return true;
}

void Shader::destroy() {
    if (program_ && gl::DeleteProgram) {
        gl::DeleteProgram(program_);
    }
    program_ = 0;
}

void Shader::use() const {
    if (program_) {
        gl::UseProgram(program_);
    }
}

void Shader::set(const char* name, int value) const {
    if (program_) gl::Uniform1i(gl::GetUniformLocation(program_, name), value);
}

void Shader::set(const char* name, float value) const {
    if (program_) gl::Uniform1f(gl::GetUniformLocation(program_, name), value);
}

void Shader::set(const char* name, float x, float y) const {
    if (program_) gl::Uniform2f(gl::GetUniformLocation(program_, name), x, y);
}

void Shader::set(const char* name, float x, float y, float z) const {
    if (program_) gl::Uniform3f(gl::GetUniformLocation(program_, name), x, y, z);
}

void Shader::set(const char* name, float x, float y, float z, float w) const {
    if (program_) gl::Uniform4f(gl::GetUniformLocation(program_, name), x, y, z, w);
}

} // namespace vp
