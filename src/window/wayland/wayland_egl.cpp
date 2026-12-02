// window/wayland/wayland_egl.cpp
//
// LiteUIImpl, Wayland backend: EGL context and the OpenGL ES renderer.

#include "window/window_impl.hpp"

GLuint LiteUIImpl::compileShader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      char log[512];
      glGetShaderInfoLog(s, sizeof(log), nullptr, log);
      fprintf(stderr, "shader compile error: %s\n", log);
      throw std::runtime_error("GLSL shader compile failed");
    }
    return s;
  }

GLuint LiteUIImpl::linkProgram(const char *vs, const char *fs) {
    GLuint v = compileShader(GL_VERTEX_SHADER, vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
      char log[512];
      glGetProgramInfoLog(p, sizeof(log), nullptr, log);
      fprintf(stderr, "program link error: %s\n", log);
      throw std::runtime_error("GLSL program link failed");
    }
    return p;
  }

void LiteUIImpl::createEglContext() {
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    eglContext_ =
        eglCreateContext(eglDisplay_, eglConfig_, EGL_NO_CONTEXT, ctxAttribs);
    if (eglContext_ == EGL_NO_CONTEXT)
      throw std::runtime_error(
          "eglCreateContext failed: liteui needs an OpenGL ES 3.0 capable "
          "EGL driver");
  }

void LiteUIImpl::makeContextCurrent() {
    if (!eglMakeCurrent(eglDisplay_, eglSurface_, eglSurface_, eglContext_))
      throw std::runtime_error("eglMakeCurrent failed");
    // Belt and braces: some drivers hand back a lower-version context than
    // asked for. Fail here with a clear message rather than later with a
    // missing-entry-point crash inside the Canvas renderer.
    GLint glMajor = 0, glMinor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &glMajor);
    glGetIntegerv(GL_MINOR_VERSION, &glMinor);
    if (glMajor < 3) {
      const char *ver = reinterpret_cast<const char *>(glGetString(GL_VERSION));
      fprintf(stderr, "liteui: got GL \"%s\", need OpenGL ES 3.0+\n",
              ver ? ver : "?");
      throw std::runtime_error("OpenGL ES 3.0 context unavailable");
    }
    eglSwapInterval(eglDisplay_,
                    1); // vsync — avoids tearing during scroll drags
  }

void LiteUIImpl::createGlResources() {
    rectProgram_ = linkProgram(kRectVS, kRectFS);
    rectAPos_ = glGetAttribLocation(rectProgram_, "a_pos");
    rectUPos_ = glGetUniformLocation(rectProgram_, "u_rectPos");
    rectUSize_ = glGetUniformLocation(rectProgram_, "u_rectSize");
    rectUScreen_ = glGetUniformLocation(rectProgram_, "u_screen");
    rectURadius_ = glGetUniformLocation(rectProgram_, "u_radius");
    rectUColor_ = glGetUniformLocation(rectProgram_, "u_color");

    flatProgram_ = linkProgram(kFlatVS, kFlatFS);
    flatAPos_ = glGetAttribLocation(flatProgram_, "a_pos");
    flatUScreen_ = glGetUniformLocation(flatProgram_, "u_screen");
    flatUColor_ = glGetUniformLocation(flatProgram_, "u_color");

    texProgram_ = linkProgram(kTexVS, kTexFS);
    texAPos_ = glGetAttribLocation(texProgram_, "a_pos");
    texUPos_ = glGetUniformLocation(texProgram_, "u_pos");
    texUSize_ = glGetUniformLocation(texProgram_, "u_size");
    texUScreen_ = glGetUniformLocation(texProgram_, "u_screen");
    texUTex_ = glGetUniformLocation(texProgram_, "u_tex");
    texUColor_ = glGetUniformLocation(texProgram_, "u_color");

    canvasProgram_ = linkProgram(kTexVS, kCanvasRgbaFS);
    canvasAPos_ = glGetAttribLocation(canvasProgram_, "a_pos");
    canvasUPos_ = glGetUniformLocation(canvasProgram_, "u_pos");
    canvasUSize_ = glGetUniformLocation(canvasProgram_, "u_size");
    canvasUScreen_ = glGetUniformLocation(canvasProgram_, "u_screen");
    canvasUTex_ = glGetUniformLocation(canvasProgram_, "u_tex");

    static const float kUnitQuad[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glGenBuffers(1, &quadVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kUnitQuad), kUnitQuad, GL_STATIC_DRAW);
    glGenBuffers(1, &flatVbo_); // contents supplied per-draw in drawLine()

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST); // ClipRect maps straight onto glScissor
    if (!canvasGl_.init())
      throw std::runtime_error("liteui: GL canvas renderer failed to start");
  }

