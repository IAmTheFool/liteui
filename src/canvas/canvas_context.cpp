// src/canvas/canvas_context.cpp
//
// The public CanvasContext methods: thin forwarders to the platform's
// CanvasContextImpl (see canvas_impl.hpp).

#include <liteui/gfx/canvas_context.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "liteui/core/color.hpp"
#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_texture.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/widgets/text.hpp"
#include "canvas/canvas_impl.hpp"

float CanvasContext::width() const {
  return static_cast<const CanvasContextImpl *>(this)->width();
}
float CanvasContext::height() const {
  return static_cast<const CanvasContextImpl *>(this)->height();
}
float CanvasContext::devicePixelRatio() const {
  return static_cast<const CanvasContextImpl *>(this)->devicePixelRatio();
}
int CanvasContext::pixelWidth() const {
  return static_cast<const CanvasContextImpl *>(this)->pixelWidth();
}
int CanvasContext::pixelHeight() const {
  return static_cast<const CanvasContextImpl *>(this)->pixelHeight();
}
void CanvasContext::save() { static_cast<CanvasContextImpl *>(this)->save(); }
void CanvasContext::restore() {
  static_cast<CanvasContextImpl *>(this)->restore();
}
void CanvasContext::translate(float x, float y) {
  static_cast<CanvasContextImpl *>(this)->translate(x, y);
}
void CanvasContext::rotate(float radians) {
  static_cast<CanvasContextImpl *>(this)->rotate(radians);
}
void CanvasContext::scale(float sx, float sy) {
  static_cast<CanvasContextImpl *>(this)->scale(sx, sy);
}
void CanvasContext::transformBy(float a, float b, float c, float d, float e,
                                float f) {
  static_cast<CanvasContextImpl *>(this)->transformBy(a, b, c, d, e, f);
}
void CanvasContext::setTransform(float a, float b, float c, float d, float e,
                                 float f) {
  static_cast<CanvasContextImpl *>(this)->setTransform(a, b, c, d, e, f);
}
void CanvasContext::resetTransform() {
  static_cast<CanvasContextImpl *>(this)->resetTransform();
}
void CanvasContext::setFillColor(Color c) {
  static_cast<CanvasContextImpl *>(this)->setFillColor(c);
}
void CanvasContext::setFillGradient(const CanvasGradient &g) {
  static_cast<CanvasContextImpl *>(this)->setFillGradient(g);
}
void CanvasContext::setStrokeColor(Color c) {
  static_cast<CanvasContextImpl *>(this)->setStrokeColor(c);
}
void CanvasContext::setStrokeGradient(const CanvasGradient &g) {
  static_cast<CanvasContextImpl *>(this)->setStrokeGradient(g);
}
void CanvasContext::setLineWidth(float w) {
  static_cast<CanvasContextImpl *>(this)->setLineWidth(w);
}
void CanvasContext::setLineCap(LineCap c) {
  static_cast<CanvasContextImpl *>(this)->setLineCap(c);
}
void CanvasContext::setLineJoin(LineJoin j) {
  static_cast<CanvasContextImpl *>(this)->setLineJoin(j);
}
void CanvasContext::setMiterLimit(float m) {
  static_cast<CanvasContextImpl *>(this)->setMiterLimit(m);
}
void CanvasContext::setLineDash(const std::vector<float> &dashes) {
  static_cast<CanvasContextImpl *>(this)->setLineDash(dashes);
}
void CanvasContext::setLineDashOffset(float offset) {
  static_cast<CanvasContextImpl *>(this)->setLineDashOffset(offset);
}
void CanvasContext::setGlobalAlpha(float a) {
  static_cast<CanvasContextImpl *>(this)->setGlobalAlpha(a);
}
void CanvasContext::setGlobalCompositeOperation(CompositeOp op) {
  static_cast<CanvasContextImpl *>(this)->setGlobalCompositeOperation(op);
}
void CanvasContext::setImageSampling(ImageSampling mode) {
  static_cast<CanvasContextImpl *>(this)->setImageSampling(mode);
}
void CanvasContext::setShadow(Color color, float blurPx, float offsetX,
                              float offsetY) {
  static_cast<CanvasContextImpl *>(this)->setShadow(color, blurPx, offsetX,
                                                    offsetY);
}
void CanvasContext::setFont(const std::string &family, float sizePx,
                            FontWeight weight, FontStyle style) {
  static_cast<CanvasContextImpl *>(this)->setFont(family, sizePx, weight,
                                                  style);
}
void CanvasContext::setTextAlign(TextAlign a) {
  static_cast<CanvasContextImpl *>(this)->setTextAlign(a);
}
void CanvasContext::setTextBaseline(TextBaseline b) {
  static_cast<CanvasContextImpl *>(this)->setTextBaseline(b);
}
void CanvasContext::beginPath() {
  static_cast<CanvasContextImpl *>(this)->beginPath();
}
void CanvasContext::closePath() {
  static_cast<CanvasContextImpl *>(this)->closePath();
}
void CanvasContext::moveTo(float x, float y) {
  static_cast<CanvasContextImpl *>(this)->moveTo(x, y);
}
void CanvasContext::lineTo(float x, float y) {
  static_cast<CanvasContextImpl *>(this)->lineTo(x, y);
}
void CanvasContext::quadraticCurveTo(float cpx, float cpy, float x, float y) {
  static_cast<CanvasContextImpl *>(this)->quadraticCurveTo(cpx, cpy, x, y);
}
void CanvasContext::bezierCurveTo(float c1x, float c1y, float c2x, float c2y,
                                  float x, float y) {
  static_cast<CanvasContextImpl *>(this)->bezierCurveTo(c1x, c1y, c2x, c2y, x,
                                                        y);
}
void CanvasContext::arc(float cx, float cy, float r, float startAngle,
                        float endAngle, bool ccw) {
  static_cast<CanvasContextImpl *>(this)->arc(cx, cy, r, startAngle, endAngle,
                                              ccw);
}
void CanvasContext::arcTo(float x1, float y1, float x2, float y2,
                          float radius) {
  static_cast<CanvasContextImpl *>(this)->arcTo(x1, y1, x2, y2, radius);
}
void CanvasContext::ellipse(float cx, float cy, float rx, float ry,
                            float rotation, float startAngle, float endAngle,
                            bool ccw) {
  static_cast<CanvasContextImpl *>(this)->ellipse(cx, cy, rx, ry, rotation,
                                                  startAngle, endAngle, ccw);
}
void CanvasContext::rect(float x, float y, float w, float h) {
  static_cast<CanvasContextImpl *>(this)->rect(x, y, w, h);
}
void CanvasContext::roundRect(float x, float y, float w, float h,
                              float radius) {
  static_cast<CanvasContextImpl *>(this)->roundRect(x, y, w, h, radius);
}
void CanvasContext::fill(FillRule rule) {
  static_cast<CanvasContextImpl *>(this)->fill(rule);
}
void CanvasContext::stroke() {
  static_cast<CanvasContextImpl *>(this)->stroke();
}
void CanvasContext::clip(FillRule rule) {
  static_cast<CanvasContextImpl *>(this)->clip(rule);
}
void CanvasContext::fillRect(float x, float y, float w, float h) {
  static_cast<CanvasContextImpl *>(this)->fillRect(x, y, w, h);
}
void CanvasContext::strokeRect(float x, float y, float w, float h) {
  static_cast<CanvasContextImpl *>(this)->strokeRect(x, y, w, h);
}
void CanvasContext::clearRect(float x, float y, float w, float h) {
  static_cast<CanvasContextImpl *>(this)->clearRect(x, y, w, h);
}
CanvasContext::TextMetricsResult
CanvasContext::measureText(const std::string &text) {
  return static_cast<CanvasContextImpl *>(this)->measureText(text);
}
void CanvasContext::fillText(const std::string &text, float x, float y,
                             float maxWidth) {
  static_cast<CanvasContextImpl *>(this)->fillText(text, x, y, maxWidth);
}
void CanvasContext::strokeText(const std::string &text, float x, float y,
                               float maxWidth) {
  static_cast<CanvasContextImpl *>(this)->strokeText(text, x, y, maxWidth);
}
void CanvasContext::drawImage(const CanvasImage &img, float dx, float dy) {
  static_cast<CanvasContextImpl *>(this)->drawImage(img, dx, dy);
}
void CanvasContext::drawImage(const CanvasImage &img, float dx, float dy,
                              float dw, float dh) {
  static_cast<CanvasContextImpl *>(this)->drawImage(img, dx, dy, dw, dh);
}
void CanvasContext::drawImage(const CanvasImage &img, float sx, float sy,
                              float sw, float sh, float dx, float dy, float dw,
                              float dh) {
  static_cast<CanvasContextImpl *>(this)->drawImage(img, sx, sy, sw, sh, dx, dy,
                                                    dw, dh);
}
std::optional<CanvasImage> CanvasContext::getImageData(float x, float y,
                                                       float w, float h) {
  return static_cast<CanvasContextImpl *>(this)->getImageData(x, y, w, h);
}
void CanvasContext::putImageData(const CanvasImage &img, float dx, float dy) {
  static_cast<CanvasContextImpl *>(this)->putImageData(img, dx, dy);
}
void CanvasContext::drawTexture(const std::shared_ptr<CanvasTexture> &tex, float dx,
                                float dy) {
  static_cast<CanvasContextImpl *>(this)->drawTexture(tex, dx, dy);
}
void CanvasContext::drawTexture(const std::shared_ptr<CanvasTexture> &tex, float dx,
                                float dy, float dw, float dh) {
  static_cast<CanvasContextImpl *>(this)->drawTexture(tex, dx, dy, dw, dh);
}
void CanvasContext::drawTexture(const std::shared_ptr<CanvasTexture> &tex, float sx,
                                float sy, float sw, float sh, float dx,
                                float dy, float dw, float dh) {
  static_cast<CanvasContextImpl *>(this)->drawTexture(tex, sx, sy, sw, sh, dx,
                                                      dy, dw, dh);
}

// ---- public LiteUI handle -> platform implementation ----
