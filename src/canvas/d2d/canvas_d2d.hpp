#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>
#include "liteui/core/color.hpp"
#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_texture.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/layout/view.hpp"
#include "liteui/widgets/text.hpp"

#if defined(_WIN32)
#include "platform/win32_common.hpp"
#endif

#if defined(_WIN32)
// The window's GPU copies of the app's Textures (see CanvasTexture): one
// ID2D1Bitmap1 each, on the window's device context, kept current by
// CopyFromMemory of just the changed rectangles. Dropped (not rebuilt) when
// the device goes away; the next draw recreates each from the CanvasTexture's CPU
// copy. UI thread only.
class D2DTextureCache {
public:
  struct Bmp {
    ID2D1Bitmap1 *bmp = nullptr;
    bool bgra = false; // created as BGRA because RGBA bitmaps were refused
  };
  ID2D1Bitmap1 * get(ID2D1DeviceContext *dc,
                    const std::shared_ptr<CanvasTexture> &t);
  void clear();

private:
  static std::vector<uint8_t> swizzled(const std::vector<uint8_t> &rgba);
  liteui_texture::TextureTable<Bmp> table_;
};

class CanvasContextImpl : public CanvasContext {
public:
  // `dc` is a Direct2D device context (from the window's Direct3D 11
  // device) whose target the caller has already set to `target` — a GPU
  // texture sized exactly to the canvas node's inner (padding-excluded)
  // content box — and BeginDraw()'d and cleared to transparent (see
  // LiteUI::ensureCanvasTarget). `width`/`height` mirror that box's size
  // so the app can query it back via width()/height() without
  // hand-computing it. `imageCacheOwner`, when non-null, is the canvas
  // node's own View::Computed: drawImage() uses its cachedImageBitmap slot
  // to skip re-uploading the same CanvasImage on a repeat draw, and
  // getImageData() keeps its CPU readback texture in canvasStaging. Left
  // null for any CanvasContext not backed by a persistent per-node
  // Computed, in which case both fall back to uncached, per-call
  // resources.
  CanvasContextImpl(ID2D1DeviceContext *dc, ID2D1Bitmap1 *target, float width,
                    float height,
                    const View::Computed *imageCacheOwner = nullptr)
      : rt_(dc), dc_(dc), target_(target), width_(width), height_(height),
        imageCacheOwner_(imageCacheOwner) {
    rt_->GetFactory(&factory_);
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    applyBlend();
  }
  ~CanvasContextImpl();
  CanvasContextImpl(const CanvasContextImpl &) = delete;
  CanvasContextImpl &operator=(const CanvasContextImpl &) = delete;

  float width() const { return width_; }
  float height() const { return height_; }
  float devicePixelRatio() const {
    float dx = 96.0f, dy = 96.0f;
    rt_->GetDpi(&dx, &dy);
    return dx / 96.0f;
  }
  int pixelWidth() const {
    return target_ ? static_cast<int>(target_->GetPixelSize().width)
                   : static_cast<int>(std::ceil(width_));
  }
  int pixelHeight() const {
    return target_ ? static_cast<int>(target_->GetPixelSize().height)
                   : static_cast<int>(std::ceil(height_));
  }

  // ---- state stack ----
  void save();
  void restore();

  // ---- transform ----
  void translate(float x, float y) {
    transform_ = D2D1::Matrix3x2F::Translation(x, y) * transform_;
  }
  void rotate(float radians) {
    transform_ =
        D2D1::Matrix3x2F::Rotation(radians * 180.0f / std::numbers::pi_v<float>) *
        transform_;
  }
  void scale(float sx, float sy) {
    transform_ = D2D1::Matrix3x2F::Scale(sx, sy) * transform_;
  }
  void transformBy(float a, float b, float c, float d, float e, float f) {
    transform_ = D2D1::Matrix3x2F(a, b, c, d, e, f) * transform_;
  }
  void setTransform(float a, float b, float c, float d, float e, float f) {
    transform_ = D2D1::Matrix3x2F(a, b, c, d, e, f);
  }
  void resetTransform() { transform_ = D2D1::Matrix3x2F::Identity(); }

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
  // See the Canvas limitations note: Direct2D's primitive blend modes
  // only cover SourceOver, Copy and Lighter (additive); every other
  // operator draws as SourceOver on Windows.
  void setGlobalCompositeOperation(CompositeOp op) {
    composite_ = op;
    applyBlend();
  }
  void setImageSampling(ImageSampling mode) { imageSampling_ = mode; }
  void setShadow(Color color, float /*blurPx, unsupported: unblurred*/,
                 float offsetX, float offsetY) {
    shadowColor_ = color;
    shadowOffsetX_ = offsetX;
    shadowOffsetY_ = offsetY;
  }
  void setFont(const std::string &family, float sizePx,
               FontWeight weight = FontWeight::Regular,
               FontStyle style = FontStyle::Normal);
  void setTextAlign(TextAlign a) { textAlign_ = a; }
  void setTextBaseline(TextBaseline b) { textBaseline_ = b; }

