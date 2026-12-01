// src/canvas/gl/gl_renderer.cpp

// Canvas 2D context on Linux: the OpenGL ES 3.0 renderer.

#include "canvas/gl/gl_renderer.hpp"
#include "platform/linux_common.hpp"
#include "text/text_platform.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_sampling.hpp"
#include "liteui/gfx/canvas_texture.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/layout/view.hpp"

namespace liteui_canvas_gl {
bool Renderer::init() {
    if (prog_)
      return true;
    static constexpr const char *kVS = R"GLSL(#version 300 es
      layout(location = 0) in vec2 a_pos;
      layout(location = 1) in vec4 a_color;
      layout(location = 2) in vec2 a_uv;
      uniform vec2 u_size;   // canvas size in pixels
      out vec4 v_color;
      out vec2 v_uv;
      out vec2 v_pos;        // canvas pixels, for gradient evaluation
      void main() {
        v_color = a_color;
        v_uv = a_uv;
        v_pos = a_pos;
        // y is NOT flipped: canvas row 0 lands on framebuffer row 0, which
        // is texture row 0, which the window pass samples as the top.
        gl_Position = vec4(a_pos.x / u_size.x * 2.0 - 1.0,
                           a_pos.y / u_size.y * 2.0 - 1.0, 0.0, 1.0);
      }
    )GLSL";
    // One program for every paint. out = paint * v_color, where paint is 1
    // (solid), the texture sample (image) or the gradient ramp sample.
    static constexpr const char *kFS = R"GLSL(#version 300 es
      precision highp float;
      in vec4 v_color;
      in vec2 v_uv;
      in vec2 v_pos;
      uniform int u_mode;        // 0 solid, 1 image, 2 linear, 3 radial
      uniform sampler2D u_tex;   // premultiplied image
      uniform sampler2D u_ramp;  // premultiplied gradient ramp, 1 x N
      uniform mat3 u_inv;        // device pixels -> gradient (user) space
      uniform vec4 u_g;          // x0, y0, x1, y1
      uniform vec2 u_r;          // r0, r1 (radial)
      uniform int u_mask;        // 0 off, 1 mono glyph, 2 colour glyph, 3 colour glyph silhouette
      uniform sampler2D u_atlas; // 8-bit glyph coverage
      uniform sampler2D u_catlas; // premultiplied RGBA colour glyphs
      uniform int u_blend;       // 1: Multiply (needs the backdrop)
      uniform sampler2D u_backdrop; // copy of the canvas so far (Multiply)
      out vec4 o_color;
      void main() {
        vec4 s = vec4(1.0);
        if (u_mode == 1) {
          s = texture(u_tex, v_uv);
        } else if (u_mode >= 2) {
          vec2 p = (u_inv * vec3(v_pos, 1.0)).xy;
          float t = 0.0;
          bool ok = false;
          if (u_mode == 2) {
            vec2 d = u_g.zw - u_g.xy;
            float dd = dot(d, d);
            if (dd > 0.0) {
              t = dot(p - u_g.xy, d) / dd;
              ok = true;
            }
          } else {
            // Two-circle gradient: the largest s with r(s) >= 0 such that p
            // lies on the circle centre c0 + s*(c1-c0), radius r0 + s*dr.
            vec2 cd = u_g.zw - u_g.xy;
            float dr = u_r.y - u_r.x;
            vec2 pd = p - u_g.xy;
            float a = dot(cd, cd) - dr * dr;
            float b = dot(pd, cd) + u_r.x * dr;
            float c = dot(pd, pd) - u_r.x * u_r.x;
            if (abs(a) < 1e-6) {
              if (abs(b) > 1e-6) {
                t = c / (2.0 * b);
                ok = (u_r.x + t * dr >= 0.0);
              }
            } else {
              float disc = b * b - a * c;
              if (disc >= 0.0) {
                float sq = sqrt(disc);
                float s1 = (b + sq) / a, s2 = (b - sq) / a;
                float hi = max(s1, s2), lo = min(s1, s2);
                if (u_r.x + hi * dr >= 0.0) { t = hi; ok = true; }
                else if (u_r.x + lo * dr >= 0.0) { t = lo; ok = true; }
              }
            }
          }
          if (ok) {
            float n = float(textureSize(u_ramp, 0).x);
            s = texture(u_ramp, vec2((clamp(t, 0.0, 1.0) * (n - 1.0) + 0.5) / n, 0.5));
          } else {
            s = vec4(0.0);
          }
        }
        if (u_mask == 1)
          s *= texture(u_atlas, v_uv).r;
        else if (u_mask == 2)
          s = texture(u_catlas, v_uv);       // own colours: paint is ignored
        else if (u_mask == 3)
          s *= texture(u_catlas, v_uv).a;    // shadow of a colour glyph
        vec4 o = s * v_color;
        if (u_blend == 1) {
          // Multiply, premultiplied: Cs(1-ab) + Cb(1-as) + Cs*Cb. Blending is
          // set to replace, so what we output is the final pixel.
          vec4 bd = texelFetch(u_backdrop, ivec2(gl_FragCoord.xy), 0);
          o = vec4(o.rgb * (1.0 - bd.a) + bd.rgb * (1.0 - o.a) + o.rgb * bd.rgb,
                   o.a + bd.a - o.a * bd.a);
        }
        o_color = o;
      }
    )GLSL";
    GLuint vs = compile(GL_VERTEX_SHADER, kVS);
    GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, kFS) : 0;
    if (!vs || !fs) {
      if (vs)
        glDeleteShader(vs);
      return false;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
      char log[512];
      glGetProgramInfoLog(p, sizeof(log), nullptr, log);
      fprintf(stderr, "liteui canvas: program link error: %s\n", log);
      glDeleteProgram(p);
      return false;
    }
    prog_ = p;
    uSize_ = glGetUniformLocation(prog_, "u_size");
    uMode_ = glGetUniformLocation(prog_, "u_mode");
    uMask_ = glGetUniformLocation(prog_, "u_mask");
    uBlend_ = glGetUniformLocation(prog_, "u_blend");
    uInv_ = glGetUniformLocation(prog_, "u_inv");
    uG_ = glGetUniformLocation(prog_, "u_g");
    uR_ = glGetUniformLocation(prog_, "u_r");
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex_);
    {
      // Texture units: 0 = image, 1 = gradient ramp (never changes).
      GLint prevProg = 0, prevActive = 0, prevTex1 = 0;
      glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
      glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
      glUseProgram(prog_);
      glUniform1i(glGetUniformLocation(prog_, "u_tex"), 0);
      glUniform1i(glGetUniformLocation(prog_, "u_ramp"), 1);
      glUniform1i(glGetUniformLocation(prog_, "u_atlas"), 2);
      glUniform1i(glGetUniformLocation(prog_, "u_catlas"), 3);
      glUniform1i(glGetUniformLocation(prog_, "u_backdrop"), 4);
      glActiveTexture(GL_TEXTURE1);
      glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex1);
      glGenTextures(1, &ramp_);
      glBindTexture(GL_TEXTURE_2D, ramp_);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kRampSize, 1);
      // Unit 2: the glyph atlas (8-bit coverage), shared by every canvas.
      atlasSize_ = std::min<GLint>(2048, maxTex_);
      packer_.size = atlasSize_;
      GLint prevTex2 = 0;
      glActiveTexture(GL_TEXTURE2);
      glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2);
      glGenTextures(1, &atlas_);
      glBindTexture(GL_TEXTURE_2D, atlas_);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8, atlasSize_, atlasSize_);
      glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex2));
      // Unit 3: the colour glyph atlas (premultiplied RGBA), smaller since
      // colour glyphs are rare.
      colorAtlasSize_ = std::min<GLint>(1024, maxTex_);
      cpacker_.size = colorAtlasSize_;
      GLint prevTex3 = 0;
      glActiveTexture(GL_TEXTURE3);
      glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex3);
      glGenTextures(1, &colorAtlas_);
      glBindTexture(GL_TEXTURE_2D, colorAtlas_);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, colorAtlasSize_, colorAtlasSize_);
      glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex3));
      glActiveTexture(GL_TEXTURE1);
      glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex1));
      glActiveTexture(static_cast<GLenum>(prevActive));
      glUseProgram(static_cast<GLuint>(prevProg));
    }

    // Image filters, indexed by ImageFilter: [0] bilinear, [1] nearest,
    // [2] trilinear (minified draws; needs mips). All clamp to the edge. They
    // only take effect while bound to unit 0 (see setPaintTexture), and
    // creating/configuring them touches no binding, so nothing to save here.
    glGenSamplers(3, samplers_);
    for (int i = 0; i < 3; ++i) {
      const GLint minF = i == 0 ? GL_LINEAR
                         : i == 1 ? GL_NEAREST
                                  : GL_LINEAR_MIPMAP_LINEAR;
      const GLint magF = i == 1 ? GL_NEAREST : GL_LINEAR;
      glSamplerParameteri(samplers_[i], GL_TEXTURE_MIN_FILTER, minF);
      glSamplerParameteri(samplers_[i], GL_TEXTURE_MAG_FILTER, magF);
      glSamplerParameteri(samplers_[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glSamplerParameteri(samplers_[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    GLint prevVao = 0, prevBuf = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevBuf);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, kMaxVerts * sizeof(Vertex), nullptr,
                 GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<const void *>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<const void *>(2 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<const void *>(6 * sizeof(float)));
    glBindVertexArray(static_cast<GLuint>(prevVao));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevBuf));
    batch_.reserve(kMaxVerts);
    return true;
  }

void Renderer::destroy() {
    if (vbo_)
      glDeleteBuffers(1, &vbo_);
    if (vao_)
      glDeleteVertexArrays(1, &vao_);
    if (ramp_)
      glDeleteTextures(1, &ramp_);
    if (atlas_)
      glDeleteTextures(1, &atlas_);
    if (colorAtlas_)
      glDeleteTextures(1, &colorAtlas_);
    if (backdrop_)
      glDeleteTextures(1, &backdrop_);
    if (samplers_[0])
      glDeleteSamplers(3, samplers_);
    samplers_[0] = samplers_[1] = samplers_[2] = 0;
    if (prog_)
      glDeleteProgram(prog_);
    textures_.clear([](GlTex &g) {
      if (g.tex)
        glDeleteTextures(1, &g.tex);
    });
    vbo_ = vao_ = prog_ = ramp_ = atlas_ = colorAtlas_ = backdrop_ = 0;
    backdropW_ = backdropH_ = 0;
    texts_.clear();
  }

void Renderer::abandon() {
    prog_ = vao_ = vbo_ = ramp_ = atlas_ = colorAtlas_ = backdrop_ = 0;
    samplers_[0] = samplers_[1] = samplers_[2] = 0;
    backdropW_ = backdropH_ = 0;
    uSize_ = uMode_ = uInv_ = uG_ = uR_ = uMask_ = uBlend_ = -1;
    paintKind_ = PaintKind::None;
    maskMode_ = -1;
    cur_ = nullptr;
    tex_ = 0;
    trash_.clear();
    batch_.clear();
    texts_.clear();
    packer_.reset();
    cpacker_.reset();
    // The context is gone with every texture in it: forget them without
    // touching GL; the next draw rebuilds each from the CanvasTexture's CPU copy.
    textures_.clear([](GlTex &) {});
  }

void Renderer::freeTarget(const View::Computed &c) {
    GLuint v;
    if ((v = c.canvasFbo)) {
      glDeleteFramebuffers(1, &v);
      c.canvasFbo = 0;
    }
    if ((v = c.canvasMsaaFbo)) {
      glDeleteFramebuffers(1, &v);
      c.canvasMsaaFbo = 0;
    }
    if ((v = c.canvasMsaaColorRb)) {
      glDeleteRenderbuffers(1, &v);
      c.canvasMsaaColorRb = 0;
    }
    if ((v = c.canvasDsRb)) {
      glDeleteRenderbuffers(1, &v);
      c.canvasDsRb = 0;
    }
    if ((v = c.canvasTexture)) {
      glDeleteTextures(1, &v);
      c.canvasTexture = 0;
    }
  }

bool Renderer::buildTarget(const View::Computed &c, int w, int h) {
    freeTarget(c);
    GLint maxRb = 0, maxSamples = 0;
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxRb);
    glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    if (w < 1 || h < 1 || w > maxRb || h > maxRb)
      return false;
    int samples = std::min<GLint>(4, maxSamples);

    GLint prevFbo = 0, prevTex = 0;
    GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    GLfloat prevClear[4];
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, prevClear);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h); // immutable storage
    c.canvasTexture = tex;

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           tex, 0);
    c.canvasFbo = fbo;
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) ==
              GL_FRAMEBUFFER_COMPLETE;

    bool msaa = false;
    if (ok && samples >= 2) {
      GLuint mfbo = 0, mcolor = 0, mds = 0;
      glGenFramebuffers(1, &mfbo);
      glGenRenderbuffers(1, &mcolor);
      glGenRenderbuffers(1, &mds);
      glBindRenderbuffer(GL_RENDERBUFFER, mcolor);
      glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w,
                                       h);
      glBindRenderbuffer(GL_RENDERBUFFER, mds);
      glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples,
                                       GL_DEPTH24_STENCIL8, w, h);
      glBindFramebuffer(GL_FRAMEBUFFER, mfbo);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                GL_RENDERBUFFER, mcolor);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                                GL_RENDERBUFFER, mds);
      if (glCheckFramebufferStatus(GL_FRAMEBUFFER) ==
          GL_FRAMEBUFFER_COMPLETE) {
        c.canvasMsaaFbo = mfbo;
        c.canvasMsaaColorRb = mcolor;
        c.canvasDsRb = mds;
        msaa = true;
      } else {
        glDeleteFramebuffers(1, &mfbo);
        glDeleteRenderbuffers(1, &mcolor);
        glDeleteRenderbuffers(1, &mds);
      }
    }
    if (ok && !msaa) {
      GLuint ds = 0;
      glGenRenderbuffers(1, &ds);
      glBindRenderbuffer(GL_RENDERBUFFER, ds);
      glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                                GL_RENDERBUFFER, ds);
      c.canvasDsRb = ds;
      ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    if (ok) {
      // New storage has undefined contents: start transparent so a canvas
      // without an onPaint shows nothing instead of garbage.
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glDisable(GL_SCISSOR_TEST);
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glClearColor(prevClear[0], prevClear[1], prevClear[2], prevClear[3]);
    if (prevScissor)
      glEnable(GL_SCISSOR_TEST);
    if (!ok)
      freeTarget(c);
    return ok;
  }

