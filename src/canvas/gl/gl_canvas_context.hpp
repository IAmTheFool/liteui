#pragma once

// Canvas 2D context on Linux: a template over the renderer it draws through.
// The production instantiation (CanvasContextImpl) uses the real GL Renderer
// and is compiled once, in gl_canvas_context.cpp; the unit tests instantiate
// the template with a software renderer.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "liteui/core/color.hpp"
#include "liteui/core/dynamic.hpp"
#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_sampling.hpp"
#include "liteui/gfx/canvas_texture.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/layout/view.hpp"
#include "liteui/widgets/text.hpp"
#include "text/text_backend.hpp"
#include "canvas/gl/gl_cpu.hpp"
#include "canvas/gl/gl_renderer.hpp"

// The canvas context is a template over the renderer it draws through. The
// production instantiation (CanvasContextImpl, below) uses the real GL
// Renderer; the unit tests instantiate it with a software renderer so the
// path, stroke, clip, gradient, image and text logic can be checked without a
// GPU (see tests/cases/canvas_gl_context.inc). A renderer type `Gl` must
// provide: an enum `Mode`; setMode/reduceClip/setBlend/draw; setPaintSolid/
// setPaintTexture/setPaintGradient; setMask/findText/addText; uploadImage/
// deferDelete/readback; and static rasterizeText/outlineText.
template <class Gl> class GlCanvasContext : public CanvasContext {
public:
  using Mode = typename Gl::Mode;
  // `imageCacheOwner` is the canvas node's own View::Computed: its GPU
  // target is what getImageData() reads back, and its cachedImage* slot is
  // where drawImage() keeps the last uploaded texture. Null for a context
  // not backed by a node (images are then uploaded per call and
  // getImageData() returns nullopt).
  // `width`/`height` are in LOGICAL units; `dpr` is device pixels per logical
  // unit. The render target is ceil(width*dpr) x ceil(height*dpr) device
  // pixels and the initial transform scales by dpr, so callers draw in
  // logical units while every texel lands on a device pixel. resetTransform()
  // and setTransform() are relative to that base. With dpr == 1 this is the
  // plain pixel context it always was. getImageData/putImageData address raw
  // device pixels, as in HTML canvas.
  GlCanvasContext(Gl &gl, float width, float height,
                    const View::Computed *imageCacheOwner = nullptr,
                    float dpr = 1.0f)
      : gl_(gl),
        width_(dpr == 1.0f ? width : std::ceil(width * dpr - 0.001f)),
        height_(dpr == 1.0f ? height : std::ceil(height * dpr - 0.001f)),
        imageCacheOwner_(imageCacheOwner) {
    logicalW_ = width;
    logicalH_ = height;
    dpr_ = dpr;
    base_ = Mat{dpr, 0, 0, dpr, 0, 0};
    ctm_ = base_;
  }
  ~GlCanvasContext() = default;
  GlCanvasContext(const GlCanvasContext &) = delete;
  GlCanvasContext &operator=(const GlCanvasContext &) = delete;

  float width() const { return logicalW_; }
  float height() const { return logicalH_; }
  float devicePixelRatio() const { return dpr_; }
  int pixelWidth() const { return static_cast<int>(std::ceil(width_)); }
  int pixelHeight() const { return static_cast<int>(std::ceil(height_)); }

  // ---- state stack ----
  void save() {
    State s;
    s.ctm = ctm_;
    s.fill = fillPaint_;
    s.stroke = strokePaint_;
    s.lineWidth = lineWidth_;
    s.lineCap = lineCap_;
    s.lineJoin = lineJoin_;
    s.miterLimit = miterLimit_;
    s.dashes = dashes_;
    s.dashOffset = dashOffset_;
    s.globalAlpha = globalAlpha_;
    s.composite = composite_;
    s.imageSampling = imageSampling_;
    s.shadowColor = shadowColor_;
    s.shadowOffsetX = shadowOffsetX_;
    s.shadowOffsetY = shadowOffsetY_;
    s.font = font_;
    s.textAlign = textAlign_;
    s.textBaseline = textBaseline_;
    s.clipLevel = clipLevel_;
    stack_.push_back(std::move(s));
  }
  void restore() {
    if (stack_.empty())
      return;
    State s = std::move(stack_.back());
    stack_.pop_back();
    ctm_ = s.ctm;
    fillPaint_ = s.fill;
    strokePaint_ = s.stroke;
    lineWidth_ = s.lineWidth;
    lineCap_ = s.lineCap;
    lineJoin_ = s.lineJoin;
    miterLimit_ = s.miterLimit;
    dashes_ = s.dashes;
    dashOffset_ = s.dashOffset;
    globalAlpha_ = s.globalAlpha;
    composite_ = s.composite;
    imageSampling_ = s.imageSampling;
    shadowColor_ = s.shadowColor;
    shadowOffsetX_ = s.shadowOffsetX;
    shadowOffsetY_ = s.shadowOffsetY;
    font_ = s.font;
    textAlign_ = s.textAlign;
    textBaseline_ = s.textBaseline;
    if (s.clipLevel < clipLevel_) { // clips made since save() end here
      gl_.reduceClip(s.clipLevel);
      clipLevel_ = s.clipLevel;
    }
  }

  // ---- transform ----
  // HTML semantics: each call post-multiplies the current matrix, i.e. the
  // new operation happens in the already-transformed coordinate system.
  void translate(float x, float y) { ctm_ = ctm_.mul({1, 0, 0, 1, x, y}); }
  void rotate(float radians) {
    float c = std::cos(radians), s = std::sin(radians);
    ctm_ = ctm_.mul({c, s, -s, c, 0, 0});
  }
  void scale(float sx, float sy) { ctm_ = ctm_.mul({sx, 0, 0, sy, 0, 0}); }
  void transformBy(float a, float b, float c, float d, float e, float f) {
    ctm_ = ctm_.mul({a, b, c, d, e, f});
  }
  void setTransform(float a, float b, float c, float d, float e, float f) {
    ctm_ = base_.mul(Mat{a, b, c, d, e, f});
  }
  void resetTransform() { ctm_ = base_; }

  // ---- paint/style ----
  void setFillColor(Color c) { fillPaint_ = Paint::solid(c); }
  void setFillGradient(const CanvasGradient &g) { fillPaint_ = Paint::grad(g); }
  void setStrokeColor(Color c) { strokePaint_ = Paint::solid(c); }
  void setStrokeGradient(const CanvasGradient &g) {
    strokePaint_ = Paint::grad(g);
  }
  void setLineWidth(float w) { lineWidth_ = std::max(0.0f, w); }
  void setLineCap(LineCap c) { lineCap_ = c; }
  void setLineJoin(LineJoin j) { lineJoin_ = j; }
  void setMiterLimit(float m) { miterLimit_ = m; }
  void setLineDash(const std::vector<float> &dashes) { dashes_ = dashes; }
  void setLineDashOffset(float offset) { dashOffset_ = offset; }
  void setGlobalAlpha(float a) { globalAlpha_ = std::clamp(a, 0.0f, 1.0f); }
  void setGlobalCompositeOperation(CompositeOp op) { composite_ = op; }
  void setImageSampling(ImageSampling mode) { imageSampling_ = mode; }
  void setShadow(Color color, float /*blurPx: unblurred, as on Windows*/,
                 float offsetX, float offsetY) {
    shadowColor_ = color;
    shadowOffsetX_ = offsetX;
    shadowOffsetY_ = offsetY;
  }
  void setFont(const std::string &family, float sizePx,
               FontWeight weight = FontWeight::Regular,
               FontStyle style = FontStyle::Normal) {
    font_.fontFamily = family;
    font_.fontSize = sizePx;
    font_.fontWeight = weight;
    font_.fontStyle = style;
  }
  void setTextAlign(TextAlign a) { textAlign_ = a; }
  void setTextBaseline(TextBaseline b) { textBaseline_ = b; }

  // ---- path building ----
  // Recorded exactly like the Windows backend (cubic segments, one flag per
  // figure); fill()/stroke()/clip() will consume it in the next step.
  void beginPath() {
    segs_.clear();
    figureClosed_.clear();
    curX_ = curY_ = startX_ = startY_ = 0;
  }
  void closePath() {
    if (!figureClosed_.empty())
      figureClosed_.back() = true;
    curX_ = startX_;
    curY_ = startY_;
  }
  void moveTo(float x, float y) {
    segs_.push_back(Seg::move(x, y));
    figureClosed_.push_back(false);
    curX_ = startX_ = x;
    curY_ = startY_ = y;
  }
  void lineTo(float x, float y) {
    ensureFigure();
    segs_.push_back(Seg::line(x, y));
    curX_ = x;
    curY_ = y;
  }
  void quadraticCurveTo(float cpx, float cpy, float x, float y) {
    ensureFigure();
    float c1x = curX_ + 2.0f / 3.0f * (cpx - curX_);
    float c1y = curY_ + 2.0f / 3.0f * (cpy - curY_);
    float c2x = x + 2.0f / 3.0f * (cpx - x);
    float c2y = y + 2.0f / 3.0f * (cpy - y);
    segs_.push_back(Seg::cubic(c1x, c1y, c2x, c2y, x, y));
    curX_ = x;
    curY_ = y;
  }
  void bezierCurveTo(float c1x, float c1y, float c2x, float c2y, float x,
                     float y) {
    ensureFigure();
    segs_.push_back(Seg::cubic(c1x, c1y, c2x, c2y, x, y));
    curX_ = x;
    curY_ = y;
  }
  void arc(float cx, float cy, float r, float startAngle, float endAngle,
           bool ccw = false) {
    appendArc(cx, cy, r, r, 0, startAngle, endAngle, ccw,
              figureClosed_.empty());
  }
  void ellipse(float cx, float cy, float rx, float ry, float rotation,
               float startAngle, float endAngle, bool ccw = false) {
    appendArc(cx, cy, rx, ry, rotation, startAngle, endAngle, ccw,
              figureClosed_.empty());
  }
  void arcTo(float x1, float y1, float x2, float y2, float radius) {
    float x0 = curX_, y0 = curY_;
    float dx1 = x0 - x1, dy1 = y0 - y1;
    float dx2 = x2 - x1, dy2 = y2 - y1;
    float len1 = std::sqrt(dx1 * dx1 + dy1 * dy1);
    float len2 = std::sqrt(dx2 * dx2 + dy2 * dy2);
    if (len1 < 1e-6f || len2 < 1e-6f || radius <= 0) {
      lineTo(x1, y1);
      return;
    }
    dx1 /= len1;
    dy1 /= len1;
    dx2 /= len2;
    dy2 /= len2;
    float cosA = std::clamp(dx1 * dx2 + dy1 * dy2, -1.0f, 1.0f);
    float angle = std::acos(cosA);
    if (angle < 1e-6f) {
      lineTo(x1, y1);
      return;
    }
    float dist = radius / std::tan(angle / 2.0f);
    float t1x = x1 + dx1 * dist, t1y = y1 + dy1 * dist;
    float t2x = x1 + dx2 * dist, t2y = y1 + dy2 * dist;
    lineTo(t1x, t1y);
    float bisx = dx1 + dx2, bisy = dy1 + dy2;
    float bisLen = std::sqrt(bisx * bisx + bisy * bisy);
    if (bisLen < 1e-6f) {
      lineTo(x1, y1);
      return;
    }
    bisx /= bisLen;
    bisy /= bisLen;
    float centerDist = std::sqrt(radius * radius + dist * dist);
    float ccx = x1 + bisx * centerDist, ccy = y1 + bisy * centerDist;
    float a0 = std::atan2(t1y - ccy, t1x - ccx);
    float a1 = std::atan2(t2y - ccy, t2x - ccx);
    float cross = dx1 * dy2 - dy1 * dx2; // winding sign, picks short way
    appendArc(ccx, ccy, radius, radius, 0, a0, a1, cross > 0, false);
  }
  void rect(float x, float y, float w, float h) {
    moveTo(x, y);
    lineTo(x + w, y);
    lineTo(x + w, y + h);
    lineTo(x, y + h);
    closePath();
  }
  void roundRect(float x, float y, float w, float h, float radius) {
    constexpr float kPi = 3.14159265358979f;
    radius = std::max(0.0f, std::min(radius, std::min(w, h) / 2.0f));
    moveTo(x + radius, y);
    lineTo(x + w - radius, y);
    appendArc(x + w - radius, y + radius, radius, radius, 0, -kPi / 2, 0, false,
              false);
    lineTo(x + w, y + h - radius);
    appendArc(x + w - radius, y + h - radius, radius, radius, 0, 0, kPi / 2,
              false, false);
    lineTo(x + radius, y + h);
    appendArc(x + radius, y + h - radius, radius, radius, 0, kPi / 2, kPi,
              false, false);
    lineTo(x, y + radius);
    appendArc(x + radius, y + radius, radius, radius, 0, kPi, kPi * 1.5f, false,
              false);
    closePath();
  }

  // ---- drawing ----
  void fill(FillRule rule = FillRule::NonZero) {
    std::vector<Contour> cs = flattenPath();
    if (cs.empty())
      return;
    gl_.setBlend(composite_);
    if (hasShadow())
      fillContours(cs, rule, Paint::solid(shadowColor_), shadowOffsetX_,
                   shadowOffsetY_);
    fillContours(cs, rule, fillPaint_, 0, 0);
  }
  void stroke() { strokeContours(flattenPath()); }

  // Intersects the clip with the current path (through the current
  // transform). Clips nest up to 15 deep; restore() undoes them.
  void clip(FillRule rule = FillRule::NonZero) {
    if (clipLevel_ >= 15) {
      warnOnce("clip(): more than 15 nested clips; the extra clips are ignored");
      return;
    }
    std::vector<liteui_canvas_gl::Vertex> fan;
    Bounds bb;
    buildFan(flattenPath(), 0, 0, fan, bb);
    // An empty path clips everything away: the level still goes up, but no
    // pixel is promoted to it, so nothing matches the new level any more.
    if (!fan.empty() && bb.clampTo(width_, height_)) {
      gl_.setMode(rule == FillRule::EvenOdd ? Mode::CountEvenOdd
                                            : Mode::CountWinding,
                  clipLevel_);
      gl_.draw(fan.data(), fan.size());
      gl_.setMode(Mode::CoverClip, clipLevel_);
      emitDeviceQuad(bb, {0, 0, 0, 0});
    }
    ++clipLevel_;
  }

  void fillRect(float x, float y, float w, float h) {
    prepareNormal();
    gl_.setBlend(composite_);
    if (hasShadow()) {
      gl_.setPaintSolid();
      emitQuad(x + shadowOffsetX_, y + shadowOffsetY_, w, h,
               premul(shadowColor_));
    }
    emitQuad(x, y, w, h, bindPaint(fillPaint_));
  }
  // Strokes a rectangle without touching the current path, like the other
  // backends.
  void strokeRect(float x, float y, float w, float h) {
    Contour c;
    c.pts = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
    c.closed = true;
    std::vector<Contour> cs;
    cs.push_back(std::move(c));
    strokeContours(cs);
  }
  // Clears through the current transform to transparent black. Done as a
  // Copy-blended quad, so the rectangle is antialiased by MSAA like any
  // other shape and honours rotation/skew.
  void clearRect(float x, float y, float w, float h) {
    prepareNormal();
    gl_.setBlend(CompositeOp::Copy);
    gl_.setPaintSolid();
    emitQuad(x, y, w, h, {0, 0, 0, 0});
    gl_.setBlend(composite_);
  }

  // ---- text ----
  TextMetricsResult measureText(const std::string &text) {
    TextStyle ts = fontToTextStyle();
    liteui_text::Measurement m = liteui_text::measure(
        text, ts, resolveStatic(ts.fontSize), resolveStatic(ts.fontWeight),
        resolveStatic(ts.fontStyle), -1);
    return {m.width};
  }
  // maxWidth is accepted for API familiarity but not applied, as in the
  // other backends. Text is a single unwrapped line.
  void fillText(const std::string &text, float x, float y, float = -1) {
    drawTextImpl(text, x, y, false);
  }
  void strokeText(const std::string &text, float x, float y, float = -1) {
    drawTextImpl(text, x, y, true);
  }

  // ---- images / pixel data ----
  void drawImage(const CanvasImage &img, float dx, float dy) {
    drawImage(img, 0, 0, static_cast<float>(img.width),
              static_cast<float>(img.height), dx, dy,
              static_cast<float>(img.width), static_cast<float>(img.height));
  }
  void drawImage(const CanvasImage &img, float dx, float dy, float dw,
                 float dh) {
    drawImage(img, 0, 0, static_cast<float>(img.width),
              static_cast<float>(img.height), dx, dy, dw, dh);
  }
  // Draws the (sx,sy,sw,sh) part of `img` into (dx,dy,dw,dh), filtered as
  // setImageSampling() says (bilinear by default), through the CTM, clip, globalAlpha and composite operation.
  // Like the HTML spec and the Windows backend (and unlike the Cairo one),
  // the source rectangle really crops: it is first clipped to the image and
  // the destination shrinks in proportion. The image lives in a GPU texture
  // cached on the canvas node (same identity heuristic as the other
  // backends: same pixel buffer address, size and dimensions — mutating
  // pixels in place without changing the buffer is not noticed).
  void drawImage(const CanvasImage &img, float sx, float sy, float sw, float sh,
                 float dx, float dy, float dw, float dh) {
    if (img.width <= 0 || img.height <= 0 || sw <= 0 || sh <= 0 || dw == 0 ||
        dh == 0)
      return;
    const float iw = static_cast<float>(img.width),
                ih = static_cast<float>(img.height);
    float cx0 = std::max(sx, 0.0f), cy0 = std::max(sy, 0.0f);
    float cx1 = std::min(sx + sw, iw), cy1 = std::min(sy + sh, ih);
    if (cx1 <= cx0 || cy1 <= cy0)
      return; // nothing of the image is inside the source rectangle
    float rx = dw / sw, ry = dh / sh;
    GLuint tex = imageTexture(img);
    if (!tex)
      return;
    prepareNormal();
    gl_.setBlend(composite_);
    // ctm_ already contains the device scale (base_), so dpr is 1 here.
    auto filter = liteui_canvas_sampling::pickFilter(
        imageSampling_, ctm_.a, ctm_.b, ctm_.c, ctm_.d, rx, ry);
    if (filter == liteui_canvas_sampling::ImageFilter::Mipmap &&
        !ensureImageMips(tex))
      filter = liteui_canvas_sampling::ImageFilter::Linear;
    gl_.setPaintTexture(tex, filter);
    emitTexQuad(ctm_, dx + (cx0 - sx) * rx, dy + (cy0 - sy) * ry,
                (cx1 - cx0) * rx, (cy1 - cy0) * ry, cx0 / iw, cy0 / ih,
                cx1 / iw, cy1 / ih, {globalAlpha_, globalAlpha_, globalAlpha_,
                                     globalAlpha_});
  }

  void drawTexture(const std::shared_ptr<CanvasTexture> &t, float dx, float dy) {
    if (t)
      drawTexture(t, 0, 0, static_cast<float>(t->width()),
                  static_cast<float>(t->height()), dx, dy,
                  static_cast<float>(t->width()),
                  static_cast<float>(t->height()));
  }
  void drawTexture(const std::shared_ptr<CanvasTexture> &t, float dx, float dy,
                   float dw, float dh) {
    if (t)
      drawTexture(t, 0, 0, static_cast<float>(t->width()),
                  static_cast<float>(t->height()), dx, dy, dw, dh);
  }
  // Draws the (sx,sy,sw,sh) part of an app-owned CanvasTexture into (dx,dy,dw,dh):
  // the same geometry, cropping, filtering, clip, alpha and compositing as
  // drawImage(), but the GPU texture is the CanvasTexture's own, updated in place by
  // rectangle (see Renderer::textureFor) instead of cached by pixel address.
  void drawTexture(const std::shared_ptr<CanvasTexture> &t, float sx, float sy,
                   float sw, float sh, float dx, float dy, float dw, float dh) {
    if (!t || !t->valid() || sw <= 0 || sh <= 0 || dw == 0 || dh == 0)
      return;
    const float iw = static_cast<float>(t->width()),
                ih = static_cast<float>(t->height());
    float cx0 = std::max(sx, 0.0f), cy0 = std::max(sy, 0.0f);
    float cx1 = std::min(sx + sw, iw), cy1 = std::min(sy + sh, ih);
    if (cx1 <= cx0 || cy1 <= cy0)
      return;
    float rx = dw / sw, ry = dh / sh;
    auto filter = liteui_canvas_sampling::pickFilter(
        imageSampling_, ctm_.a, ctm_.b, ctm_.c, ctm_.d, rx, ry);
    // Upload first (it flushes and rebinds), then set up the draw.
    GLuint tex = gl_.textureFor(
        t, filter == liteui_canvas_sampling::ImageFilter::Mipmap);
    if (!tex) {
      warnOnce("drawTexture(): the texture is invalid or larger than the GPU "
               "supports; nothing drawn");
      return;
    }
    prepareNormal();
    gl_.setBlend(composite_);
    gl_.setPaintTexture(tex, filter);
    emitTexQuad(ctm_, dx + (cx0 - sx) * rx, dy + (cy0 - sy) * ry,
                (cx1 - cx0) * rx, (cy1 - cy0) * ry, cx0 / iw, cy0 / ih,
                cx1 / iw, cy1 / ih, {globalAlpha_, globalAlpha_, globalAlpha_,
                                     globalAlpha_});
  }

  // Reads the canvas's finished pixels back from the GPU (the only place
  // they leave it). Ignores the transform, like the HTML spec; pixels come
  // back as straight (un-premultiplied) RGBA, mirroring the other backends.
  // Needs the node's GPU target, so it returns nullopt for a context that
  // isn't backed by one.
  std::optional<CanvasImage> getImageData(float x, float y, float w, float h) {
    if (!imageCacheOwner_ || !imageCacheOwner_->canvasFbo)
      return std::nullopt;
    int ix = static_cast<int>(std::floor(x));
    int iy = static_cast<int>(std::floor(y));
    int iw = std::max(0, static_cast<int>(std::round(w)));
    int ih = std::max(0, static_cast<int>(std::round(h)));
    CanvasImage out(iw, ih);
    if (iw == 0 || ih == 0)
      return out;
    int x0 = std::max(0, ix), y0 = std::max(0, iy);
    int x1 = std::min(static_cast<int>(width_), ix + iw);
    int y1 = std::min(static_cast<int>(height_), iy + ih);
    if (x1 <= x0 || y1 <= y0)
      return out; // entirely off-canvas: transparent black
    const int rw = x1 - x0, rh = y1 - y0;
    std::vector<uint8_t> px(static_cast<size_t>(rw) * rh * 4);
    gl_.readback(*imageCacheOwner_, x0, y0, rw, rh, px.data());
    for (int row = 0; row < rh; ++row) {
      for (int col = 0; col < rw; ++col) {
        const uint8_t *p = &px[(static_cast<size_t>(row) * rw + col) * 4];
        uint8_t *d = out.pixels.data() +
                     ((static_cast<size_t>(y0 + row - iy)) * iw +
                      (x0 + col - ix)) *
                         4;
        int a = p[3];
        d[0] = a ? static_cast<uint8_t>(std::min(255, p[0] * 255 / a)) : 0;
        d[1] = a ? static_cast<uint8_t>(std::min(255, p[1] * 255 / a)) : 0;
        d[2] = a ? static_cast<uint8_t>(std::min(255, p[2] * 255 / a)) : 0;
        d[3] = static_cast<uint8_t>(a);
      }
    }
    return out;
  }

  // Replaces the destination pixels with `img` (straight RGBA, alpha
  // included), at (dx,dy) rounded to whole pixels. Per the spec it ignores
  // the transform, clip, globalAlpha and composite operation, which is what
  // the Cairo backend does too.
  void putImageData(const CanvasImage &img, float dx, float dy) {
    if (img.width <= 0 || img.height <= 0)
      return;
    GLuint tex = gl_.uploadImage(img);
    if (!tex) {
      warnOnce("putImageData(): the image is larger than the GPU supports; nothing drawn");
      return;
    }
    gl_.deferDelete(tex);
    gl_.setMode(Mode::Off, 0); // ignore the clip
    gl_.setBlend(CompositeOp::Copy);
    gl_.setPaintTexture(tex, liteui_canvas_sampling::ImageFilter::Nearest); // 1:1 blit
    emitTexQuad(Mat{}, std::round(dx), std::round(dy),
                static_cast<float>(img.width), static_cast<float>(img.height),
                0, 0, 1, 1, {1, 1, 1, 1});
    gl_.setBlend(composite_);
  }

private:
  // ---- matrix: x' = a*x + c*y + e, y' = b*x + d*y + f ----
  struct Mat {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    // this * o: o is applied first, then this.
    Mat mul(const Mat &o) const {
      return {a * o.a + c * o.b,       b * o.a + d * o.b,
              a * o.c + c * o.d,       b * o.c + d * o.d,
              a * o.e + c * o.f + e,   b * o.e + d * o.f + f};
    }
    void apply(float x, float y, float &ox, float &oy) const {
      ox = a * x + c * y + e;
      oy = b * x + d * y + f;
    }
  };

  struct Seg {
    enum class Kind { Move, Line, Cubic } kind;
    float x, y;               // endpoint (all kinds)
    float c1x, c1y, c2x, c2y; // control points (Cubic only)
    static Seg move(float x, float y) { return {Kind::Move, x, y, 0, 0, 0, 0}; }
    static Seg line(float x, float y) { return {Kind::Line, x, y, 0, 0, 0, 0}; }
    static Seg cubic(float c1x, float c1y, float c2x, float c2y, float x,
                     float y) {
      return {Kind::Cubic, x, y, c1x, c1y, c2x, c2y};
    }
  };

  struct Paint {
    bool isGradient = false;
    Color color{0, 0, 0, 255};
    CanvasGradient gradient;
    static Paint solid(Color c) {
      Paint p;
      p.color = c;
      return p;
    }
    static Paint grad(const CanvasGradient &g) {
      Paint p;
      p.isGradient = true;
      p.gradient = g;
      return p;
    }
  };

  struct State {
    Mat ctm;
    Paint fill, stroke;
    float lineWidth;
    LineCap lineCap;
    LineJoin lineJoin;
    float miterLimit;
    std::vector<float> dashes;
    float dashOffset;
    float globalAlpha;
    CompositeOp composite;
    ImageSampling imageSampling;
    Color shadowColor;
    float shadowOffsetX, shadowOffsetY;
    TextStyle font;
    TextAlign textAlign;
    TextBaseline textBaseline;
    int clipLevel;
  };

  struct Rgba {
    float r, g, b, a;
  };

  // Straight 8-bit colour -> premultiplied float, scaled by globalAlpha.
  Rgba premul(Color c) const {
    float a = (c.a / 255.0f) * globalAlpha_;
    return {c.r / 255.0f * a, c.g / 255.0f * a, c.b / 255.0f * a, a};
  }

  // Makes `p` the renderer's active paint and returns the vertex colour to
  // draw with: the premultiplied colour for a solid paint, or just the
  // globalAlpha scale for a gradient (the shader supplies the colour).
  // Gradient coordinates live in the user space current at draw time, so
  // the shader gets the inverse CTM. A gradient with no stops, or a
  // singular transform, paints transparent black (draws nothing).
  Rgba bindPaint(const Paint &p) {
    if (!p.isGradient) {
      gl_.setPaintSolid();
      return premul(p.color);
    }
    float inv[9];
    if (p.gradient.stops.empty() ||
        !liteui_canvas_gl::invert2x3(ctm_.a, ctm_.b, ctm_.c, ctm_.d, ctm_.e,
                                     ctm_.f, inv)) {
      gl_.setPaintSolid();
      return {0, 0, 0, 0};
    }
    gl_.setPaintGradient(p.gradient, inv);
    return {globalAlpha_, globalAlpha_, globalAlpha_, globalAlpha_};
  }

  // The texture for `img`: this node's cached one if it is for the same
  // pixel buffer, else a fresh upload that replaces it. With no node to
  // cache on, the texture is retired after this pass.
  GLuint imageTexture(const CanvasImage &img) {
    const View::Computed *o = imageCacheOwner_;
    if (o && o->cachedImageTexture && o->cachedImagePixels == img.pixels.data() &&
        o->cachedImagePixelsSize == img.pixels.size() &&
        o->cachedImageW == img.width && o->cachedImageH == img.height)
      return o->cachedImageTexture;
    GLuint t = gl_.uploadImage(img);
    if (!t) {
      warnOnce("drawImage(): the image is larger than the GPU supports; nothing drawn");
      return 0;
    }
    if (o) {
      if (o->cachedImageTexture)
        gl_.deferDelete(o->cachedImageTexture);
      o->cachedImageTexture = t;
      o->cachedImageMips = false;
      o->cachedImagePixels = img.pixels.data();
      o->cachedImagePixelsSize = img.pixels.size();
      o->cachedImageW = img.width;
      o->cachedImageH = img.height;
    } else {
      gl_.deferDelete(t);
    }
    return t;
  }

  // Makes sure `tex` (this draw's image texture) has its mip chain, building
  // it the first time a minified draw asks. The "has mips" flag lives next to
  // the cached texture in the owner, so it is dropped whenever that texture is
  // replaced or deleted. An image drawn without an owner has no stable home
  // for the flag (its texture is deleted after this pass), so it stays on
  // plain bilinear: returns false.
  bool ensureImageMips(GLuint tex) {
    const View::Computed *o = imageCacheOwner_;
    if (!o || o->cachedImageTexture != tex)
      return false;
    if (!o->cachedImageMips) {
      gl_.generateMipmaps(tex);
      o->cachedImageMips = true;
    }
    return true;
  }

  // Textured version of emitQuad: (u0,v0)-(u1,v1) is the part of the image
  // mapped onto the rectangle.
  void emitTexQuad(const Mat &m, float x, float y, float w, float h, float u0,
                   float v0, float u1, float v1, Rgba c) {
    float px[4], py[4];
    m.apply(x, y, px[0], py[0]);
    m.apply(x + w, y, px[1], py[1]);
    m.apply(x + w, y + h, px[2], py[2]);
    m.apply(x, y + h, px[3], py[3]);
    const float us[4] = {u0, u1, u1, u0}, vs[4] = {v0, v0, v1, v1};
    auto V = [&](int i) {
      return liteui_canvas_gl::Vertex{px[i], py[i], c.r, c.g, c.b, c.a,
                                      us[i],  vs[i]};
    };
    const liteui_canvas_gl::Vertex tri[6] = {V(0), V(1), V(2), V(0), V(2), V(3)};
    gl_.draw(tri, 6);
  }

  // Two triangles covering the CTM-transformed rectangle (a parallelogram
  // when rotated or skewed).
  void emitQuad(float x, float y, float w, float h, Rgba c) {
    float px[4], py[4];
    ctm_.apply(x, y, px[0], py[0]);
    ctm_.apply(x + w, y, px[1], py[1]);
    ctm_.apply(x + w, y + h, px[2], py[2]);
    ctm_.apply(x, y + h, px[3], py[3]);
    auto V = [&](int i) {
      return liteui_canvas_gl::Vertex{px[i], py[i], c.r, c.g, c.b, c.a};
    };
    const liteui_canvas_gl::Vertex tri[6] = {V(0), V(1), V(2), V(0), V(2), V(3)};
    gl_.draw(tri, 6);
  }

  void ensureFigure() {
    if (figureClosed_.empty())
      moveTo(curX_, curY_);
  }

  // ---- stencil-and-cover plumbing ----
  struct Pt {
    float x, y;
  };
  struct Contour {
    std::vector<Pt> pts;
    bool closed = false;
  };
  // Device-space bounding box of a shape.
  struct Bounds {
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    void add(float x, float y) {
      x0 = std::min(x0, x);
      y0 = std::min(y0, y);
      x1 = std::max(x1, x);
      y1 = std::max(y1, y);
    }
    // Intersects with the canvas; false if nothing is left.
    bool clampTo(float w, float h) {
      x0 = std::max(x0, 0.0f);
      y0 = std::max(y0, 0.0f);
      x1 = std::min(x1, w);
      y1 = std::min(y1, h);
      return x1 > x0 && y1 > y0;
    }
  };

  // Colour drawing that respects the current clip.
  void prepareNormal() {
    gl_.setMode(Mode::ClipTest, clipLevel_);
  }
  bool hasShadow() const {
    return shadowColor_.a > 0 && (shadowOffsetX_ != 0 || shadowOffsetY_ != 0);
  }
  float scaleFactor() const {
    float sx = std::hypot(ctm_.a, ctm_.b), sy = std::hypot(ctm_.c, ctm_.d);
    return std::max(std::max(sx, sy), 1e-6f);
  }

  void emitDeviceQuad(const Bounds &b, Rgba c) {
    using V = liteui_canvas_gl::Vertex;
    const V q[6] = {{b.x0, b.y0, c.r, c.g, c.b, c.a},
                    {b.x1, b.y0, c.r, c.g, c.b, c.a},
                    {b.x1, b.y1, c.r, c.g, c.b, c.a},
                    {b.x0, b.y0, c.r, c.g, c.b, c.a},
                    {b.x1, b.y1, c.r, c.g, c.b, c.a},
                    {b.x0, b.y1, c.r, c.g, c.b, c.a}};
    gl_.draw(q, 6);
  }

  // Recorded path -> user-space polylines. Curves are subdivided so the
  // flattening error stays under ~0.2 device pixels at the current scale.
  std::vector<Contour> flattenPath() const {
    const float tol = 0.2f / scaleFactor();
    std::vector<Contour> out;
    size_t fig = 0;
    bool first = true;
    Pt cur{0, 0};
    for (const Seg &s : segs_) {
      if (s.kind == Seg::Kind::Move) {
        if (!first)
          ++fig; // one figureClosed_ entry per Move, in order
        first = false;
        Contour c;
        c.closed = fig < figureClosed_.size() && figureClosed_[fig];
        c.pts.push_back({s.x, s.y});
        out.push_back(std::move(c));
        cur = {s.x, s.y};
      } else if (out.empty()) {
        continue;
      } else if (s.kind == Seg::Kind::Line) {
        out.back().pts.push_back({s.x, s.y});
        cur = {s.x, s.y};
      } else {
        // Error of a uniform n-piece polyline for a cubic is bounded by
        // 0.75 * (largest control-polygon second difference) / n^2.
        float d1x = cur.x - 2 * s.c1x + s.c2x, d1y = cur.y - 2 * s.c1y + s.c2y;
        float d2x = s.c1x - 2 * s.c2x + s.x, d2y = s.c1y - 2 * s.c2y + s.y;
        float dd = std::max(std::hypot(d1x, d1y), std::hypot(d2x, d2y));
        int n = std::clamp(
            static_cast<int>(std::ceil(std::sqrt(0.75f * dd / tol))), 1, 200);
        for (int i = 1; i <= n; ++i) {
          float t = static_cast<float>(i) / n, u = 1 - t;
          float b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t,
                b3 = t * t * t;
          out.back().pts.push_back(
              {b0 * cur.x + b1 * s.c1x + b2 * s.c2x + b3 * s.x,
               b0 * cur.y + b1 * s.c1y + b2 * s.c2y + b3 * s.y});
        }
        cur = {s.x, s.y};
      }
    }
    return out;
  }

  // Triangle fans (one per contour, from its first point) in device space,
  // plus their bounding box. Open contours are closed implicitly, as fill
  // and clip require.
  void buildFan(const std::vector<Contour> &cs, float offX, float offY,
                std::vector<liteui_canvas_gl::Vertex> &fan, Bounds &bb) const {
    std::vector<Pt> dev;
    for (const Contour &c : cs) {
      if (c.pts.size() < 3)
        continue;
      dev.clear();
      for (const Pt &p : c.pts) {
        Pt d;
        ctm_.apply(p.x + offX, p.y + offY, d.x, d.y);
        dev.push_back(d);
        bb.add(d.x, d.y);
      }
      for (size_t i = 1; i + 1 < dev.size(); ++i) {
        fan.push_back({dev[0].x, dev[0].y, 0, 0, 0, 0});
        fan.push_back({dev[i].x, dev[i].y, 0, 0, 0, 0});
        fan.push_back({dev[i + 1].x, dev[i + 1].y, 0, 0, 0, 0});
      }
    }
  }

  void fillContours(const std::vector<Contour> &cs, FillRule rule,
                    const Paint &paint, float offX, float offY) {
    std::vector<liteui_canvas_gl::Vertex> fan;
    Bounds bb;
    buildFan(cs, offX, offY, fan, bb);
    if (fan.empty() || !bb.clampTo(width_, height_))
      return;
    gl_.setMode(rule == FillRule::EvenOdd ? Mode::CountEvenOdd
                                          : Mode::CountWinding,
                clipLevel_);
    gl_.draw(fan.data(), fan.size());
    gl_.setMode(Mode::CoverFill, clipLevel_);
    emitDeviceQuad(bb, bindPaint(paint));
  }

  // ---- stroking ----
  // The stroke outline is built in USER space (so a non-uniform scale
  // squashes the pen correctly), as a pile of overlapping triangles:
  // segment rectangles, join wedges/discs, cap pieces. Overlaps are
  // harmless because the pile is rasterized as a union via the stencil
  // (Mode::CountUnion), so translucent strokes don't darken at joins.
  void strokeContours(const std::vector<Contour> &cs) {
    if (lineWidth_ <= 0 || cs.empty())
      return;
    gl_.setBlend(composite_);
    if (hasShadow())
      strokeContoursAt(cs, Paint::solid(shadowColor_), shadowOffsetX_,
                       shadowOffsetY_);
    strokeContoursAt(cs, strokePaint_, 0, 0);
  }

  void strokeContoursAt(const std::vector<Contour> &cs, const Paint &paint,
                        float offX, float offY) {
    strokeScale_ = scaleFactor();
    // Dash first (open pieces), if a usable pattern is set.
    std::vector<Contour> pieces;
    std::vector<float> pat;
    float patTotal = 0;
    bool dashed = !dashes_.empty();
    for (float d : dashes_) {
      if (!(d >= 0) || !std::isfinite(d))
        dashed = false;
      patTotal += d;
    }
    if (dashed && patTotal > 1e-6f) {
      // An odd-length list is repeated to make it even, as in HTML canvas.
      const int repeats = (dashes_.size() % 2) ? 2 : 1;
      pat.reserve(dashes_.size() * repeats);
      for (int r = 0; r < repeats; ++r)
        for (float d : dashes_)
          pat.push_back(d);
      patTotal = 0;
      for (float d : pat)
        patTotal += d;
      for (const Contour &c : cs)
        dashContour(c, pat, patTotal, pieces);
    } else {
      pieces = cs;
    }

    std::vector<Pt> tris; // user space, 3 per triangle
    for (const Contour &c : pieces)
      strokePolyline(c, tris);
    if (tris.empty())
      return;

    std::vector<liteui_canvas_gl::Vertex> verts;
    verts.reserve(tris.size());
    Bounds bb;
    for (const Pt &p : tris) {
      float dx, dy;
      ctm_.apply(p.x + offX, p.y + offY, dx, dy);
      verts.push_back({dx, dy, 0, 0, 0, 0});
      bb.add(dx, dy);
    }
    if (!bb.clampTo(width_, height_))
      return;
    gl_.setMode(Mode::CountUnion, clipLevel_);
    gl_.draw(verts.data(), verts.size());
    gl_.setMode(Mode::CoverFill, clipLevel_);
    emitDeviceQuad(bb, bindPaint(paint));
  }

  static float len(Pt a, Pt b) { return std::hypot(b.x - a.x, b.y - a.y); }
  static Pt dirOf(Pt a, Pt b) {
    float l = len(a, b);
    return l > 0 ? Pt{(b.x - a.x) / l, (b.y - a.y) / l} : Pt{1, 0};
  }
  static void tri(std::vector<Pt> &o, Pt a, Pt b, Pt c) {
    o.push_back(a);
    o.push_back(b);
    o.push_back(c);
  }

  // A filled circle as a triangle fan; segment count follows its size on
  // screen so big round caps stay smooth and tiny ones stay cheap.
  void disc(std::vector<Pt> &o, Pt c, float r) const {
    float rd = r * strokeScale_;
    int n = 8;
    if (rd > 0.2f) {
      float step = std::acos(std::max(0.0f, 1.0f - 0.2f / rd));
      if (step > 1e-4f)
        n = std::clamp(static_cast<int>(std::ceil(3.14159265f / step)), 8, 64);
      else
        n = 64;
    }
    for (int i = 0; i < n; ++i) {
      float a0 = 6.28318530f * i / n, a1 = 6.28318530f * (i + 1) / n;
      tri(o, c, {c.x + r * std::cos(a0), c.y + r * std::sin(a0)},
          {c.x + r * std::cos(a1), c.y + r * std::sin(a1)});
    }
  }

  void capAt(std::vector<Pt> &o, Pt e, Pt outward, float hw) const {
    if (lineCap_ == LineCap::Round) {
      disc(o, e, hw);
    } else if (lineCap_ == LineCap::Square) {
      Pt n{-outward.y * hw, outward.x * hw};
      Pt f{e.x + outward.x * hw, e.y + outward.y * hw};
      tri(o, {e.x + n.x, e.y + n.y}, {e.x - n.x, e.y - n.y},
          {f.x + n.x, f.y + n.y});
      tri(o, {e.x - n.x, e.y - n.y}, {f.x - n.x, f.y - n.y},
          {f.x + n.x, f.y + n.y});
    }
  }

  void joinAt(std::vector<Pt> &o, Pt prev, Pt v, Pt next, float hw) const {
    Pt d0 = dirOf(prev, v), d1 = dirOf(v, next);
    float cross = d0.x * d1.y - d0.y * d1.x;
    float dot = d0.x * d1.x + d0.y * d1.y;
    if (lineJoin_ == LineJoin::Round) {
      // Skip joins whose gap would be invisible (nearly straight); a full
      // reversal (dot < 0) still needs its disc.
      if (dot < 0 || std::fabs(cross) * hw * strokeScale_ > 0.05f)
        disc(o, v, hw);
      return;
    }
    if (std::fabs(cross) < 1e-6f)
      return; // straight on, or a hairpin (nothing to fill)
    // Outer side of the turn: opposite the side the path bends toward.
    float s = cross > 0 ? -1.0f : 1.0f;
    Pt n0{-d0.y, d0.x}, n1{-d1.y, d1.x};
    Pt A{v.x + s * hw * n0.x, v.y + s * hw * n0.y};
    Pt B{v.x + s * hw * n1.x, v.y + s * hw * n1.y};
    tri(o, v, A, B); // bevel
    if (lineJoin_ == LineJoin::Miter && 1.0f + dot > 1e-6f) {
      // miterLength / lineWidth == 1 / sin(theta/2) == sqrt(2 / (1 + dot))
      float ratio = std::sqrt(2.0f / (1.0f + dot));
      if (ratio <= miterLimit_) {
        float k = s * hw / (1.0f + dot);
        Pt M{v.x + k * (n0.x + n1.x), v.y + k * (n0.y + n1.y)};
        tri(o, A, M, B);
      }
    }
  }

  void strokePolyline(const Contour &c, std::vector<Pt> &o) const {
    const float hw = lineWidth_ * 0.5f;
    // Points closer than a small fraction of a device pixel are the same
    // point. (A fixed tiny epsilon is not enough: the end of a full-circle arc
    // lands a few millionths away from its start, and the near-zero-length
    // segment that results has a meaningless direction, which breaks the
    // joins on both sides of it.)
    const float same = 0.002f / strokeScale_;
    std::vector<Pt> q;
    for (const Pt &p : c.pts)
      if (q.empty() || len(q.back(), p) > same)
        q.push_back(p);
    bool closed = c.closed;
    if (closed && q.size() > 1 && len(q.front(), q.back()) <= same)
      q.pop_back();
    if (q.empty())
      return;
    if (q.size() == 1) { // zero-length subpath: a dot for round/square caps
      if (lineCap_ == LineCap::Round) {
        disc(o, q[0], hw);
      } else if (lineCap_ == LineCap::Square) {
        Pt a{q[0].x - hw, q[0].y - hw}, b{q[0].x + hw, q[0].y - hw};
        Pt cc{q[0].x + hw, q[0].y + hw}, d{q[0].x - hw, q[0].y + hw};
        tri(o, a, b, cc);
        tri(o, a, cc, d);
      }
      return;
    }
    const size_t n = q.size();
    const size_t segs = closed ? n : n - 1;
    for (size_t i = 0; i < segs; ++i) {
      Pt a = q[i], b = q[(i + 1) % n];
      Pt d = dirOf(a, b);
      Pt nn{-d.y * hw, d.x * hw};
      Pt a1{a.x + nn.x, a.y + nn.y}, a2{a.x - nn.x, a.y - nn.y};
      Pt b1{b.x + nn.x, b.y + nn.y}, b2{b.x - nn.x, b.y - nn.y};
      tri(o, a1, a2, b1);
      tri(o, a2, b2, b1);
    }
    for (size_t i = closed ? 0 : 1; i < (closed ? n : n - 1); ++i)
      joinAt(o, q[(i + n - 1) % n], q[i], q[(i + 1) % n], hw);
    if (!closed) {
      Pt s0 = dirOf(q[1], q[0]), s1 = dirOf(q[n - 2], q[n - 1]);
      capAt(o, q[0], s0, hw);
      capAt(o, q[n - 1], s1, hw);
    }
  }

  // Splits one contour into dash pieces (each an open polyline) following
  // `pat` (even entry count, positive total), starting dashOffset_ into the
  // pattern. A zero-length "on" entry yields a single-point piece, which
  // strokePolyline turns into a dot for round/square caps.
  void dashContour(const Contour &c, const std::vector<float> &pat,
                   float total, std::vector<Contour> &out) const {
    std::vector<Pt> P = c.pts;
    if (c.closed && !P.empty())
      P.push_back(P.front());
    if (P.size() < 2) {
      out.push_back(c);
      return;
    }
    // Refuse absurd dash counts (tiny dashes on a huge path): draw solid.
    float pathLen = 0;
    for (size_t i = 0; i + 1 < P.size(); ++i)
      pathLen += len(P[i], P[i + 1]);
    if (pathLen / total * static_cast<float>(pat.size()) > 200000.0f) {
      out.push_back(c);
      return;
    }
    // Position inside the pattern at the start of the path.
    float phase = std::fmod(dashOffset_, total);
    if (phase < 0)
      phase += total;
    size_t idx = 0;
    float remaining = pat[0];
    while (phase > 0) {
      if (phase >= remaining) {
        phase -= remaining;
        idx = (idx + 1) % pat.size();
        remaining = pat[idx];
      } else {
        remaining -= phase;
        phase = 0;
      }
    }
    bool on = (idx % 2) == 0;
    Contour cur;
    if (on)
      cur.pts.push_back(P[0]);
    for (size_t i = 0; i + 1 < P.size(); ++i) {
      Pt a = P[i], b = P[i + 1];
      float segLen = len(a, b);
      Pt d = dirOf(a, b);
      float pos = 0;
      while (pos < segLen) {
        float step = std::min(remaining, segLen - pos);
        Pt pt{a.x + d.x * (pos + step), a.y + d.y * (pos + step)};
        if (on)
          cur.pts.push_back(pt);
        pos += step;
        remaining -= step;
        if (remaining <= 1e-6f) { // reached a dash/gap boundary
          if (on) {
            out.push_back(std::move(cur));
            cur = Contour{};
          }
          idx = (idx + 1) % pat.size();
          remaining = pat[idx];
          on = !on;
          if (on)
            cur.pts.push_back(pt);
        }
      }
    }
    if (on && !cur.pts.empty())
      out.push_back(std::move(cur));
  }

  float strokeScale_ = 1.0f;

  // Splits [startAngle, endAngle) into <=90-degree pieces and appends each
  // as a cubic Bezier (identical to the Windows backend's helper).
  void appendArc(float cx, float cy, float rx, float ry, float rotation,
                 float a0, float a1, bool ccw, bool asMove) {
    constexpr float kTwoPi = 6.28318530717959f;
    float delta = a1 - a0;
    if (!ccw) {
      while (delta < 0)
        delta += kTwoPi;
    } else {
      while (delta > 0)
        delta -= kTwoPi;
    }
    float cosR = std::cos(rotation), sinR = std::sin(rotation);
    auto mapPt = [&](float ux, float uy, float &px, float &py) {
      float ex = rx * ux, ey = ry * uy;
      px = cx + ex * cosR - ey * sinR;
      py = cy + ex * sinR + ey * cosR;
    };
    float p0x, p0y;
    mapPt(std::cos(a0), std::sin(a0), p0x, p0y);
    if (asMove)
      moveTo(p0x, p0y);
    else
      lineTo(p0x, p0y);
    if (std::abs(delta) < 1e-6f)
      return;
    int segCount = std::max(
        1, static_cast<int>(std::ceil(std::abs(delta) / (3.14159265f / 2))));
    float segAngle = delta / segCount;
    float ang = a0;
    for (int i = 0; i < segCount; ++i) {
      float ang1 = ang + segAngle;
      // Control-point length for a circular arc of angle (ang1 - ang): the
      // formula needs tan of HALF the sweep.
      float t = std::tan((ang1 - ang) / 2.0f);
      float alpha =
          std::sin(ang1 - ang) * (std::sqrt(4.0f + 3.0f * t * t) - 1.0f) / 3.0f;
      float e0x = std::cos(ang), e0y = std::sin(ang);
      float e1x = std::cos(ang1), e1y = std::sin(ang1);
      float d0x = -e0y, d0y = e0x;
      float d1x = -e1y, d1y = e1x;
      float c1ex = e0x + alpha * d0x, c1ey = e0y + alpha * d0y;
      float c2ex = e1x - alpha * d1x, c2ey = e1y - alpha * d1y;
      float c1x, c1y, c2x, c2y, ex1, ey1;
      mapPt(c1ex, c1ey, c1x, c1y);
      mapPt(c2ex, c2ey, c2x, c2y);
      mapPt(e1x, e1y, ex1, ey1);
      segs_.push_back(Seg::cubic(c1x, c1y, c2x, c2y, ex1, ey1));
      curX_ = ex1;
      curY_ = ey1;
      ang = ang1;
    }
  }

  // Where the layout's top-left goes so the string lands at (x,y) with the
  // current textAlign/textBaseline (same rules as the other backends).
  void textOrigin(float advance, float height, float baseline, float x, float y,
                  float &bx, float &by) const {
    bx = x;
    by = y;
    switch (textAlign_) {
    case TextAlign::Center:
      bx -= advance / 2.0f;
      break;
    case TextAlign::End:
      bx -= advance;
      break;
    default:
      break;
    }
    switch (textBaseline_) {
    case TextBaseline::Top:
      break;
    case TextBaseline::Middle:
      by -= height / 2.0f;
      break;
    case TextBaseline::Bottom:
      by -= height;
      break;
    case TextBaseline::Alphabetic:
    default:
      by -= baseline;
      break;
    }
  }

  // Glyph bitmaps are rasterized at the transform's scale (quantized, so
  // slightly different scales share cache entries) to stay crisp when the
  // canvas is zoomed; rotation and skew are applied by the quad.
  float textRasterScale() const {
    return std::clamp(std::round(scaleFactor() * 16.0f) / 16.0f, 0.25f, 16.0f);
  }
  std::string textKey(const std::string &text, const TextStyle &ts,
                      float scale) const {
    char head[160];
    std::snprintf(head, sizeof(head), "|%g|%d|%d|%d%d|%g|%g|%g|",
                  static_cast<double>(resolveStatic(ts.fontSize)),
                  static_cast<int>(resolveStatic(ts.fontWeight)),
                  static_cast<int>(resolveStatic(ts.fontStyle)),
                  ts.underline ? 1 : 0, ts.strikethrough ? 1 : 0,
                  static_cast<double>(ts.letterSpacing),
                  static_cast<double>(ts.lineHeight),
                  static_cast<double>(scale));
    return ts.fontFamily + head + text;
  }

  void drawTextImpl(const std::string &text, float x, float y, bool stroked) {
    if (text.empty())
      return;
    TextStyle ts = fontToTextStyle();
    if (stroked) {
      strokeTextOutline(text, ts, x, y);
      return;
    }
    const float s = textRasterScale();
    // Strings that may contain colour glyphs (emoji) are rasterized as RGBA
    // with the (solid) fill colour baked in, so emoji keep their own colours.
    // A gradient fill can't be baked; those draw as tinted silhouettes.
    const bool bake =
        !fillPaint_.isGradient && liteui_canvas_gl::mayHaveColorGlyphs(text);
    std::string key = textKey(text, ts, s);
    if (bake) {
      char suffix[40];
      std::snprintf(suffix, sizeof(suffix), "#%02x%02x%02x%02x",
                    fillPaint_.color.r, fillPaint_.color.g, fillPaint_.color.b,
                    fillPaint_.color.a);
      key += suffix;
    }
    liteui_canvas_gl::TextEntry e;
    if (!gl_.findText(key, e)) {
      liteui_canvas_gl::RasterText rt;
      if (!Gl::rasterizeText(
              text, ts, s, bake ? &fillPaint_.color : nullptr, rt) ||
          !gl_.addText(key, rt, e)) {
        warnOnce("fillText(): the text is too large for the glyph atlas; nothing drawn");
        return;
      }
    }
    if (e.w == 0)
      return; // nothing inked (e.g. only spaces)
    float bx, by;
    textOrigin(e.advance, e.height, e.baseline, x, y, bx, by);
    // With an axis-aligned transform, put the origin on a whole device pixel
    // so the glyph bitmap lands 1:1 on the pixel grid (crisp text).
    if (ctm_.b == 0 && ctm_.c == 0 && ctm_.a != 0 && ctm_.d != 0) {
      float ox, oy;
      ctm_.apply(bx, by, ox, oy);
      bx += (std::round(ox) - ox) / ctm_.a;
      by += (std::round(oy) - oy) / ctm_.d;
    }
    prepareNormal();
    gl_.setBlend(composite_);
    const float qx = bx + e.offX, qy = by + e.offY;
    const float qw = static_cast<float>(e.w) / s, qh = static_cast<float>(e.h) / s;
    if (hasShadow()) {
      gl_.setMask(e.color ? 3 : 1); // the glyph's silhouette, in shadow colour
      gl_.setPaintSolid();
      emitTexQuad(ctm_, qx + shadowOffsetX_, qy + shadowOffsetY_, qw, qh, e.u0,
                  e.v0, e.u1, e.v1, premul(shadowColor_));
    }
    gl_.setMask(e.color ? 2 : 1);
    Rgba c;
    if (e.color) { // paint is baked into the bitmap; only globalAlpha applies
      gl_.setPaintSolid();
      c = {globalAlpha_, globalAlpha_, globalAlpha_, globalAlpha_};
    } else {
      c = bindPaint(fillPaint_);
    }
    emitTexQuad(ctm_, qx, qy, qw, qh, e.u0, e.v0, e.u1, e.v1, c);
    gl_.setMask(0);
  }

  // strokeText traces the real glyph outlines with the normal stroker, so
  // lineWidth, joins, dashes, gradients, shadow and clip all apply. (The
  // Cairo and Windows backends only approximate this with offset copies.)
  void strokeTextOutline(const std::string &text, const TextStyle &ts, float x,
                         float y) {
    std::vector<liteui_canvas_gl::OutlineContour> oc;
    liteui_canvas_gl::TextBox box;
    if (!Gl::outlineText(text, ts, 0.1f / scaleFactor(), oc,
                                       box)) {
      warnOnce("strokeText(): the glyph outlines could not be obtained; nothing drawn");
      return;
    }
    float bx, by;
    textOrigin(box.advance, box.height, box.baseline, x, y, bx, by);
    std::vector<Contour> cs;
    for (const auto &o : oc) {
      Contour c;
      c.closed = o.closed;
      for (size_t i = 0; i + 1 < o.xy.size(); i += 2)
        c.pts.push_back({bx + o.xy[i], by + o.xy[i + 1]});
      cs.push_back(std::move(c));
    }
    strokeContours(cs);
  }

  TextStyle fontToTextStyle() const {
    TextStyle ts = font_;
    ts.wrap = TextWrap::NoWrap;
    return ts;
  }

  // One stderr line per distinct missing feature per process, so a canvas
  // that repaints every frame doesn't flood the log.
  static void warnOnce(const char *what) {
    static std::vector<std::string> seen;
    for (const auto &s : seen)
      if (s == what)
        return;
    seen.emplace_back(what);
    fprintf(stderr,
            "liteui [canvas GL]: %s\n",
            what);
  }

  Gl &gl_;
  float width_, height_;
  const View::Computed *imageCacheOwner_;

  Mat ctm_;
  Mat base_;                           // device scale; identity at dpr == 1
  float logicalW_ = 0, logicalH_ = 0; // width()/height(); width_/height_ are device px
  float dpr_ = 1.0f;
  Paint fillPaint_ = Paint::solid(Color{0, 0, 0, 255});
  Paint strokePaint_ = Paint::solid(Color{0, 0, 0, 255});
  float lineWidth_ = 1.0f;
  LineCap lineCap_ = LineCap::Butt;
  LineJoin lineJoin_ = LineJoin::Miter;
  float miterLimit_ = 10.0f;
  std::vector<float> dashes_;
  float dashOffset_ = 0.0f;
  float globalAlpha_ = 1.0f;
  CompositeOp composite_ = CompositeOp::SourceOver;
  ImageSampling imageSampling_ = ImageSampling::Smooth;
  Color shadowColor_{0, 0, 0, 0};
  float shadowOffsetX_ = 0.0f, shadowOffsetY_ = 0.0f;
  TextStyle font_;
  TextAlign textAlign_ = TextAlign::Start;
  TextBaseline textBaseline_ = TextBaseline::Alphabetic;

  std::vector<Seg> segs_;
  std::vector<bool> figureClosed_; // one entry per Move, parallel order
  float curX_ = 0, curY_ = 0, startX_ = 0, startY_ = 0;

  int clipLevel_ = 0; // current clip nesting (see the stencil layout)
  std::vector<State> stack_;
};

using CanvasContextImpl = GlCanvasContext<liteui_canvas_gl::Renderer>;

// Instantiated in gl_canvas_context.cpp.
extern template class GlCanvasContext<liteui_canvas_gl::Renderer>;