  // ---- path building ----
  // Mirrors HTML canvas path semantics: fill()/stroke()/clip() below do
  // NOT clear the current path (only beginPath() does), so the same
  // shape can be filled then stroked, or extended with more segments,
  // across multiple calls.
  void beginPath() {
    segs_.clear();
    figureClosed_.clear();
    curX_ = curY_ = startX_ = startY_ = 0;
  }
  void closePath();
  void moveTo(float x, float y);
  void lineTo(float x, float y);
  void quadraticCurveTo(float cpx, float cpy, float x, float y);
  void bezierCurveTo(float c1x, float c1y, float c2x, float c2y, float x,
                     float y);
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
  void arcTo(float x1, float y1, float x2, float y2, float radius);
  void rect(float x, float y, float w, float h);
  void roundRect(float x, float y, float w, float h, float radius);

  // ---- drawing ----
  void fill(FillRule rule = FillRule::NonZero);
  void stroke();
  void clip(FillRule rule = FillRule::NonZero);
  void fillRect(float x, float y, float w, float h);
  void strokeRect(float x, float y, float w, float h);
  // A true, transform-aware sub-rectangle clear (see the Canvas
  // limitations note at the top of this section). Done on the GPU as a
  // fill of transparent black with the COPY primitive blend, which
  // replaces the destination instead of blending with it: the rectangle
  // goes through the current transform and clip like any other shape, and
  // a rotated/skewed edge is antialiased.
  void clearRect(float x, float y, float w, float h);

  // ---- text ----
  TextMetricsResult measureText(const std::string &text);
  void fillText(const std::string &text, float x, float y,
                float maxWidth = -1) {
    drawTextImpl(text, x, y, maxWidth, false);
  }
  void strokeText(const std::string &text, float x, float y,
                  float maxWidth = -1) {
    drawTextImpl(text, x, y, maxWidth, true);
  }

  // ---- images ----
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
  // Draws `img`, converting+uploading it to a fresh ID2D1Bitmap first
  // unless imageCacheOwner_ already has one cached for this exact pixel
  // buffer (see the constructor's comment and makeBitmap's). Caching is
  // keyed on img.pixels.data()+size+width+height rather than any explicit
  // "did this change" flag the app sets — CanvasImage carries no such
  // flag — so it's a heuristic: it correctly detects a brand new image (a
  // new allocation, e.g. every AdjustmentSet::applyTo() call) or a resized
  // one (reallocates), which covers ordinary usage, but it would miss
  // pixel values changed in place at the SAME address and size without an
  // intervening resize. No code in this file mutates a CanvasImage that
  // way between drawImage calls; an app that does would need to force a
  // miss itself (e.g. by giving the image a fresh pixels vector).
  void drawImage(const CanvasImage &img, float sx, float sy, float sw, float sh,
                 float dx, float dy, float dw, float dh);

  // ---- app-owned textures ----
  void drawTexture(const std::shared_ptr<CanvasTexture> &t, float dx, float dy);
  void drawTexture(const std::shared_ptr<CanvasTexture> &t, float dx, float dy,
                   float dw, float dh) {
    if (t)
      drawTexture(t, 0, 0, static_cast<float>(t->width()),
                  static_cast<float>(t->height()), dx, dy, dw, dh);
  }
  // Set by the window before onPaint; without it drawTexture draws nothing.
  void setTextureCache(D2DTextureCache *c) { textures_ = c; }
  // Same geometry, cropping and filtering as drawImage(); the bitmap is the
  // CanvasTexture's own (see D2DTextureCache), updated by rectangle.
  void drawTexture(const std::shared_ptr<CanvasTexture> &t, float sx, float sy,
                   float sw, float sh, float dx, float dy, float dw, float dh);
  D2DTextureCache *textures_ = nullptr;