void Renderer::begin(const View::Computed &c, int w, int h,
             const liteui_canvas_damage::DeviceRect *damage) {
    saved_.scissor = glIsEnabled(GL_SCISSOR_TEST);
    saved_.blend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &saved_.fbo);
    glGetIntegerv(GL_VIEWPORT, saved_.viewport);
    glGetIntegerv(GL_SCISSOR_BOX, saved_.scissorBox);
    glGetIntegerv(GL_CURRENT_PROGRAM, &saved_.program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &saved_.vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &saved_.arrayBuf);
    glGetIntegerv(GL_BLEND_SRC_RGB, &saved_.srcRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &saved_.dstRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &saved_.srcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &saved_.dstA);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, saved_.clear);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &saved_.activeTex);
    glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_.tex1);
    glBindTexture(GL_TEXTURE_2D, ramp_);
    glActiveTexture(GL_TEXTURE2);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_.tex2);
    glBindTexture(GL_TEXTURE_2D, atlas_);
    glActiveTexture(GL_TEXTURE3);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_.tex3);
    glBindTexture(GL_TEXTURE_2D, colorAtlas_);
    glActiveTexture(GL_TEXTURE4);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_.tex4);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_.tex0);
    glGetIntegerv(GL_SAMPLER_BINDING, &saved_.sampler0); // unit 0 is active
    cur_ = &c;

    w_ = w;
    h_ = h;
    batch_.clear();
    textures_.sweep([this](GlTex &g) { // Textures destroyed since last pass
      if (g.tex)
        deferDelete(g.tex);
    });
    glBindFramebuffer(GL_FRAMEBUFFER,
                      c.canvasMsaaFbo ? c.canvasMsaaFbo : c.canvasFbo);
    glViewport(0, 0, w, h);
    partial_ = damage && !damage->empty();
    if (partial_) {
      damage_ = *damage;
      glEnable(GL_SCISSOR_TEST);
      glScissor(damage_.x0, damage_.y0, damage_.width(), damage_.height());
    } else {
      glDisable(GL_SCISSOR_TEST);
    }
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilMask(0xFF); // so the clear below also wipes the stencil
    mode_ = Mode::Off;
    level_ = 0;
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_BLEND);
    glUseProgram(prog_);
    glUniform2f(uSize_, static_cast<float>(w), static_cast<float>(h));
    glBindVertexArray(vao_);
    op_ = CompositeOp::SourceOver;
    applyBlend(op_);
    glUniform1i(uBlend_, 0);
    paintKind_ = PaintKind::None;
    setPaintSolid();
    maskMode_ = -1; // force the uniform to be written
    setMask(0);
  }

