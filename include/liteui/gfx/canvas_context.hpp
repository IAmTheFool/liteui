#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "liteui/core/color.hpp"
#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_texture.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/widgets/text.hpp"

// ---------------- Canvas: retained, immediate-mode-style 2D drawing
// ----------------
//
// Canvas is deliberately modeled after the HTML5 <canvas> 2D context: the
// app gets a CanvasContext and calls familiar methods (moveTo/lineTo/arc/
// fill/stroke/fillText/drawImage/...) on it. Unlike HTML canvas, the app
// never touches raw pixels directly except via getImageData/putImageData —
// everything else is vector drawing, matching what Direct2D (Windows) and
// Cairo (Linux) both do natively.
//
// CanvasContext's public methods are declared below. The platform backends
// (CanvasContextImpl, inside the compiled library, one per
// #if defined(_WIN32) branch) wrap either an ID2D1RenderTarget or the OpenGL ES
// renderer directly rather than going through a virtual interface — consistent
// with this file's "no vtable" design. Both backends implement the exact same
// public method surface, so app code that only calls CanvasContext's public
// API compiles unchanged on either platform.
//
// Known limitations:
//  - Image decoding is PNG and JPEG only (liteui_image: libpng / libjpeg on
//    Linux, WIC on Windows); CanvasImage just wraps decoded RGBA8 pixels.
//    Other formats are up to the app.
//  - getImageData and clearRect are fully supported on BOTH platforms.
//    On Windows every canvas node renders on the GPU: its backing store is
//    an ID2D1Bitmap1 render-target texture on the window's Direct3D 11
//    device (Direct2D 1.1 drawing through that device). clearRect is a
//    clipped, antialiased D2D1_PRIMITIVE_BLEND_COPY fill of transparent
//    black, so it honours the current transform exactly like Cairo's
//    CAIRO_OPERATOR_CLEAR. getImageData copies the requested region into a
//    CPU-readable staging texture and maps it: that is a GPU->CPU readback
//    (it flushes pending work), so avoid calling it many times per frame.
//    putImageData and drawImage work on both platforms as before.
//  - Linux Canvas rendering runs on the GPU: every canvas node is an
//    OpenGL ES 3.0 texture (EGL context, MSAA when available) drawn with
//    batched shaders, stencil-based fills/clips, and a shared glyph atlas
//    for text. It is the only Linux Canvas backend. On it:
//      * globalCompositeOperation supports all twelve operators (Multiply
//        reads back the canvas drawn so far, so it costs one copy of the
//        canvas per shape; the others are plain GPU blending).
//      * strokeText strokes the true glyph outlines (the Windows backend
//        approximates it with offset copies).
//      * colour (emoji) glyphs keep their own colours in fillText when the
//        fill is a solid colour; with a gradient fill they draw as
//        silhouettes tinted by the gradient.
//      * a lost GL context (EGL_CONTEXT_LOST) is recovered automatically:
//        the context, programs and every canvas/text texture are rebuilt.
//  - On Windows, Direct2D's primitive blend modes only cover SourceOver,
//    Copy and Lighter (additive), so those three work and every other
//    globalCompositeOperation falls back to SourceOver.
//  - Radial gradients use the full two-circle model exactly on Linux (the GL
//    shader); Direct2D only models a single circle plus a focal point, so
//    the inner-radius stop is approximated there by rescaling stop
//    offsets rather than drawn exactly.
//  - Shadows are a simple flat-color, unblurred offset copy (no Gaussian
//    blur).
//  - On Windows, strokeText approximates a
//    stroked glyph outline by drawing the fill text in the stroke color,
//    nudged in a ring of directions — it is not a true outline of the
//    glyph contours. (The GL backend does trace the real outlines.)
//  - fillText/strokeText's maxWidth parameter is accepted for API
//    familiarity but currently unused (no horizontal squeeze-to-fit).