void LiteUIImpl::Computed_forget(const View::Computed &c) {
    c.textTexture = 0;
    c.canvasTexture = 0;
    c.canvasFbo = 0;
    c.canvasMsaaFbo = 0;
    c.canvasMsaaColorRb = 0;
    c.canvasDsRb = 0;
    c.cachedImageTexture = 0;
    c.cachedImageMips = false;
    c.cachedImagePixels = nullptr; // the cached upload is gone
    c.canvasNeedsRedraw = true;    // contents were GPU-only: repaint them
    c.canvasFullRepaint = true;    // ... all of them
    c.canvasBuiltForWidth = c.canvasBuiltForHeight = -1.0f;
  }

void LiteUIImpl::recoverFromContextLoss() {
    if (recoveringContext_)
      return;
    if (++contextLossStreak_ > 3) {
      fprintf(stderr, "liteui: GL context keeps getting lost; giving up\n");
      eglReady_ = false;
      return;
    }
    recoveringContext_ = true;
    fprintf(stderr, "liteui: GL context lost, recreating it\n");
    eglReady_ = false;
    eglMakeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (eglContext_ != EGL_NO_CONTEXT) {
      eglDestroyContext(eglDisplay_, eglContext_);
      eglContext_ = EGL_NO_CONTEXT;
    }
    if (hasRoot_)
      forgetGlHandles(root_);
    rectProgram_ = flatProgram_ = texProgram_ = canvasProgram_ = 0;
    quadVbo_ = flatVbo_ = 0;
    canvasGl_.abandon();
    try {
      createEglContext();
      makeContextCurrent();
      createGlResources();
      eglReady_ = true;
    } catch (const std::exception &e) {
      fprintf(stderr, "liteui: could not recover from GL context loss: %s\n",
              e.what());
    }
    recoveringContext_ = false;
    if (eglReady_)
      redraw(); // repaint immediately with the new context
  }

void LiteUIImpl::initEgl() {
    // eglGetDisplay() can't reliably tell "this pointer is a wl_display*"
    // apart from other native display types on multi-platform Mesa
    // builds — on some setups it silently falls back to the generic
    // "device" platform, which tries to open a DRM fd (fails with -1)
    // and then falls further back to a broken software/zink path. Asking
    // for EGL_PLATFORM_WAYLAND_KHR explicitly removes the guesswork.
    PFNEGLGETPLATFORMDISPLAYEXTPROC eglGetPlatformDisplayEXT =
        reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (eglGetPlatformDisplayEXT) {
      eglDisplay_ =
          eglGetPlatformDisplayEXT(EGL_PLATFORM_WAYLAND_EXT, display_, nullptr);
    } else {
      eglDisplay_ =
          eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(display_));
    }
    if (eglDisplay_ == EGL_NO_DISPLAY)
      throw std::runtime_error("eglGetDisplay failed");
    EGLint major, minor;
    if (!eglInitialize(eglDisplay_, &major, &minor))
      throw std::runtime_error("eglInitialize failed");
    eglBindAPI(EGL_OPENGL_ES_API);

    // The Canvas backend needs OpenGL ES 3.0 (VAOs, multisampled
    // renderbuffers, glBlitFramebuffer, PBO readback, R8 textures). EGL 1.5
    // names the bit EGL_OPENGL_ES3_BIT; older headers only have the KHR
    // spelling, which has the same value.