void Renderer::end(const View::Computed &c) {
    flush();
    if (!trash_.empty()) { // textures retired during this pass (safe now)
      glDeleteTextures(static_cast<GLsizei>(trash_.size()), trash_.data());
      trash_.clear();
    }
    if (c.canvasMsaaFbo) {
      // Resolve only what was repainted (same box on both sides, as
      // multisample resolves require); the rest of the resolved texture is
      // still what the previous pass produced.
      const int bx0 = partial_ ? damage_.x0 : 0;
      const int by0 = partial_ ? damage_.y0 : 0;
      const int bx1 = partial_ ? damage_.x1 : w_;
      const int by1 = partial_ ? damage_.y1 : h_;
      glBindFramebuffer(GL_READ_FRAMEBUFFER, c.canvasMsaaFbo);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, c.canvasFbo);
      glBlitFramebuffer(bx0, by0, bx1, by1, bx0, by0, bx1, by1,
                        GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    partial_ = false;
    // The window renderer never uses stencil or colour masks; leave them in
    // their defaults.
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilMask(0xFF);
    cur_ = nullptr;
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(saved_.tex4));
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(saved_.tex3));
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(saved_.tex2));
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(saved_.tex1));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(saved_.tex0));
    // Our image sampler must not leak into the window renderer's draws: a
    // bound sampler overrides the texture's own filter on that unit.
    glBindSampler(0, static_cast<GLuint>(saved_.sampler0));
    glActiveTexture(static_cast<GLenum>(saved_.activeTex));
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(saved_.fbo));
    glViewport(saved_.viewport[0], saved_.viewport[1], saved_.viewport[2],
               saved_.viewport[3]);
    glUseProgram(static_cast<GLuint>(saved_.program));
    glBindVertexArray(static_cast<GLuint>(saved_.vao));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(saved_.arrayBuf));
    glBlendFuncSeparate(static_cast<GLenum>(saved_.srcRgb),
                        static_cast<GLenum>(saved_.dstRgb),
                        static_cast<GLenum>(saved_.srcA),
                        static_cast<GLenum>(saved_.dstA));
    glClearColor(saved_.clear[0], saved_.clear[1], saved_.clear[2],
                 saved_.clear[3]);
    if (saved_.blend)
      glEnable(GL_BLEND);
    else
      glDisable(GL_BLEND);
    glScissor(saved_.scissorBox[0], saved_.scissorBox[1], saved_.scissorBox[2],
              saved_.scissorBox[3]);
    if (saved_.scissor)
      glEnable(GL_SCISSOR_TEST);
    else
      glDisable(GL_SCISSOR_TEST);
  }

