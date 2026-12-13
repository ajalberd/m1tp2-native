#pragma once

#include "launcher_data.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace launcher {

// Ensure GL 3.3 Core constants are defined under MinGW/Windows opengl32 headers
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER                   0x8892
#define GL_STATIC_DRAW                    0x88E4
#define GL_DYNAMIC_DRAW                   0x88E8
#define GL_FRAGMENT_SHADER                0x8B30
#define GL_VERTEX_SHADER                  0x8B31
#define GL_COMPILE_STATUS                 0x8B81
#define GL_LINK_STATUS                    0x8B82
#define GL_CURRENT_PROGRAM                0x8B8D
#define GL_ACTIVE_TEXTURE                 0x84E0
#define GL_TEXTURE0                       0x84C0
#define GL_CLAMP_TO_EDGE                  0x812F
#define GL_FRAMEBUFFER                    0x8D40
#define GL_RENDERBUFFER                   0x8D41
#define GL_FRAMEBUFFER_BINDING            0x8CA6
#define GL_COLOR_ATTACHMENT0              0x8CE0
#define GL_DEPTH_ATTACHMENT               0x8D00
#define GL_DEPTH_COMPONENT24              0x81A6
#define GL_FRAMEBUFFER_COMPLETE           0x8CD5
#define GL_VERTEX_ARRAY_BINDING           0x85B5
#endif