#ifndef EGL_OPENGL_ES3_BIT
#define EGL_OPENGL_ES3_BIT 0x00000040
#endif

    const EGLint cfgAttribs[] = {EGL_SURFACE_TYPE,
                                 EGL_WINDOW_BIT,
                                 EGL_RENDERABLE_TYPE,
                                 EGL_OPENGL_ES3_BIT,
                                 EGL_RED_SIZE,
                                 8,
                                 EGL_GREEN_SIZE,
                                 8,
                                 EGL_BLUE_SIZE,
                                 8,
                                 EGL_ALPHA_SIZE,
                                 0,
                                 EGL_NONE};
    EGLint numConfigs = 0;
    if (!eglChooseConfig(eglDisplay_, cfgAttribs, &eglConfig_, 1,
                         &numConfigs) ||
        numConfigs < 1)
      throw std::runtime_error("eglChooseConfig failed");

    createEglContext();

    eglWindow_ = wl_egl_window_create(surface_, bufferW(), bufferH());
    if (!eglWindow_)
      throw std::runtime_error("wl_egl_window_create failed");
    applyScaleGeometry();

    eglSurface_ = eglCreateWindowSurface(
        eglDisplay_, eglConfig_,
        reinterpret_cast<EGLNativeWindowType>(eglWindow_), nullptr);
    if (eglSurface_ == EGL_NO_SURFACE)
      throw std::runtime_error("eglCreateWindowSurface failed");

    makeContextCurrent();

    // Tell the compositor this whole surface is opaque, so it can skip
    // blending against the desktop entirely rather than relying solely on
    // the alpha-less EGL config above. INT32_MAX as the region size is the
    // standard "cover the whole surface regardless of actual dimensions"
    // idiom — Wayland clips it to the surface's real bounds internally.
    wl_region *opaque = wl_compositor_create_region(compositor_);
    wl_region_add(opaque, 0, 0, INT32_MAX, INT32_MAX);
    wl_surface_set_opaque_region(surface_, opaque);
    wl_region_destroy(opaque);

    createGlResources();

    eglReady_ = true;
    redraw();
  }

void LiteUIImpl::applyScissor(const ClipRect &clip) {
    float x0 = std::max(clip.x0, 0.0f), y0 = std::max(clip.y0, 0.0f);
    float x1 = std::min(clip.x1, static_cast<float>(width_));
    float y1 = std::min(clip.y1, static_cast<float>(height_));
    if (x1 < x0)
      x1 = x0;
    if (y1 < y0)
      y1 = y0;
    // Scissor is in device pixels: scale, expanding outwards to whole pixels
    // so a fractional edge never clips a partially covered pixel away.
    const int bw = bufferW(), bh = bufferH();
    const int px0 = std::clamp(static_cast<int>(std::floor(x0 * scale_)), 0, bw);
    const int px1 = std::clamp(static_cast<int>(std::ceil(x1 * scale_)), px0, bw);
    const int py0 = std::clamp(static_cast<int>(std::floor(y0 * scale_)), 0, bh);
    const int py1 = std::clamp(static_cast<int>(std::ceil(y1 * scale_)), py0, bh);
    glScissor(px0, bh - py1, px1 - px0, py1 - py0);
  }