void Renderer::draw(const Vertex *v, size_t n) {
    while (n > 0) {
      size_t room = kMaxVerts - batch_.size();
      room -= room % 3;
      if (room == 0) {
        flush();
        continue;
      }
      size_t take = std::min(n, room);
      batch_.insert(batch_.end(), v, v + take);
      v += take;
      n -= take;
      // Multiply reads the canvas back per draw call, so every shape must be
      // its own call or later shapes would not see earlier ones.
      if (op_ == CompositeOp::Multiply && writesColor(mode_))
        flush();
    }
  }

void Renderer::setMode(Mode m, int level) {
    // ClipTest at level 0 is the same state as Off.
    if (m == Mode::ClipTest && level == 0)
      m = Mode::Off;
    if (m == mode_ && level == level_)
      return;
    flush();
    mode_ = m;
    level_ = level;
    const GLint ref = static_cast<GLint>(level) << 4;
    switch (m) {
    case Mode::Off:
      glDisable(GL_STENCIL_TEST);
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      break;
    case Mode::ClipTest:
      glEnable(GL_STENCIL_TEST);
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      glStencilMask(0x00);
      glStencilFunc(GL_EQUAL, ref, 0xF0);
      glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
      break;
    case Mode::CountWinding:
    case Mode::CountEvenOdd:
    case Mode::CountUnion: {
      glEnable(GL_STENCIL_TEST);
      glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
      glStencilMask(0x0F);
      // Only touch pixels inside the clip. For the union mode the reference
      // value's low nibble (1) is what REPLACE writes, while the compare mask
      // 0xF0 ignores it.
      glStencilFunc(GL_EQUAL, m == Mode::CountUnion ? (ref | 1) : ref, 0xF0);
      GLenum front = GL_INCR_WRAP, back = GL_INCR_WRAP;
      if (m == Mode::CountWinding)
        back = GL_DECR_WRAP;
      else if (m == Mode::CountEvenOdd)
        front = back = GL_INVERT;
      else // CountUnion: set a flag; never counts, so it can never wrap
        front = back = GL_REPLACE;
      glStencilOpSeparate(GL_FRONT, GL_KEEP, GL_KEEP, front);
      glStencilOpSeparate(GL_BACK, GL_KEEP, GL_KEEP, back);
      break;
    }
    case Mode::CoverFill:
      glEnable(GL_STENCIL_TEST);
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      glStencilMask(0x0F);
      glStencilFunc(GL_NOTEQUAL, 0, 0x0F);
      glStencilOp(GL_KEEP, GL_ZERO, GL_ZERO);
      break;
    case Mode::CoverClip:
      glEnable(GL_STENCIL_TEST);
      glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
      glStencilMask(0xFF);
      // Test looks at the scratch nibble only (ref's low nibble is 0);
      // REPLACE then writes the whole byte: new level, scratch cleared.
      glStencilFunc(GL_NOTEQUAL, (level + 1) << 4, 0x0F);
      glStencilOp(GL_KEEP, GL_REPLACE, GL_REPLACE);
      break;
    case Mode::ReduceClip:
      glEnable(GL_STENCIL_TEST);
      glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
      glStencilMask(0xFF);
      glStencilFunc(GL_LESS, ref, 0xF0); // level bits > `level`
      glStencilOp(GL_KEEP, GL_REPLACE, GL_REPLACE);
      break;
    }
  }

