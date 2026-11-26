#include "shared/gl/gl.h"

#include "shared/log.h"

namespace vp::gl {

PFNGLCREATESHADERPROC CreateShader = nullptr;
PFNGLSHADERSOURCEPROC ShaderSource = nullptr;
PFNGLCOMPILESHADERPROC CompileShader = nullptr;
PFNGLGETSHADERIVPROC GetShaderiv = nullptr;
PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog = nullptr;
PFNGLDELETESHADERPROC DeleteShader = nullptr;

PFNGLCREATEPROGRAMPROC CreateProgram = nullptr;
PFNGLATTACHSHADERPROC AttachShader = nullptr;
PFNGLLINKPROGRAMPROC LinkProgram = nullptr;
PFNGLGETPROGRAMIVPROC GetProgramiv = nullptr;
PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog = nullptr;
PFNGLUSEPROGRAMPROC UseProgram = nullptr;
PFNGLDELETEPROGRAMPROC DeleteProgram = nullptr;
PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation = nullptr;
PFNGLUNIFORM1IPROC Uniform1i = nullptr;
PFNGLUNIFORM1FPROC Uniform1f = nullptr;
PFNGLUNIFORM2FPROC Uniform2f = nullptr;
PFNGLUNIFORM3FPROC Uniform3f = nullptr;
PFNGLUNIFORM4FPROC Uniform4f = nullptr;
PFNGLUNIFORMMATRIX4FVPROC UniformMatrix4fv = nullptr;

PFNGLGENVERTEXARRAYSPROC GenVertexArrays = nullptr;
PFNGLBINDVERTEXARRAYPROC BindVertexArray = nullptr;
PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays = nullptr;
PFNGLGENBUFFERSPROC GenBuffers = nullptr;
PFNGLBINDBUFFERPROC BindBuffer = nullptr;
PFNGLBUFFERDATAPROC BufferData = nullptr;
PFNGLDELETEBUFFERSPROC DeleteBuffers = nullptr;
PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer = nullptr;
PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray = nullptr;

PFNGLGENFRAMEBUFFERSPROC GenFramebuffers = nullptr;
PFNGLBINDFRAMEBUFFERPROC BindFramebuffer = nullptr;
PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D = nullptr;
PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus = nullptr;
PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers = nullptr;
PFNGLBLITFRAMEBUFFERPROC BlitFramebuffer = nullptr;

PFNGLACTIVETEXTUREPROC ActiveTexture = nullptr;
PFNGLBLENDFUNCSEPARATEPROC BlendFuncSeparate = nullptr;

namespace {

bool g_loaded = false;
bool g_usable = false;

template <typename T>
bool resolve(T& target, const char* name) {
    PROC proc = wglGetProcAddress(name);
    const auto address = reinterpret_cast<intptr_t>(proc);
    // wglGetProcAddress reports failure with 0/1/2/3/-1 on some drivers.
    if (proc == nullptr || address == 1 || address == 2 || address == 3 || address == -1) {
        const HMODULE module = GetModuleHandleW(L"opengl32.dll");
        proc = module ? GetProcAddress(module, name) : nullptr;
    }
    target = reinterpret_cast<T>(proc);
    return target != nullptr;
}

} // namespace

bool init() {
    if (g_loaded) {
        return g_usable;
    }
    g_loaded = true;

    bool ok = true;
    ok &= resolve(CreateShader, "glCreateShader");
    ok &= resolve(ShaderSource, "glShaderSource");
    ok &= resolve(CompileShader, "glCompileShader");
    ok &= resolve(GetShaderiv, "glGetShaderiv");
    ok &= resolve(GetShaderInfoLog, "glGetShaderInfoLog");
    ok &= resolve(DeleteShader, "glDeleteShader");

    ok &= resolve(CreateProgram, "glCreateProgram");
    ok &= resolve(AttachShader, "glAttachShader");
    ok &= resolve(LinkProgram, "glLinkProgram");
    ok &= resolve(GetProgramiv, "glGetProgramiv");
    ok &= resolve(GetProgramInfoLog, "glGetProgramInfoLog");
    ok &= resolve(UseProgram, "glUseProgram");
    ok &= resolve(DeleteProgram, "glDeleteProgram");
    ok &= resolve(GetUniformLocation, "glGetUniformLocation");
    ok &= resolve(Uniform1i, "glUniform1i");
    ok &= resolve(Uniform1f, "glUniform1f");
    ok &= resolve(Uniform2f, "glUniform2f");
    ok &= resolve(Uniform3f, "glUniform3f");
    ok &= resolve(Uniform4f, "glUniform4f");
    ok &= resolve(UniformMatrix4fv, "glUniformMatrix4fv");

    ok &= resolve(GenVertexArrays, "glGenVertexArrays");
    ok &= resolve(BindVertexArray, "glBindVertexArray");
    ok &= resolve(DeleteVertexArrays, "glDeleteVertexArrays");
    ok &= resolve(GenBuffers, "glGenBuffers");
    ok &= resolve(BindBuffer, "glBindBuffer");
    ok &= resolve(BufferData, "glBufferData");
    ok &= resolve(DeleteBuffers, "glDeleteBuffers");
    ok &= resolve(VertexAttribPointer, "glVertexAttribPointer");
    ok &= resolve(EnableVertexAttribArray, "glEnableVertexAttribArray");

    ok &= resolve(GenFramebuffers, "glGenFramebuffers");
    ok &= resolve(BindFramebuffer, "glBindFramebuffer");
    ok &= resolve(FramebufferTexture2D, "glFramebufferTexture2D");
    ok &= resolve(CheckFramebufferStatus, "glCheckFramebufferStatus");
    ok &= resolve(DeleteFramebuffers, "glDeleteFramebuffers");
    ok &= resolve(BlitFramebuffer, "glBlitFramebuffer");

    resolve(ActiveTexture, "glActiveTexture");
    resolve(BlendFuncSeparate, "glBlendFuncSeparate");

    g_usable = ok && ActiveTexture != nullptr && BlendFuncSeparate != nullptr && BlitFramebuffer != nullptr;
    vp::logf("[gl] loader %s", g_usable ? "ready" : "incomplete (OpenGL 2.0+ missing)");
    return g_usable;
}

bool available() { return g_usable; }

void drawFullscreenTriangle() { glDrawArrays(GL_TRIANGLES, 0, 3); }

GLuint createTexture(int width, int height, bool linear) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    uploadEmpty(texture, width, height);
    return texture;
}