struct Gl3dRenderer {
    using PFN_GenFramebuffers        = void (APIENTRY*)(GLsizei, GLuint*);
    using PFN_DeleteFramebuffers     = void (APIENTRY*)(GLsizei, const GLuint*);
    using PFN_BindFramebuffer        = void (APIENTRY*)(GLenum, GLuint);
    using PFN_FramebufferTexture2D   = void (APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
    using PFN_CheckFramebufferStatus = GLenum (APIENTRY*)(GLenum);
    using PFN_GenRenderbuffers       = void (APIENTRY*)(GLsizei, GLuint*);
    using PFN_DeleteRenderbuffers    = void (APIENTRY*)(GLsizei, const GLuint*);
    using PFN_BindRenderbuffer       = void (APIENTRY*)(GLenum, GLuint);
    using PFN_RenderbufferStorage    = void (APIENTRY*)(GLenum, GLenum, GLsizei, GLsizei);
    using PFN_FramebufferRenderbuf   = void (APIENTRY*)(GLenum, GLenum, GLenum, GLuint);
    using PFN_CreateShader           = GLuint (APIENTRY*)(GLenum);
    using PFN_ShaderSource           = void (APIENTRY*)(GLuint, GLsizei, const char* const*, const GLint*);
    using PFN_CompileShader          = void (APIENTRY*)(GLuint);
    using PFN_GetShaderiv            = void (APIENTRY*)(GLuint, GLenum, GLint*);
    using PFN_DeleteShader           = void (APIENTRY*)(GLuint);
    using PFN_CreateProgram          = GLuint (APIENTRY*)();
    using PFN_AttachShader           = void (APIENTRY*)(GLuint, GLuint);
    using PFN_LinkProgram            = void (APIENTRY*)(GLuint);
    using PFN_GetProgramiv           = void (APIENTRY*)(GLuint, GLenum, GLint*);
    using PFN_UseProgram             = void (APIENTRY*)(GLuint);
    using PFN_DeleteProgram          = void (APIENTRY*)(GLuint);
    using PFN_GetUniformLocation     = GLint (APIENTRY*)(GLuint, const char*);
    using PFN_UniformMatrix4fv       = void (APIENTRY*)(GLint, GLsizei, GLboolean, const GLfloat*);
    using PFN_Uniform3f              = void (APIENTRY*)(GLint, GLfloat, GLfloat, GLfloat);
    using PFN_Uniform1i              = void (APIENTRY*)(GLint, GLint);
    using PFN_Uniform1f              = void (APIENTRY*)(GLint, GLfloat);
    using PFN_GenVertexArrays        = void (APIENTRY*)(GLsizei, GLuint*);
    using PFN_DeleteVertexArrays     = void (APIENTRY*)(GLsizei, const GLuint*);
    using PFN_BindVertexArray        = void (APIENTRY*)(GLuint);
    using PFN_GenBuffers             = void (APIENTRY*)(GLsizei, GLuint*);
    using PFN_DeleteBuffers          = void (APIENTRY*)(GLsizei, const GLuint*);
    using PFN_BindBuffer             = void (APIENTRY*)(GLenum, GLuint);
    using PFN_BufferData             = void (APIENTRY*)(GLenum, ptrdiff_t, const void*, GLenum);
    using PFN_EnableVertexAttribArr  = void (APIENTRY*)(GLuint);
    using PFN_VertexAttribPointer    = void (APIENTRY*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
    using PFN_ActiveTexture          = void (APIENTRY*)(GLenum);

    PFN_GenFramebuffers        pGenFramebuffers = nullptr;
    PFN_DeleteFramebuffers     pDeleteFramebuffers = nullptr;
    PFN_BindFramebuffer        pBindFramebuffer = nullptr;
    PFN_FramebufferTexture2D   pFramebufferTexture2D = nullptr;
    PFN_CheckFramebufferStatus pCheckFramebufferStatus = nullptr;
    PFN_GenRenderbuffers       pGenRenderbuffers = nullptr;
    PFN_DeleteRenderbuffers    pDeleteRenderbuffers = nullptr;
    PFN_BindRenderbuffer       pBindRenderbuffer = nullptr;
    PFN_RenderbufferStorage    pRenderbufferStorage = nullptr;
    PFN_FramebufferRenderbuf   pFramebufferRenderbuffer = nullptr;
    PFN_CreateShader           pCreateShader = nullptr;
    PFN_ShaderSource           pShaderSource = nullptr;
    PFN_CompileShader          pCompileShader = nullptr;
    PFN_GetShaderiv            pGetShaderiv = nullptr;
    PFN_DeleteShader           pDeleteShader = nullptr;
    PFN_CreateProgram          pCreateProgram = nullptr;
    PFN_AttachShader           pAttachShader = nullptr;
    PFN_LinkProgram            pLinkProgram = nullptr;
    PFN_GetProgramiv           pGetProgramiv = nullptr;
    PFN_UseProgram             pUseProgram = nullptr;
    PFN_DeleteProgram          pDeleteProgram = nullptr;
    PFN_GetUniformLocation     pGetUniformLocation = nullptr;
    PFN_UniformMatrix4fv       pUniformMatrix4fv = nullptr;
    PFN_Uniform3f              pUniform3f = nullptr;
    PFN_Uniform1i              pUniform1i = nullptr;
    PFN_Uniform1f              pUniform1f = nullptr;
    PFN_GenVertexArrays        pGenVertexArrays = nullptr;
    PFN_DeleteVertexArrays     pDeleteVertexArrays = nullptr;
    PFN_BindVertexArray        pBindVertexArray = nullptr;
    PFN_GenBuffers             pGenBuffers = nullptr;
    PFN_DeleteBuffers          pDeleteBuffers = nullptr;
    PFN_BindBuffer             pBindBuffer = nullptr;
    PFN_BufferData             pBufferData = nullptr;
    PFN_EnableVertexAttribArr  pEnableVertexAttribArray = nullptr;
    PFN_VertexAttribPointer    pVertexAttribPointer = nullptr;
    PFN_ActiveTexture          pActiveTexture = nullptr;

    struct Vertex {
        float px, py, pz;
        float nx, ny, nz;
        float u, v;
        float cr, cg, cb;
        float flags; // bit0=textured, bit1=alphaCutout, bit2=isTurret
    };

    struct GpuPart {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint tex = 0;
        int vertCount = 0;
        bool hasTex = false;
        uint8_t spinAxis = 0; // 0=none, 1=Y (main rotor), 2=X (tail rotor)
        Vec3f pivot{};
    };

    bool triedInit = false;
    bool ready = false;
    GLuint fbo = 0;
    GLuint colorTex = 0;
    GLuint depthRbo = 0;
    int fboW = 0, fboH = 0;

    GLuint progModel = 0;
    GLuint progGrid = 0;
    GLuint gridVao = 0, gridVbo = 0;
    int gridVerts = 0;

    GLint uModelMvp = -1, uModelMat = -1, uModelTex = -1, uModelMode = -1;
    GLint uModelHullCol = -1, uModelTurCol = -1;
    GLint uGridMvp = -1, uGridCol = -1;

    std::vector<GpuPart> parts;
    Vec3f meshCenter{};
    float meshRadius = 1.0f;
    float meshMinY = 0.0f;

    template <typename Fn>
    static bool LoadProc(Fn& out, const char* name) {
        out = reinterpret_cast<Fn>(SDL_GL_GetProcAddress(name));
        return out != nullptr;
    }

    GLuint compileShader(GLenum type, const char* src) {
        GLuint sh = pCreateShader(type);
        if (!sh) return 0;
        pShaderSource(sh, 1, &src, nullptr);
        pCompileShader(sh);
        GLint ok = 0;
        pGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) { pDeleteShader(sh); return 0; }
        return sh;
    }

    GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
        GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
        GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
        if (!vs || !fs) {
            if (vs) pDeleteShader(vs);
            if (fs) pDeleteShader(fs);
            return 0;
        }
        GLuint prog = pCreateProgram();
        pAttachShader(prog, vs);
        pAttachShader(prog, fs);
        pLinkProgram(prog);
        pDeleteShader(vs);
        pDeleteShader(fs);
        GLint ok = 0;
        pGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) { pDeleteProgram(prog); return 0; }
        return prog;
    }

    bool init() {
        if (triedInit) return ready;
        triedInit = true;

        bool ok =
            LoadProc(pGenFramebuffers, "glGenFramebuffers") &&
            LoadProc(pDeleteFramebuffers, "glDeleteFramebuffers") &&
            LoadProc(pBindFramebuffer, "glBindFramebuffer") &&
            LoadProc(pFramebufferTexture2D, "glFramebufferTexture2D") &&
            LoadProc(pCheckFramebufferStatus, "glCheckFramebufferStatus") &&
            LoadProc(pGenRenderbuffers, "glGenRenderbuffers") &&
            LoadProc(pDeleteRenderbuffers, "glDeleteRenderbuffers") &&
            LoadProc(pBindRenderbuffer, "glBindRenderbuffer") &&
            LoadProc(pRenderbufferStorage, "glRenderbufferStorage") &&
            LoadProc(pFramebufferRenderbuffer, "glFramebufferRenderbuffer") &&
            LoadProc(pCreateShader, "glCreateShader") &&
            LoadProc(pShaderSource, "glShaderSource") &&
            LoadProc(pCompileShader, "glCompileShader") &&
            LoadProc(pGetShaderiv, "glGetShaderiv") &&
            LoadProc(pDeleteShader, "glDeleteShader") &&
            LoadProc(pCreateProgram, "glCreateProgram") &&
            LoadProc(pAttachShader, "glAttachShader") &&
            LoadProc(pLinkProgram, "glLinkProgram") &&
            LoadProc(pGetProgramiv, "glGetProgramiv") &&
            LoadProc(pUseProgram, "glUseProgram") &&
            LoadProc(pDeleteProgram, "glDeleteProgram") &&
            LoadProc(pGetUniformLocation, "glGetUniformLocation") &&
            LoadProc(pUniformMatrix4fv, "glUniformMatrix4fv") &&
            LoadProc(pUniform3f, "glUniform3f") &&
            LoadProc(pUniform1i, "glUniform1i") &&
            LoadProc(pUniform1f, "glUniform1f") &&
            LoadProc(pGenVertexArrays, "glGenVertexArrays") &&
            LoadProc(pDeleteVertexArrays, "glDeleteVertexArrays") &&
            LoadProc(pBindVertexArray, "glBindVertexArray") &&
            LoadProc(pGenBuffers, "glGenBuffers") &&
            LoadProc(pDeleteBuffers, "glDeleteBuffers") &&
            LoadProc(pBindBuffer, "glBindBuffer") &&
            LoadProc(pBufferData, "glBufferData") &&
            LoadProc(pEnableVertexAttribArray, "glEnableVertexAttribArray") &&
            LoadProc(pVertexAttribPointer, "glVertexAttribPointer") &&
            LoadProc(pActiveTexture, "glActiveTexture");
        if (!ok) return false;

        static const char* kModelVs = R"GLSL(
#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNorm;
layout(location=2) in vec2 aUv;
layout(location=3) in vec3 aCol;
layout(location=4) in float aFlags;

uniform mat4 uMvp;
uniform mat4 uModel;

out vec3 vNorm;
out vec2 vUv;
out vec3 vCol;
out float vFlags;

void main() {
    gl_Position = uMvp * vec4(aPos, 1.0);
    vNorm = mat3(uModel) * aNorm;
    vUv = aUv;
    vCol = aCol;
    vFlags = aFlags;
}
)GLSL";

        static const char* kModelFs = R"GLSL(