void Renderer::setPaintSolid() {
    if (paintKind_ == PaintKind::Solid)
      return;
    flush();
    paintKind_ = PaintKind::Solid;
    glUniform1i(uMode_, 0);
  }

void Renderer::setPaintTexture(GLuint tex,
                       liteui_canvas_sampling::ImageFilter filter) {
    if (paintKind_ == PaintKind::Texture && tex_ == tex && filter_ == filter)
      return;
    flush();
    paintKind_ = PaintKind::Texture;
    tex_ = tex;
    filter_ = filter;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindSampler(0, samplers_[static_cast<int>(filter)]);
    glUniform1i(uMode_, 1);
  }

void Renderer::generateMipmaps(GLuint tex) {
    flush();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glGenerateMipmap(GL_TEXTURE_2D);
    paintKind_ = PaintKind::None; // unit 0's binding changed under us
  }

void Renderer::setPaintGradient(const CanvasGradient &g, const float inv[9]) {
    if (paintKind_ == PaintKind::Gradient && sameGradient(g, inv))
      return;
    flush();
    paintKind_ = PaintKind::Gradient;
    grad_ = g;
    std::copy(inv, inv + 9, inv_);
    rampBuf_.resize(static_cast<size_t>(kRampSize) * 4);
    buildRamp(g, rampBuf_.data());
    glActiveTexture(GL_TEXTURE1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kRampSize, 1, GL_RGBA,
                    GL_UNSIGNED_BYTE, rampBuf_.data());
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(uMode_, g.kind == CanvasGradient::Kind::Linear ? 2 : 3);
    glUniformMatrix3fv(uInv_, 1, GL_FALSE, inv);
    glUniform4f(uG_, g.x0, g.y0, g.x1, g.y1);
    glUniform2f(uR_, g.r0, g.r1);
  }

