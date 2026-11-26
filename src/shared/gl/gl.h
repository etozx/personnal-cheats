#pragma once

#include <windows.h>

#include <GL/gl.h>
#include <GL/glext.h>

// Minimal OpenGL 3.x entry point loader. The Windows opengl32.dll export table
// stops at GL 1.1, so everything newer goes through wglGetProcAddress.
namespace vp::gl {

extern PFNGLCREATESHADERPROC CreateShader;
extern PFNGLSHADERSOURCEPROC ShaderSource;
extern PFNGLCOMPILESHADERPROC CompileShader;
extern PFNGLGETSHADERIVPROC GetShaderiv;
extern PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog;
extern PFNGLDELETESHADERPROC DeleteShader;

extern PFNGLCREATEPROGRAMPROC CreateProgram;
extern PFNGLATTACHSHADERPROC AttachShader;
extern PFNGLLINKPROGRAMPROC LinkProgram;
extern PFNGLGETPROGRAMIVPROC GetProgramiv;
extern PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog;
extern PFNGLUSEPROGRAMPROC UseProgram;
extern PFNGLDELETEPROGRAMPROC DeleteProgram;
extern PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation;
extern PFNGLUNIFORM1IPROC Uniform1i;
extern PFNGLUNIFORM1FPROC Uniform1f;
extern PFNGLUNIFORM2FPROC Uniform2f;
extern PFNGLUNIFORM3FPROC Uniform3f;
extern PFNGLUNIFORM4FPROC Uniform4f;
extern PFNGLUNIFORMMATRIX4FVPROC UniformMatrix4fv;

extern PFNGLGENVERTEXARRAYSPROC GenVertexArrays;
extern PFNGLBINDVERTEXARRAYPROC BindVertexArray;
extern PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays;
extern PFNGLGENBUFFERSPROC GenBuffers;
extern PFNGLBINDBUFFERPROC BindBuffer;
extern PFNGLBUFFERDATAPROC BufferData;
extern PFNGLDELETEBUFFERSPROC DeleteBuffers;
extern PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer;
extern PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray;

extern PFNGLGENFRAMEBUFFERSPROC GenFramebuffers;
extern PFNGLBINDFRAMEBUFFERPROC BindFramebuffer;
extern PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D;
extern PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus;
extern PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers;
extern PFNGLBLITFRAMEBUFFERPROC BlitFramebuffer;

extern PFNGLACTIVETEXTUREPROC ActiveTexture;
extern PFNGLBLENDFUNCSEPARATEPROC BlendFuncSeparate;

// Resolves every entry point above. Safe to call repeatedly.
bool init();
bool available();

// Draws one fullscreen triangle using gl_VertexID (no vertex buffer needed).
// A non-zero VAO must be bound in core profiles.
void drawFullscreenTriangle();

// Creates a texture with sensible defaults for post-processing.
GLuint createTexture(int width, int height, bool linear = true);
void uploadEmpty(GLuint texture, int width, int height);

// Saves and restores the GL state we touch, so Minecraft never notices us.
class StateGuard {
public:
    StateGuard();
    ~StateGuard();

    StateGuard(const StateGuard&) = delete;
    StateGuard& operator=(const StateGuard&) = delete;

private:
    GLint viewport_[4]{};
    GLint scissorBox_[4]{};
    GLint program_ = 0;
    GLint vao_ = 0;
    GLint arrayBuffer_ = 0;
    GLint activeTexture_ = 0;
    GLint texture2D_ = 0;
    GLint framebuffer_ = 0;
    GLint readFramebuffer_ = 0;
    GLint packBuffer_ = 0;
    GLint unpackBuffer_ = 0;
    GLint packAlignment_ = 4;
    GLint unpackAlignment_ = 4;
    GLint unpackRowLength_ = 0;
    GLboolean colorMask_[4]{GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    GLboolean depthMask_ = GL_TRUE;
    GLboolean stencil_ = GL_FALSE;
    GLboolean srgb_ = GL_FALSE;
    GLint blendSrcRgb_ = 0;
    GLint blendDstRgb_ = 0;
    GLint blendSrcAlpha_ = 0;
    GLint blendDstAlpha_ = 0;
    GLboolean blend_ = GL_FALSE;
    GLboolean depth_ = GL_FALSE;
    GLboolean cull_ = GL_FALSE;
    GLboolean scissor_ = GL_FALSE;
    GLboolean multisample_ = GL_FALSE;
};

} // namespace vp::gl