void uploadEmpty(GLuint texture, int width, int height) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
}

StateGuard::StateGuard() {
    glGetIntegerv(GL_VIEWPORT, viewport_);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program_);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao_);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer_);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture_);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture2D_);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &framebuffer_);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer_);
    // Minecraft 1.21.11 streams through persistently mapped buffers. If one is
    // still bound as a pixel pack/unpack buffer, our glReadPixels/glTexImage2D
    // calls take their client pointers as offsets into it and write out of
    // bounds - on Intel's driver that surfaced later as a crash inside
    // SwapBuffers as soon as a world was loaded. Unbind them for our work.
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &packBuffer_);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpackBuffer_);
    glGetIntegerv(GL_PACK_ALIGNMENT, &packAlignment_);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpackAlignment_);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &unpackRowLength_);
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMask_);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask_);
    stencil_ = glIsEnabled(GL_STENCIL_TEST);
    srgb_ = glIsEnabled(GL_FRAMEBUFFER_SRGB);
    if (BindBuffer) {
        BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB);
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSrcRgb_);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDstRgb_);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendSrcAlpha_);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &blendDstAlpha_);
    glGetIntegerv(GL_SCISSOR_BOX, scissorBox_);
    blend_ = glIsEnabled(GL_BLEND);
    depth_ = glIsEnabled(GL_DEPTH_TEST);
    cull_ = glIsEnabled(GL_CULL_FACE);
    scissor_ = glIsEnabled(GL_SCISSOR_TEST);
    multisample_ = glIsEnabled(GL_MULTISAMPLE);
}

StateGuard::~StateGuard() {
    BindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(framebuffer_));
    BindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer_));
    if (BindBuffer) {
        BindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(packBuffer_));
        BindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(unpackBuffer_));
    }
    glPixelStorei(GL_PACK_ALIGNMENT, packAlignment_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, unpackAlignment_);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, unpackRowLength_);
    glColorMask(colorMask_[0], colorMask_[1], colorMask_[2], colorMask_[3]);
    glDepthMask(depthMask_);
    if (stencil_) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
    if (srgb_) glEnable(GL_FRAMEBUFFER_SRGB); else glDisable(GL_FRAMEBUFFER_SRGB);
    glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
    glScissor(scissorBox_[0], scissorBox_[1], scissorBox_[2], scissorBox_[3]);
    if (UseProgram) {
        UseProgram(static_cast<GLuint>(program_));
    }
    if (BindVertexArray) {
        BindVertexArray(static_cast<GLuint>(vao_));
    }
    if (BindBuffer) {
        BindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(arrayBuffer_));
    }
    if (ActiveTexture) {
        ActiveTexture(static_cast<GLenum>(activeTexture_));
    }
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture2D_));
    if (BlendFuncSeparate) {
        BlendFuncSeparate(static_cast<GLenum>(blendSrcRgb_), static_cast<GLenum>(blendDstRgb_),
                          static_cast<GLenum>(blendSrcAlpha_), static_cast<GLenum>(blendDstAlpha_));
    }
    if (blend_) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (depth_) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (cull_) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (scissor_) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (multisample_) glEnable(GL_MULTISAMPLE); else glDisable(GL_MULTISAMPLE);
}

} // namespace vp::gl