void LiteUIImpl::drawRectGL(float x, float y, float w, float h, float radius, Color c,
                  const ClipRect &clip) {
    if (w <= 0 || h <= 0)
      return;
    // Snap the edges (not the origin and size separately) to whole device
    // pixels: crisp at fractional scales, and boxes that share a logical
    // edge share the same device edge, so no seams. A rect that would
    // collapse to nothing keeps at least one device pixel.
    {
      const float x1 = snapPx(x + w), y1 = snapPx(y + h);
      x = snapPx(x);
      y = snapPx(y);
      w = std::max(x1 - x, 1.0f / scale_);
      h = std::max(y1 - y, 1.0f / scale_);
    }
    applyScissor(clip);
    glUseProgram(rectProgram_);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glEnableVertexAttribArray(rectAPos_);
    glVertexAttribPointer(rectAPos_, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glUniform2f(rectUPos_, x, y);
    glUniform2f(rectUSize_, w, h);
    glUniform2f(rectUScreen_, static_cast<float>(width_),
                static_cast<float>(height_));
    glUniform1f(rectURadius_, std::max(0.0f, radius));
    glUniform4f(rectUColor_, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f,
                c.a / 255.0f);

    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

void LiteUIImpl::drawLineGL(float x0, float y0, float x1, float y1, Color c,
                  float thickness) {
    float dx = x1 - x0, dy = y1 - y0;
    float len = std::sqrt(dx * dx + dy * dy);
    float nx = len > 0.0001f ? -dy / len : 1.0f;
    float ny = len > 0.0001f ? dx / len : 0.0f;
    float hw = thickness / 2.0f;
    const float verts[8] = {x0 + nx * hw, y0 + ny * hw, x0 - nx * hw,
                            y0 - ny * hw, x1 + nx * hw, y1 + ny * hw,
                            x1 - nx * hw, y1 - ny * hw};
    applyScissor(ClipRect{}); // lines are never clipped
    glUseProgram(flatProgram_);
    glBindBuffer(GL_ARRAY_BUFFER, flatVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(flatAPos_);
    glVertexAttribPointer(flatAPos_, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glUniform2f(flatUScreen_, static_cast<float>(width_),
                static_cast<float>(height_));
    glUniform4f(flatUColor_, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

void LiteUIImpl::fillRoundedRect(int x0, int y0, int w, int h, int radius, uint8_t r,
                       uint8_t g, uint8_t b, const ClipRect &clip) {
    radius = std::max(0, std::min({radius, w / 2, h / 2}));
    drawRectGL(static_cast<float>(x0), static_cast<float>(y0),
               static_cast<float>(w), static_cast<float>(h),
               static_cast<float>(radius), {r, g, b}, clip);
  }

void LiteUIImpl::ensureTextTexture(const View &v) {
    const std::string &text = resolveDynamic(v.text, v.computed.resolvedText);
    float fontSize =
        resolveDynamic(v.textStyle.fontSize, v.computed.resolvedFontSize);
    FontWeight fontWeight =
        resolveDynamic(v.textStyle.fontWeight, v.computed.resolvedFontWeight);
    FontStyle fontStyleVal =
        resolveDynamic(v.textStyle.fontStyle, v.computed.resolvedFontStyle);
    if (v.computed.textTexture &&
        v.computed.textTextureBuiltForWidth == v.computed.w &&
        v.computed.textTextureBuiltForText == text &&
        v.computed.textTextureBuiltForFontSize == fontSize &&
        v.computed.textTextureBuiltForFontWeight == fontWeight &&
        v.computed.textTextureBuiltForFontStyle == fontStyleVal)
      return;
    if (v.computed.textTexture) {
      glDeleteTextures(1, &v.computed.textTexture);
      v.computed.textTexture = 0;
    }
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    int innerW =
        std::max(1, static_cast<int>(v.computed.w - pad.left - pad.right));
    int innerH =
        std::max(1, static_cast<int>(v.computed.h - pad.top - pad.bottom));

    // Rasterize at device resolution: the surface is pw x ph pixels but
    // carries a device scale, so the layout below still works in logical
    // units (innerW wide) and Pango renders/hints for the real pixel grid.
    const int pw = deviceDim(innerW), ph = deviceDim(innerH);
    cairo_surface_t *surf =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    cairo_surface_set_device_scale(surf, scale_, scale_);
    cairo_t *cr = cairo_create(surf);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_source_rgba(
        cr, 1, 1, 1,
        1); // color is applied later via u_color; only alpha matters
    PangoLayout *layout =
        liteui_text::makeLayout(text, v.textStyle, fontSize, fontWeight,
                                fontStyleVal, static_cast<float>(innerW), cr);
    pango_cairo_update_layout(cr, layout);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
    cairo_surface_flush(surf);

    unsigned char *data = cairo_image_surface_get_data(surf);
    int stride = cairo_image_surface_get_stride(surf);

    // GLES2 core has neither GL_UNPACK_ROW_LENGTH (GLES3+/desktop only)
    // nor a guaranteed GL_BGRA_EXT, so uploading cairo's native ARGB32
    // buffer directly isn't portable here. The fragment shader (kTexFS)
    // only ever reads this texture's alpha channel anyway — color comes
    // from u_color — so there's no need to upload color data at all:
    // extract just the alpha byte of each pixel into a tightly packed
    // buffer and upload that as a single-channel GL_ALPHA texture.
    // Cairo's ARGB32 stores alpha in the high byte of each native-endian
    // 32-bit pixel, which on the little-endian platforms this file
    // targets is byte offset 3.
    std::vector<unsigned char> alpha(static_cast<size_t>(pw) * ph);
    for (int row = 0; row < ph; ++row) {
      const unsigned char *src = data + row * stride;
      unsigned char *dst = alpha.data() + row * pw;
      for (int col = 0; col < pw; ++col)
        dst[col] = src[col * 4 + 3];
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // Our `alpha` buffer is tightly packed at 1 byte/pixel with no row
    // padding, but GL's default GL_UNPACK_ALIGNMENT is 4 — it would
    // otherwise assume each row starts on a 4-byte boundary and skip
    // "padding" bytes that don't actually exist, shearing the image
    // into diagonal noise whenever innerW isn't a multiple of 4 (which
    // is almost always, for arbitrary text widths).
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, pw, ph, 0, GL_ALPHA,
                 GL_UNSIGNED_BYTE, alpha.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT,
                  4); // restore GL's default for other uploads

    cairo_destroy(cr);
    cairo_surface_destroy(surf);

    v.computed.textTexture = tex;
    v.computed.textTexW = pw; // device pixels
    v.computed.textTexH = ph;
    v.computed.textTextureBuiltForWidth = v.computed.w;
    v.computed.textTextureBuiltForText = text;
    v.computed.textTextureBuiltForFontSize = fontSize;
    v.computed.textTextureBuiltForFontWeight = fontWeight;
    v.computed.textTextureBuiltForFontStyle = fontStyleVal;
  }

void LiteUIImpl::drawTextTexture(const View &v, const ClipRect &clip) {
    ensureTextTexture(v);
    if (!v.computed.textTexture)
      return;
    applyScissor(clip);
    glUseProgram(texProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, v.computed.textTexture);
    glUniform1i(texUTex_, 0);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glEnableVertexAttribArray(texAPos_);
    glVertexAttribPointer(texAPos_, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float x = snapPx(v.computed.x + pad.left);
    float y = snapPx(v.computed.y + pad.top);
    glUniform2f(texUPos_, x, y);
    // The texture is in device pixels; draw it at its logical size.
    glUniform2f(texUSize_, static_cast<float>(v.computed.textTexW) / scale_,
                static_cast<float>(v.computed.textTexH) / scale_);
    glUniform2f(texUScreen_, static_cast<float>(width_),
                static_cast<float>(height_));
    const Color &c =
        resolveDynamic(v.textStyle.color, v.computed.resolvedTextColor);
    glUniform4f(texUColor_, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f,
                c.a / 255.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

void LiteUIImpl::ensureCanvasTargetGl(const View &v) {
    if (!canvasGl_.ready())
      return;
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float innerW = std::max(1.0f, v.computed.w - pad.left - pad.right);
    float innerH = std::max(1.0f, v.computed.h - pad.top - pad.bottom);
    int iw = std::max(1, static_cast<int>(innerW));
    int ih = std::max(1, static_cast<int>(innerH));
    const int pw = deviceDimF(innerW), ph = deviceDimF(innerH); // device px
    bool resized = !v.computed.canvasTexture ||
                   v.computed.canvasBuiltForWidth != innerW ||
                   v.computed.canvasBuiltForHeight != innerH;
    if (resized) {
      if (!liteui_canvas_gl::Renderer::buildTarget(v.computed, pw, ph)) {
        fprintf(stderr, "liteui: could not create a %dx%d canvas target\n", pw,
                ph);
        return; // texture stays 0: nothing is drawn for this node
      }
      v.computed.canvasBuiltForWidth = innerW;
      v.computed.canvasBuiltForHeight = innerH;
      v.computed.canvasNeedsRedraw = true;
      v.computed.canvasFullRepaint = true; // new storage: nothing to keep
    }
    if (!v.computed.canvasTexture)
      return;
    if (v.computed.canvasNeedsRedraw && v.onPaint) {
      // Repaint only the damaged box (see liteui_canvas_damage::plan); a
      // full request (first paint, resize, device loss) repaints everything.
      const auto plan = liteui_canvas_damage::plan(
          v.computed.canvasFullRepaint, v.computed.canvasDamageRect, scale_, pw,
          ph);
      if (!plan.nothing) {
        canvasGl_.begin(v.computed, pw, ph, plan.full ? nullptr : &plan.dev);
        {
          // The target is pw x ph device pixels; the context draws in
          // logical units (iw x ih) with a base transform of scale_.
          CanvasContextImpl ctx(canvasGl_, scale_ == 1.0f ? static_cast<float>(iw) : innerW,
                                scale_ == 1.0f ? static_cast<float>(ih) : innerH,
                                &v.computed, scale_);
          static_cast<CanvasContext &>(ctx).setDamageState(plan.logical,
                                                           plan.full);
          v.onPaint(ctx);
        }
        canvasGl_.end(v.computed);
      }
      v.computed.canvasNeedsRedraw = false;
      v.computed.canvasFullRepaint = false;
      v.computed.canvasDamageRect = DirtyRect{};
    }
  }

void LiteUIImpl::drawCanvasTexture(const View &v, const ClipRect &clip) {
    ensureCanvasTargetGl(v);
    if (!v.computed.canvasTexture)
      return;
    applyScissor(clip);
    glUseProgram(canvasProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, v.computed.canvasTexture);
    glUniform1i(canvasUTex_, 0);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glEnableVertexAttribArray(canvasAPos_);
    glVertexAttribPointer(canvasAPos_, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    // Blit 1:1: device-pixel-aligned position, size = texture pixels / scale_.
    float x = snapPx(v.computed.x + pad.left);
    float y = snapPx(v.computed.y + pad.top);
    glUniform2f(canvasUPos_, x, y);
    glUniform2f(canvasUSize_, deviceDimF(v.computed.canvasBuiltForWidth) / scale_,
                deviceDimF(v.computed.canvasBuiltForHeight) / scale_);
    glUniform2f(canvasUScreen_, static_cast<float>(width_),
                static_cast<float>(height_));

    // The texture is premultiplied now, so blend with ONE instead of
    // SRC_ALPHA, then restore the blend mode the rest of the renderer uses.
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  }

void LiteUIImpl::renderScrollbars(const View &v, const ClipRect &clip) {
    // Auto-hide: painted only while hovered, or while this exact view's
    // thumb is mid-drag (so a fast drag that briefly outruns the pointer
    // doesn't make the bar vanish out from under it).
    if (v.style.scrollbarAutoHide && !v.computed.isHovered &&
        !((scrollDrag_.mode == DragMode::VThumb ||
           scrollDrag_.mode == DragMode::HThumb) &&
          scrollDrag_.target == &v))
      return;
    // Per-view override falls back to the window-wide default independently
    // for track and thumb (see Style::scrollTrackColor/scrollThumbColor).
    Color track = resolveDynamic(v.style.scrollTrackColor,
                                 v.computed.resolvedScrollTrackColor)
                      .value_or(scrollTrack_);
    Color thumb = resolveDynamic(v.style.scrollThumbColor,
                                 v.computed.resolvedScrollThumbColor)
                      .value_or(scrollThumb_);
    auto box = [&](const PixRect &r, Color c) {
      drawRectGL(r.x, r.y, r.w, r.h, 0.0f, c, clip);
    };
    if (wantVBar(v)) {
      box(vTrackRect(v), track);
      box(vThumbRect(v), thumb);
    }
    if (wantHBar(v)) {
      box(hTrackRect(v), track);
      box(hThumbRect(v), thumb);
    }
    if (wantVBar(v) && wantHBar(v))
      drawRectGL(v.computed.x + v.computed.w - kScrollbarThickness,
                 v.computed.y + v.computed.h - kScrollbarThickness,
                 kScrollbarThickness, kScrollbarThickness, 0.0f, track, clip);
  }

void LiteUIImpl::renderView(const View &v, ClipRect clip) {
    if (resolveDynamic(v.style.visibility, v.computed.resolvedVisibility) ==
        Visibility::Hidden)
      return; // space already reserved by layout; just don't draw it
    // Same reasoning as paintView (Windows): a text leaf's Style is
    // layout-only, so it must never paint its own opaque background —
    // otherwise white text (or any text) can end up invisible against
    // its own node's default-white box, as happened here.
    if (v.isText) {
      drawTextTexture(v, clip);
      return;
    }
    const Style &s = v.style;
    int x = static_cast<int>(v.computed.x), y = static_cast<int>(v.computed.y);
    int w = static_cast<int>(v.computed.w), h = static_cast<int>(v.computed.h);
    int radius = static_cast<int>(
        resolveDynamic(s.borderRadius, v.computed.resolvedBorderRadius));
    Color bg = (v.computed.isHovered && s.hoverColor)
                   ? *s.hoverColor
                   : resolveDynamic(s.backgroundColor,
                                    v.computed.resolvedBackgroundColor);
    radius = std::max(0, std::min({radius, w / 2, h / 2}));
    float borderWidthVal =
        resolveDynamic(s.borderWidth, v.computed.resolvedBorderWidth);
    if (borderWidthVal > 0) {
      Color bc = resolveDynamic(s.borderColor, v.computed.resolvedBorderColor);
      int bw = static_cast<int>(borderWidthVal);
      drawRectGL(x, y, w, h, radius, bc, clip);
      drawRectGL(x + bw, y + bw, std::max(0, w - 2 * bw),
                 std::max(0, h - 2 * bw), std::max(0, radius - bw), bg, clip);
    } else if (bg.a > 0) {
      drawRectGL(x, y, w, h, radius, bg, clip);
    }
    // A canvas node paints its own Style background/border like any
    // other box (above), then has its cached onPaint texture drawn on
    // top — unlike a text leaf, which skips background/border entirely.
    // Canvas nodes aren't expected to have children, so control falls
    // through to the (harmless, normally no-op) children loop below.
    if (v.isCanvas)
      drawCanvasTexture(v, clip);

    ClipRect childClip = (v.scrollsX() || v.scrollsY())
                             ? clip.intersect(v.computed.x, v.computed.y,
                                              v.computed.w, v.computed.h)
                             : clip;
    for (const auto &child : v.children)
      if (child.style.position != Position::Absolute &&
          resolveDynamic(child.style.display, child.computed.resolvedDisplay) !=
              Display::None)
        renderView(child, childClip);
    // Scrollbars sit in the gutter layout already reserved outside the
    // children's placement area, so drawing them after children never
    // overlaps content, and keeps them visually on top.
    if (v.scrollsX() || v.scrollsY())
      renderScrollbars(v, clip);
  }

void LiteUIImpl::redraw() {
    if (!eglReady_)
      return;
    // Viewport in device pixels; every shader's u_screen stays in logical
    // units, so all drawing code keeps using logical coordinates.
    glViewport(0, 0, bufferW(), bufferH());
    applyScissor(ClipRect{});
    glClearColor(windowBg_.r / 255.0f, windowBg_.g / 255.0f,
                 windowBg_.b / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (hasRoot_) {
      renderView(root_, ClipRect{});
      std::vector<AbsoluteEntry> absolutes;
      collectAbsolutes(root_, absolutes);
      std::stable_sort(absolutes.begin(), absolutes.end(),
                       [](const AbsoluteEntry &a, const AbsoluteEntry &b) {
                         int za =
                             resolveDynamic(a.view->style.zIndex,
                                            a.view->computed.resolvedZIndex);
                         int zb =
                             resolveDynamic(b.view->style.zIndex,
                                            b.view->computed.resolvedZIndex);
                         if (za != zb)
                           return za < zb;
                         return a.order < b.order;
                       });
      for (const auto &e : absolutes)
        renderView(*e.view, e.clip);
    }
    if (eglSwapBuffers(eglDisplay_, eglSurface_))
      contextLossStreak_ = 0;
    else if (eglGetError() == EGL_CONTEXT_LOST)
      recoverFromContextLoss();
  }