GLuint Renderer::textureFor(const std::shared_ptr<CanvasTexture> &t, bool wantMips) {
    if (!t)
      return 0;
    textures_.sweep([this](GlTex &g) {
      if (g.tex)
        deferDelete(g.tex);
    });
    if (t->width() > maxTex_ || t->height() > maxTex_)
      return 0;
    bool changed = false;
    auto *e = textures_.sync(
        t,
        [this](const CanvasTexture &tx, const CanvasTexture::Patch &full, GlTex &out) {
          flush(); // binding a texture below must not affect queued draws
          GLuint g = 0;
          glGenTextures(1, &g);
          if (!g)
            return false;
          glActiveTexture(GL_TEXTURE0);
          glBindTexture(GL_TEXTURE_2D, g);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
          glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
          glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tx.width(), tx.height(), 0,
                       GL_RGBA, GL_UNSIGNED_BYTE, full.px.data());
          paintKind_ = PaintKind::None; // unit 0's binding changed under us
          out.tex = g;
          out.mips = false;
          return true;
        },
        [this](GlTex &g, const CanvasTexture::Patch &p) {
          flush();
          glActiveTexture(GL_TEXTURE0);
          glBindTexture(GL_TEXTURE_2D, g.tex);
          glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
          glTexSubImage2D(GL_TEXTURE_2D, 0, p.x, p.y, p.w, p.h, GL_RGBA,
                          GL_UNSIGNED_BYTE, p.px.data());
          paintKind_ = PaintKind::None;
          g.mips = false; // level 0 changed: the chain is stale
        },
        &changed);
    if (!e)
      return 0;
    if (wantMips && !e->handle.mips) {
      generateMipmaps(e->handle.tex);
      e->handle.mips = true;
    }
    return e->handle.tex;
  }