// Drawing surface handed to a Canvas's onPaint. Modeled after the HTML5 2D
// context. Only declared here; the implementation lives in the
// compiled library (src/).
class CanvasContext {
public:
  struct TextMetricsResult {
    float width;
  };
  float width() const;
  float height() const;
  // Device pixels per logical unit of the surface being drawn on (1 on a
  // 96-dpi display, 2 on a 200% one, 1.25 ...). width()/height() and all
  // drawing coordinates stay logical; the backing store is
  // pixelWidth() x pixelHeight() device pixels. getImageData/putImageData
  // address those raw device pixels, ignoring the transform.
  float devicePixelRatio() const;
  int pixelWidth() const;
  int pixelHeight() const;
  void save();
  void restore();
  void translate(float x, float y);
  void rotate(float radians);
  void scale(float sx, float sy);
  void transformBy(float a, float b, float c, float d, float e, float f);
  void setTransform(float a, float b, float c, float d, float e, float f);
  void resetTransform();
  void setFillColor(Color c);
  void setFillGradient(const CanvasGradient &g);
  void setStrokeColor(Color c);
  void setStrokeGradient(const CanvasGradient &g);
  void setLineWidth(float w);
  void setLineCap(LineCap c);
  void setLineJoin(LineJoin j);
  void setMiterLimit(float m);
  void setLineDash(const std::vector<float> &dashes);
  void setLineDashOffset(float offset);
  void setGlobalAlpha(float a);
  void setGlobalCompositeOperation(CompositeOp op);
  // How drawImage() filters the source (see ImageSampling). Default Smooth.
  void setImageSampling(ImageSampling mode);
  void setShadow(Color color, float blurPx, float offsetX, float offsetY);
  void setFont(const std::string &family, float sizePx,
               FontWeight weight = FontWeight::Regular,
               FontStyle style = FontStyle::Normal);
  void setTextAlign(TextAlign a);
  void setTextBaseline(TextBaseline b);
  void beginPath();
  void closePath();
  void moveTo(float x, float y);
  void lineTo(float x, float y);
  void quadraticCurveTo(float cpx, float cpy, float x, float y);
  void bezierCurveTo(float c1x, float c1y, float c2x, float c2y, float x,
                     float y);
  void arc(float cx, float cy, float r, float startAngle, float endAngle,
           bool ccw = false);
  void arcTo(float x1, float y1, float x2, float y2, float radius);
  void ellipse(float cx, float cy, float rx, float ry, float rotation,
               float startAngle, float endAngle, bool ccw = false);
  void rect(float x, float y, float w, float h);
  void roundRect(float x, float y, float w, float h, float radius);
  void fill(FillRule rule = FillRule::NonZero);
  void stroke();
  void clip(FillRule rule = FillRule::NonZero);
  void fillRect(float x, float y, float w, float h);
  void strokeRect(float x, float y, float w, float h);
  void clearRect(float x, float y, float w, float h);
  TextMetricsResult measureText(const std::string &text);
  void fillText(const std::string &text, float x, float y, float maxWidth = -1);
  void strokeText(const std::string &text, float x, float y,
                  float maxWidth = -1);
  void drawImage(const CanvasImage &img, float dx, float dy);
  void drawImage(const CanvasImage &img, float dx, float dy, float dw,
                 float dh);
  void drawImage(const CanvasImage &img, float sx, float sy, float sw, float sh,
                 float dx, float dy, float dw, float dh);
  std::optional<CanvasImage> getImageData(float x, float y, float w, float h);
  void putImageData(const CanvasImage &img, float dx, float dy);

  // ---- App-owned textures (see CanvasTexture) ----
  // Like drawImage(), but the source is a CanvasTexture the app updates in
  // place: only the rectangles changed since the last draw are uploaded, and
  // the current pixels are always what is drawn. The source rectangle (sx, sy,
  // sw, sh) is in texture pixels and crops, the destination in logical units;
  // transform, clip, globalAlpha, the composite operation and
  // setImageSampling() all apply. A null, invalid or too-large texture draws
  // nothing.
  void drawTexture(const std::shared_ptr<CanvasTexture> &tex, float dx,
                   float dy);
  void drawTexture(const std::shared_ptr<CanvasTexture> &tex, float dx,
                   float dy, float dw, float dh);
  void drawTexture(const std::shared_ptr<CanvasTexture> &tex, float sx,
                   float sy, float sw, float sh, float dx, float dy, float dw,
                   float dh);

  // ---- Partial redraw (see Canvas::damage) ----
  // True when this onPaint call must repaint the WHOLE canvas: the first
  // paint, a resize, a device/context loss, or reported damage that covers
  // the whole canvas. The surface has been cleared to transparent.
  bool isFullRepaint() const { return fullRepaint_; }
  // The region this call must repaint, in logical units. For a partial
  // repaint it is already cleared to transparent, drawing is clipped to it,
  // and pixels outside it keep their previous contents (so repaint everything
  // that intersects it, nothing else is required). It is the invalidated box
  // rounded outward to whole device pixels. For a full repaint it is
  // (0, 0, width(), height()).
  DirtyRect damage() const {
    return fullRepaint_ ? DirtyRect{0, 0, width(), height()} : damage_;
  }

protected:
  // Only the library creates these (as the base of its platform backend).
  CanvasContext() = default;
  ~CanvasContext() = default;
  CanvasContext(const CanvasContext &) = delete;
  CanvasContext &operator=(const CanvasContext &) = delete;

private:
  friend class LiteUIImpl; // sets the damage state before calling onPaint
  void setDamageState(const DirtyRect &r, bool full) {
    damage_ = r;
    fullRepaint_ = full;
  }
  DirtyRect damage_;
  bool fullRepaint_ = true;
};