#version 330 core
in vec3 vNorm;
in vec2 vUv;
in vec3 vCol;
in float vFlags;

uniform sampler2D uTex;
uniform int uMode;       // 0=In-Game Textured, 1=Shaded, 2=FLIR, 3=Wire
uniform vec3 uHullCol;
uniform vec3 uTurCol;

out vec4 FragColor;

void main() {
    int flags = int(vFlags + 0.5);
    bool isTex    = (flags & 1) != 0;
    bool isCutout = (flags & 2) != 0;
    bool isTurret = (flags & 4) != 0;

    vec4 texel = vec4(1.0);
    if (isTex) {
        texel = texture(uTex, vUv);
        if (isCutout && texel.a < 0.45) discard;
    }

    vec3 n = normalize(vNorm);
    vec3 sun = normalize(vec3(-0.48, 0.78, 0.54));
    // Double-sided diffuse + gentle hemisphere fill so every bevel reads clearly
    float ndl = abs(dot(n, sun));
    float hemi = 0.5 + 0.5 * clamp(n.y, -1.0, 1.0);

    if (uMode == 3) {
        FragColor = vec4(uHullCol, 1.0);
        return;
    }

    if (uMode == 0) {
        vec3 base = isTex ? texel.rgb : vCol;
        float light = 0.48 + 0.46 * ndl + 0.14 * hemi;
        FragColor = vec4(clamp(base * light, 0.0, 1.0), 1.0);
        return;
    }

    if (uMode == 1) {
        vec3 base = isTurret ? uTurCol : uHullCol;
        if (!isTex) base *= 0.72;
        float light = 0.34 + 0.62 * ndl + 0.08 * hemi;
        FragColor = vec4(clamp(base * light, 0.0, 1.0), 1.0);
        return;
    }

    // Mode 2: FLIR Thermal Sight (preserves texture detail + hotter turret/engine glow)
    float detail = isTex ? dot(texel.rgb, vec3(0.30, 0.59, 0.11)) : 0.45;
    float heat = clamp((isTurret ? 0.58 : 0.36) + 0.34 * ndl + 0.24 * detail, 0.12, 1.0);
    vec3 flir = mix(vec3(0.06, 0.24, 0.12), vec3(0.68, 1.00, 0.74), heat);
    FragColor = vec4(flir, 1.0);
}
)GLSL";

        static const char* kGridVs = R"GLSL(