GLuint Renderer::uploadImage(const CanvasImage &img) {
    if (img.width <= 0 || img.height <= 0 || img.width > maxTex_ ||
        img.height > maxTex_ ||
        img.pixels.size() < static_cast<size_t>(img.width) * img.height * 4)
      return 0;
    flush(); // binding a texture below must not affect queued draws
    premultiplyImage(img, upBuf_);
    GLuint t = 0;
    glGenTextures(1, &t);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width, img.height, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, upBuf_.data());
    paintKind_ = PaintKind::None; // unit 0's binding changed under us
    return t;
  }

void Renderer::readback(const View::Computed &c, int x, int y, int w, int h,
                uint8_t *dst) {
    flush();
    if (c.canvasMsaaFbo) {
      glBindFramebuffer(GL_READ_FRAMEBUFFER, c.canvasMsaaFbo);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, c.canvasFbo);
      glBlitFramebuffer(x, y, x + w, y + h, x, y, x + w, y + h,
                        GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, c.canvasFbo);
    glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, dst);
    // Back to drawing into the node's draw target.
    glBindFramebuffer(GL_FRAMEBUFFER,
                      c.canvasMsaaFbo ? c.canvasMsaaFbo : c.canvasFbo);
  }

void Renderer::setMask(int mode) {
    if (mode == maskMode_)
      return;
    flush();
    maskMode_ = mode;
    glUniform1i(uMask_, mode);
  }

bool Renderer::findText(const std::string &key, TextEntry &out) const {
    auto it = texts_.find(key);
    if (it == texts_.end())
      return false;
    out = it->second;
    return true;
  }

bool Renderer::addText(const std::string &key, const RasterText &rt, TextEntry &out) {
    TextEntry e;
    e.color = rt.color;
    e.w = rt.w;
    e.h = rt.h;
    e.offX = rt.offX;
    e.offY = rt.offY;
    e.advance = rt.advance;
    e.height = rt.height;
    e.baseline = rt.baseline;
    if (texts_.size() > 8192) { // bound the map even for ink-less strings
      flush();
      resetAtlas();
    }
    if (rt.w > 0 && rt.h > 0) {
      ShelfPacker &pk = rt.color ? cpacker_ : packer_;
      int x = 0, y = 0;
      if (!pk.allocate(rt.w, rt.h, x, y)) {
        flush();
        resetAtlas();
        if (!pk.allocate(rt.w, rt.h, x, y))
          return false;
      }
      glPixelStorei(GL_UNPACK_ALIGNMENT, rt.color ? 4 : 1);
      if (rt.color) {
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, colorAtlas_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, rt.w, rt.h, GL_RGBA,
                        GL_UNSIGNED_BYTE, rt.rgba.data());
      } else {
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, atlas_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, rt.w, rt.h, GL_RED,
                        GL_UNSIGNED_BYTE, rt.a8.data());
      }
      glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
      glActiveTexture(GL_TEXTURE0);
      const float inv = 1.0f / static_cast<float>(rt.color ? colorAtlasSize_
                                                           : atlasSize_);
      e.u0 = x * inv;
      e.v0 = y * inv;
      e.u1 = (x + rt.w) * inv;
      e.v1 = (y + rt.h) * inv;
    }
    texts_[key] = e;
    out = e;
    return true;
  }