  // ---- pixel data ----
  // Fully supported (see the Canvas limitations note). The canvas lives in
  // a GPU texture, which can't be mapped directly, so this flushes the
  // drawing issued so far, copies the requested region into a CPU-readable
  // staging texture and maps that. Like the Cairo/Linux backend, and per
  // the HTML canvas spec, this ignores the current transform and reads raw
  // device pixels; pixels are premultiplied BGRA on the GPU and are
  // un-premultiplied into CanvasImage's straight RGBA here, mirroring the
  // Cairo path exactly. Returns std::nullopt only if there's no backing
  // texture at all (shouldn't happen for a real canvas node).
  std::optional<CanvasImage> getImageData(float x, float y, float w, float h);
  // putImageData ignores the current transform and paints the pixels
  // directly at (dx,dy), matching HTML canvas semantics.
  void putImageData(const CanvasImage &img, float dx, float dy);

private:
  // ---- internal path representation ----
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
      p.isGradient = false;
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
    D2D1_MATRIX_3X2_F transform;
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
    size_t clipDepth;
  };

  static Color colorOf(const Paint &p);

  void ensureFigure() {
    if (figureClosed_.empty())
      moveTo(curX_, curY_);
  }

  // Splits [startAngle, endAngle) into <=90-degree pieces and appends
  // each as a cubic Bezier via the standard circular-arc kappa
  // approximation, applied in a unit circle then mapped through
  // rotation+non-uniform-scale+translate — this is what lets the same
  // helper serve arc(), ellipse(), arcTo(), and roundRect()'s corners.
  void appendArc(float cx, float cy, float rx, float ry, float rotation,
                 float a0, float a1, bool ccw, bool asMove);

  static D2D1_FILL_MODE toFillMode(FillRule rule) {
    return rule == FillRule::EvenOdd ? D2D1_FILL_MODE_ALTERNATE
                                     : D2D1_FILL_MODE_WINDING;
  }

  ID2D1PathGeometry * buildGeometry(D2D1_FILL_MODE fillMode);

  ID2D1Brush * makeBrush(const Paint &p);

  template <class Fn> void drawShadowThenReal(Fn drawFn, const Paint &paint) {
    if (shadowColor_.a > 0 && (shadowOffsetX_ != 0 || shadowOffsetY_ != 0)) {
      D2D1_MATRIX_3X2_F saved = transform_;
      rt_->SetTransform(
          D2D1::Matrix3x2F::Translation(shadowOffsetX_, shadowOffsetY_) *
          transform_);
      ID2D1Brush *shadowBrush = makeBrush(Paint::solid(shadowColor_));
      if (shadowBrush) {
        drawFn(shadowBrush);
        shadowBrush->Release();
      }
      rt_->SetTransform(saved);
    }
    ID2D1Brush *brush = makeBrush(paint);
    if (brush) {
      drawFn(brush);
      brush->Release();
    }
  }

  ID2D1StrokeStyle * makeStrokeStyle();

  ID2D1Bitmap * makeBitmap(const CanvasImage &img);
  TextStyle fontToTextStyle() const {
    TextStyle ts = font_;
    ts.wrap = TextWrap::NoWrap;
    return ts;
  }

  // maxWidth is accepted for API familiarity with HTML canvas but not
  // currently applied (no horizontal squeeze-to-fit is performed).
  void drawTextImpl(const std::string &text, float x, float y, float,
                    bool stroked);

  // Maps globalCompositeOperation onto Direct2D's primitive blend modes
  // (the only three it has that correspond to a canvas operator).
  void applyBlend();

  // Not owned. rt_ and dc_ are the same object: rt_ is its
  // ID2D1RenderTarget face (what all the v1-style drawing calls above go
  // through), dc_ its ID2D1DeviceContext face (primitive blend, 1.1
  // bitmaps).
  ID2D1RenderTarget *rt_;
  ID2D1DeviceContext *dc_;
  // Not owned — the canvas node's GPU texture (Computed::canvasBitmap),
  // which outlives any single CanvasContext.
  ID2D1Bitmap1 *target_;
  ID2D1Factory *factory_ = nullptr;
  float width_, height_;
  // Not owned — lifetime is the canvas node's own Computed (see the
  // constructor's comment). Null when there's no per-node cache to use.
  const View::Computed *imageCacheOwner_ = nullptr;

  D2D1_MATRIX_3X2_F transform_ = D2D1::Matrix3x2F::Identity();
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

  std::vector<ID2D1Layer *> clipLayers_;
  std::vector<State> stack_;
};
#endif // _WIN32