#version 330 core
layout(location=0) in vec3 aPos;
uniform mat4 uMvp;
void main() { gl_Position = uMvp * vec4(aPos, 1.0); }
)GLSL";

        static const char* kGridFs = R"GLSL(
#version 330 core
uniform vec3 uCol;
out vec4 FragColor;
void main() { FragColor = vec4(uCol, 1.0); }
)GLSL";

        progModel = linkProgram(kModelVs, kModelFs);
        progGrid  = linkProgram(kGridVs, kGridFs);
        if (!progModel || !progGrid) return false;

        uModelMvp     = pGetUniformLocation(progModel, "uMvp");
        uModelMat     = pGetUniformLocation(progModel, "uModel");
        uModelTex     = pGetUniformLocation(progModel, "uTex");
        uModelMode    = pGetUniformLocation(progModel, "uMode");
        uModelHullCol = pGetUniformLocation(progModel, "uHullCol");
        uModelTurCol  = pGetUniformLocation(progModel, "uTurCol");
        uGridMvp      = pGetUniformLocation(progGrid, "uMvp");
        uGridCol      = pGetUniformLocation(progGrid, "uCol");

        // Build unit turntable grid (-1..+1 on X/Z at Y=0)
        std::vector<float> g;
        constexpr int N = 5;
        for (int i = -N; i <= N; ++i) {
            float t = float(i) / float(N);
            g.insert(g.end(), {t, 0.0f, -1.0f,  t, 0.0f, 1.0f});
            g.insert(g.end(), {-1.0f, 0.0f, t,  1.0f, 0.0f, t});
        }
        gridVerts = int(g.size() / 3);
        pGenVertexArrays(1, &gridVao);
        pGenBuffers(1, &gridVbo);
        pBindVertexArray(gridVao);
        pBindBuffer(GL_ARRAY_BUFFER, gridVbo);
        pBufferData(GL_ARRAY_BUFFER, ptrdiff_t(g.size() * sizeof(float)), g.data(), GL_STATIC_DRAW);
        pEnableVertexAttribArray(0);
        pVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
        pBindVertexArray(0);

        ready = ensureFbo(768, 480);
        return ready;
    }

    bool ensureFbo(int w, int h) {
        w = std::clamp(w, 256, 1280);
        h = std::clamp(h, 256, 960);
        if (fbo && fboW == w && fboH == h) return true;

        GLint prevFbo = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

        if (colorTex) { glDeleteTextures(1, &colorTex); colorTex = 0; }
        if (depthRbo) { pDeleteRenderbuffers(1, &depthRbo); depthRbo = 0; }
        if (fbo)      { pDeleteFramebuffers(1, &fbo); fbo = 0; }

        pGenFramebuffers(1, &fbo);
        pBindFramebuffer(GL_FRAMEBUFFER, fbo);

        glGenTextures(1, &colorTex);
        glBindTexture(GL_TEXTURE_2D, colorTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        pFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);

        pGenRenderbuffers(1, &depthRbo);
        pBindRenderbuffer(GL_RENDERBUFFER, depthRbo);
        pRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        pFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRbo);

        GLenum status = pCheckFramebufferStatus(GL_FRAMEBUFFER);
        pBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
        if (status != GL_FRAMEBUFFER_COMPLETE) return false;
        fboW = w;
        fboH = h;
        return true;
    }

    void clearMesh() {
        for (auto& p : parts) {
            if (p.vbo) pDeleteBuffers(1, &p.vbo);
            if (p.vao) pDeleteVertexArrays(1, &p.vao);
            if (p.tex) glDeleteTextures(1, &p.tex);
        }
        parts.clear();
    }

    void uploadMesh(const Mesh3dz& m) {
        if (!init()) return;
        clearMesh();
        if (!m.valid()) return;

        meshCenter = m.center;
        meshRadius = std::max(m.radius, 1.0f);
        meshMinY = m.center.y;
        bool firstY = true;
        for (const auto& mp : m.parts) {
            for (const auto& v : mp.verts) {
                if (firstY) { meshMinY = v.y; firstY = false; }
                else meshMinY = std::min(meshMinY, v.y);
            }
        }

        GLint prevVao = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);

        for (const auto& mp : m.parts) {
            std::vector<Vertex> verts;
            verts.reserve(mp.faces.size() * 6);

            const bool hasTex = mp.texture.valid();
            auto pushTri = [&](const Face3dz& f, int i0, int i1, int i2) {
                const Vec3f& a = mp.verts[f.idx[size_t(i0)]];
                const Vec3f& b = mp.verts[f.idx[size_t(i1)]];
                const Vec3f& c = mp.verts[f.idx[size_t(i2)]];
                float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
                float vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
                float nx = uy * vz - uz * vy;
                float ny = uz * vx - ux * vz;
                float nz = ux * vy - uy * vx;
                float nlen = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (nlen > 1e-4f) { nx /= nlen; ny /= nlen; nz /= nlen; }
                else { nx = 0.0f; ny = 1.0f; nz = 0.0f; }

                float cr = 0.24f, cg = 0.25f, cb = 0.23f;
                if (hasTex && !f.textured) {
                    size_t ci = size_t(f.colorIndex) * 3;
                    cr = mp.texture.pal[ci + 0] / 255.0f;
                    cg = mp.texture.pal[ci + 1] / 255.0f;
                    cb = mp.texture.pal[ci + 2] / 255.0f;
                }
                int fl = 0;
                if (f.textured && hasTex) fl |= 1;
                if (f.alphaCutout && hasTex) fl |= 2;
                if (mp.isTurret) fl |= 4;
                float flf = float(fl);

                const int idx3[3] = {i0, i1, i2};
                for (int k = 0; k < 3; ++k) {
                    int corner = idx3[k];
                    const Vec3f& p = mp.verts[f.idx[size_t(corner)]];
                    verts.push_back({
                        p.x - meshCenter.x, p.y - meshCenter.y, p.z - meshCenter.z,
                        nx, ny, nz,
                        f.u[size_t(corner)], f.v[size_t(corner)],
                        cr, cg, cb, flf
                    });
                }
            };

            for (const auto& f : mp.faces) {
                if (f.count < 3) continue;
                // Skip flat ground-shadow quads embedded at Y~0 under tank hulls
                if (!f.textured && !mp.isTurret && mp.spinAxis == 0) {
                    bool onGroundPlane = true;
                    for (uint8_t k = 0; k < f.count; ++k) {
                        if (std::fabs(mp.verts[f.idx[k]].y - meshMinY) > 14.0f) { onGroundPlane = false; break; }
                    }
                    if (onGroundPlane) continue;
                }
                pushTri(f, 0, 1, 2);
                if (f.count == 4) pushTri(f, 0, 2, 3);
            }
            if (verts.empty()) continue;

            GpuPart gp;
            gp.vertCount = int(verts.size());
            gp.hasTex = hasTex;
            gp.spinAxis = mp.spinAxis;
            gp.pivot = {mp.pivot.x - meshCenter.x, mp.pivot.y - meshCenter.y, mp.pivot.z - meshCenter.z};

            if (hasTex) {
                glGenTextures(1, &gp.tex);
                glBindTexture(GL_TEXTURE_2D, gp.tex);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                             mp.texture.rgba.data());
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }

            pGenVertexArrays(1, &gp.vao);
            pGenBuffers(1, &gp.vbo);
            pBindVertexArray(gp.vao);
            pBindBuffer(GL_ARRAY_BUFFER, gp.vbo);
            pBufferData(GL_ARRAY_BUFFER, ptrdiff_t(verts.size() * sizeof(Vertex)), verts.data(), GL_STATIC_DRAW);

            constexpr GLsizei stride = static_cast<GLsizei>(sizeof(Vertex));
            pEnableVertexAttribArray(0);
            pVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex, px)));
            pEnableVertexAttribArray(1);
            pVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex, nx)));
            pEnableVertexAttribArray(2);
            pVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex, u)));
            pEnableVertexAttribArray(3);
            pVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex, cr)));
            pEnableVertexAttribArray(4);
            pVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(Vertex, flags)));

            parts.push_back(gp);
        }

        pBindVertexArray(static_cast<GLuint>(prevVao));
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    // Column-major 4x4 matrix multiply
    static void MulMat4(float out[16], const float a[16], const float b[16]) {
        float r[16]{};
        for (int c = 0; c < 4; ++c)
            for (int row = 0; row < 4; ++row)
                for (int k = 0; k < 4; ++k)
                    r[c * 4 + row] += a[k * 4 + row] * b[c * 4 + k];
        std::memcpy(out, r, sizeof(r));
    }

    static void Perspective(float m[16], float fovRad, float aspect, float zn, float zf) {
        std::memset(m, 0, 16 * sizeof(float));
        float f = 1.0f / std::tan(fovRad * 0.5f);
        m[0]  = f / aspect;
        m[5]  = f;
        m[10] = (zf + zn) / (zn - zf);
        m[11] = -1.0f;
        m[14] = (2.0f * zf * zn) / (zn - zf);
    }

    static void RotY(float m[16], float a) {
        std::memset(m, 0, 16 * sizeof(float));
        float c = std::cos(a), s = std::sin(a);
        m[0] = c; m[2] = -s; m[5] = 1.0f; m[8] = s; m[10] = c; m[15] = 1.0f;
    }

    static void RotX(float m[16], float a) {
        std::memset(m, 0, 16 * sizeof(float));
        float c = std::cos(a), s = std::sin(a);
        m[0] = 1.0f; m[5] = c; m[6] = s; m[9] = -s; m[10] = c; m[15] = 1.0f;
    }

    static void Translate(float m[16], float x, float y, float z) {
        std::memset(m, 0, 16 * sizeof(float));
        m[0] = m[5] = m[10] = m[15] = 1.0f;
        m[12] = x; m[13] = y; m[14] = z;
    }

    static void Scale(float m[16], float sx, float sy, float sz) {
        std::memset(m, 0, 16 * sizeof(float));
        m[0] = sx; m[5] = sy; m[10] = sz; m[15] = 1.0f;
    }

    GLuint render(int outW, int outH, float yaw, float pitch, float zoom, float rotorAngle,
                  int mode, bool isGround, bool isBlue) {
        if (!ready || parts.empty()) return 0;
        if (!ensureFbo(outW, outH)) return 0;

        // Save OpenGL state cleanly so ImGui_ImplOpenGL3 is completely unaffected
        GLint prevFbo = 0, prevProg = 0, prevVao = 0, prevTex = 0, prevActTex = 0;
        GLint prevVp[4]{};
        GLint prevPoly[2]{GL_FILL, GL_FILL};
        GLboolean wasDepth   = glIsEnabled(GL_DEPTH_TEST);
        GLboolean wasCull    = glIsEnabled(GL_CULL_FACE);
        GLboolean wasBlend   = glIsEnabled(GL_BLEND);
        GLboolean wasScissor = glIsEnabled(GL_SCISSOR_TEST);
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
        glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActTex);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
        glGetIntegerv(GL_VIEWPORT, prevVp);
        glGetIntegerv(GL_POLYGON_MODE, prevPoly);

        pBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, fboW, fboH);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);

        if (mode == 2) glClearColor(0.035f, 0.088f, 0.052f, 1.0f); // FLIR backdrop
        else           glClearColor(0.045f, 0.068f, 0.062f, 1.0f); // Tactical dark olive-slate
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        float aspect = float(fboW) / float(std::max(1, fboH));
        float dist = (meshRadius * 2.55f) / std::clamp(zoom, 0.5f, 2.5f);
        float proj[16], tCam[16], rx[16], ry[16], view[16], vp[16];
        Perspective(proj, 0.68f, aspect, meshRadius * 0.05f, meshRadius * 20.0f);
        Translate(tCam, 0.0f, -meshRadius * 0.04f, -dist);
        RotX(rx, pitch);
        RotY(ry, yaw);
        float rot[16];
        MulMat4(rot, rx, ry);
        MulMat4(view, tCam, rot);
        MulMat4(vp, proj, view);

        // 1. Draw depth-tested turntable ground grid for ground vehicles
        if (isGround && gridVao) {
            float gy = meshMinY - meshCenter.y;
            float gs = meshRadius * 1.30f;
            float tg[16], sg[16], mg[16], mvpG[16];
            Translate(tg, 0.0f, gy, 0.0f);
            Scale(sg, gs, 1.0f, gs);
            MulMat4(mg, tg, sg);
            MulMat4(mvpG, vp, mg);

            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            pUseProgram(progGrid);
            pUniformMatrix4fv(uGridMvp, 1, GL_FALSE, mvpG);
            if (mode == 2) pUniform3f(uGridCol, 0.14f, 0.36f, 0.21f);
            else           pUniform3f(uGridCol, 0.19f, 0.24f, 0.20f);
            pBindVertexArray(gridVao);
            glDrawArrays(GL_LINES, 0, gridVerts);
        }

        // 2. Draw all 3D vehicle/aircraft parts with true Z-buffering & textures
        glPolygonMode(GL_FRONT_AND_BACK, (mode == 3) ? GL_LINE : GL_FILL);
        pUseProgram(progModel);
        pUniform1i(uModelMode, mode);
        pUniform1i(uModelTex, 0);

        // Fallback/shaded/wire tint colors
        float hr, hg, hb, tr, tg, tb;
        if (mode == 3) {
            hr = isBlue ? 0.47f : 1.00f; hg = isBlue ? 0.81f : 0.58f; hb = isBlue ? 1.00f : 0.47f;
            tr = hr; tg = hg; tb = hb;
        } else if (!isGround) {
            hr = isBlue ? 0.52f : 0.48f; hg = isBlue ? 0.56f : 0.52f; hb = isBlue ? 0.60f : 0.50f;
            tr = hr + 0.08f; tg = hg + 0.08f; tb = hb + 0.08f;
        } else if (isBlue) {
            hr = 0.64f; hg = 0.59f; hb = 0.45f;
            tr = 0.74f; tg = 0.68f; tb = 0.51f;
        } else {
            hr = 0.44f; hg = 0.51f; hb = 0.40f;
            tr = 0.52f; tg = 0.59f; tb = 0.46f;
        }
        pUniform3f(uModelHullCol, hr, hg, hb);
        pUniform3f(uModelTurCol, tr, tg, tb);

        pActiveTexture(GL_TEXTURE0);
        for (const auto& gp : parts) {
            float modelM[16];
            if (gp.spinAxis != 0 && rotorAngle != 0.0f) {
                float tPos[16], tNeg[16], rSpin[16], tmp[16];
                Translate(tPos, gp.pivot.x, gp.pivot.y, gp.pivot.z);
                Translate(tNeg, -gp.pivot.x, -gp.pivot.y, -gp.pivot.z);
                if (gp.spinAxis == 1) RotY(rSpin, rotorAngle);
                else                  RotX(rSpin, rotorAngle * 2.2f);
                MulMat4(tmp, tPos, rSpin);
                MulMat4(modelM, tmp, tNeg);
            } else {
                Translate(modelM, 0.0f, 0.0f, 0.0f);
            }
            float mvp[16], fullModel[16];
            MulMat4(fullModel, rot, modelM);
            MulMat4(mvp, vp, modelM);
            pUniformMatrix4fv(uModelMvp, 1, GL_FALSE, mvp);
            pUniformMatrix4fv(uModelMat, 1, GL_FALSE, fullModel);

            glBindTexture(GL_TEXTURE_2D, gp.hasTex ? gp.tex : 0);
            pBindVertexArray(gp.vao);
            glDrawArrays(GL_TRIANGLES, 0, gp.vertCount);
        }

        // Restore GL state
        glPolygonMode(GL_FRONT_AND_BACK, prevPoly[0]);
        pBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
        glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
        pUseProgram(static_cast<GLuint>(prevProg));
        pBindVertexArray(static_cast<GLuint>(prevVao));
        pActiveTexture(static_cast<GLenum>(prevActTex));
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
        if (wasDepth)   glEnable(GL_DEPTH_TEST);   else glDisable(GL_DEPTH_TEST);
        if (wasCull)    glEnable(GL_CULL_FACE);    else glDisable(GL_CULL_FACE);
        if (wasBlend)   glEnable(GL_BLEND);        else glDisable(GL_BLEND);
        if (wasScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);

        return colorTex;
    }

    void shutdown() {
        if (!triedInit) return;
        clearMesh();
        if (gridVbo && pDeleteBuffers)      { pDeleteBuffers(1, &gridVbo); gridVbo = 0; }
        if (gridVao && pDeleteVertexArrays) { pDeleteVertexArrays(1, &gridVao); gridVao = 0; }
        if (progModel && pDeleteProgram)    { pDeleteProgram(progModel); progModel = 0; }
        if (progGrid && pDeleteProgram)     { pDeleteProgram(progGrid); progGrid = 0; }
        if (colorTex)                       { glDeleteTextures(1, &colorTex); colorTex = 0; }
        if (depthRbo && pDeleteRenderbuffers) { pDeleteRenderbuffers(1, &depthRbo); depthRbo = 0; }
        if (fbo && pDeleteFramebuffers)     { pDeleteFramebuffers(1, &fbo); fbo = 0; }
        ready = false;
    }
};

} // namespace launcher