void Renderer::reduceClip(int level) {
    setMode(Mode::ReduceClip, level);
    const float W = static_cast<float>(w_), H = static_cast<float>(h_);
    const Vertex q[6] = {{0, 0, 0, 0, 0, 0}, {W, 0, 0, 0, 0, 0},
                         {W, H, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0},
                         {W, H, 0, 0, 0, 0}, {0, H, 0, 0, 0, 0}};
    draw(q, 6);
  }

void Renderer::setBlend(CompositeOp op) {
    if (op == op_)
      return;
    flush();
    op_ = op;
    applyBlend(op);
    glUniform1i(uBlend_, op == CompositeOp::Multiply ? 1 : 0);
  }

void Renderer::flush() {
    if (batch_.empty())
      return;
    if (op_ == CompositeOp::Multiply && writesColor(mode_))
      captureBackdrop();
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    // Re-specifying the whole store ("orphaning") lets the driver hand us
    // fresh memory instead of stalling on the previous frame's draw.
    glBufferData(GL_ARRAY_BUFFER, kMaxVerts * sizeof(Vertex), nullptr,
                 GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0,
                    static_cast<GLsizeiptr>(batch_.size() * sizeof(Vertex)),
                    batch_.data());
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(batch_.size()));
    batch_.clear();
  }

void Renderer::captureBackdrop() {
    if (!cur_)
      return;
    const View::Computed &c = *cur_;
    if (!backdrop_ || backdropW_ != w_ || backdropH_ != h_) {
      if (backdrop_)
        glDeleteTextures(1, &backdrop_);
      glGenTextures(1, &backdrop_);
      glActiveTexture(GL_TEXTURE4);
      glBindTexture(GL_TEXTURE_2D, backdrop_);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w_, h_);
      backdropW_ = w_;
      backdropH_ = h_;
    }
    if (c.canvasMsaaFbo) {
      glBindFramebuffer(GL_READ_FRAMEBUFFER, c.canvasMsaaFbo);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, c.canvasFbo);
      glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT,
                        GL_NEAREST);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, c.canvasFbo);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, backdrop_);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w_, h_);
    glActiveTexture(GL_TEXTURE0);
    // Back to drawing into the node's draw target (read + draw).
    glBindFramebuffer(GL_FRAMEBUFFER,
                      c.canvasMsaaFbo ? c.canvasMsaaFbo : c.canvasFbo);
  }

GLuint Renderer::compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      char log[512];
      glGetShaderInfoLog(s, sizeof(log), nullptr, log);
      fprintf(stderr, "liteui canvas: shader compile error: %s\n", log);
      glDeleteShader(s);
      return 0;
    }
    return s;
  }

GLenum Renderer::glFactor(BlendFactor f) {
    switch (f) {
    case BlendFactor::Zero:
      return GL_ZERO;
    case BlendFactor::One:
      return GL_ONE;
    case BlendFactor::SrcAlpha:
      return GL_SRC_ALPHA;
    case BlendFactor::OneMinusSrcAlpha:
      return GL_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstAlpha:
      return GL_DST_ALPHA;
    case BlendFactor::OneMinusDstAlpha:
      return GL_ONE_MINUS_DST_ALPHA;
    case BlendFactor::DstColor:
      return GL_DST_COLOR;
    case BlendFactor::OneMinusDstColor:
      return GL_ONE_MINUS_DST_COLOR;
    }
    return GL_ONE;
  }

bool Renderer::sameGradient(const CanvasGradient &g, const float inv[9]) const {
    if (g.kind != grad_.kind || g.x0 != grad_.x0 || g.y0 != grad_.y0 ||
        g.x1 != grad_.x1 || g.y1 != grad_.y1 || g.r0 != grad_.r0 ||
        g.r1 != grad_.r1 || g.stops.size() != grad_.stops.size())
      return false;
    for (int i = 0; i < 9; ++i)
      if (inv[i] != inv_[i])
        return false;
    for (size_t i = 0; i < g.stops.size(); ++i) {
      const auto &a = g.stops[i], &c = grad_.stops[i];
      if (a.offset != c.offset || a.color.r != c.color.r ||
          a.color.g != c.color.g || a.color.b != c.color.b ||
          a.color.a != c.color.a)
        return false;
    }
    return true;
  }
} // namespace liteui_canvas_gl
