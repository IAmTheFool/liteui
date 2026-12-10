// src/canvas/d2d/canvas_d2d.cpp

// Canvas 2D context on Windows: Direct2D.

#include "canvas/d2d/canvas_d2d.hpp"
#include "platform/win32_common.hpp"
#include "text/text_platform.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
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
#include "liteui/widgets/text.hpp"
#include "text/text_backend.hpp"

ID2D1Bitmap1 * D2DTextureCache::get(ID2D1DeviceContext *dc,
                    const std::shared_ptr<CanvasTexture> &t) {
    table_.sweep([](Bmp &b) {
      if (b.bmp)
        b.bmp->Release();
    });
    auto *e = table_.sync(
        t,
        [dc](const CanvasTexture &tx, const CanvasTexture::Patch &full, Bmp &out) {
          // RGBA premultiplied is what the CanvasTexture stores, so try it first
          // (no per-pixel work); fall back to BGRA with a swizzle.
          for (int attempt = 0; attempt < 2; ++attempt) {
            const bool bgra = attempt == 1;
            std::vector<uint8_t> sw;
            const uint8_t *data = full.px.data();
            if (bgra) {
              sw = swizzled(full.px);
              data = sw.data();
            }
            D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(bgra ? DXGI_FORMAT_B8G8R8A8_UNORM
                                       : DXGI_FORMAT_R8G8B8A8_UNORM,
                                  D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.0f, 96.0f); // explicit: 0 would inherit the context's dpi
            ID2D1Bitmap1 *b = nullptr;
            if (SUCCEEDED(dc->CreateBitmap(
                    D2D1::SizeU(static_cast<UINT32>(tx.width()),
                                static_cast<UINT32>(tx.height())),
                    data, static_cast<UINT32>(tx.width()) * 4, &props, &b)) &&
                b) {
              out.bmp = b;
              out.bgra = bgra;
              return true;
            }
          }
          return false;
        },
        [](Bmp &b, const CanvasTexture::Patch &p) {
          if (!b.bmp)
            return;
          std::vector<uint8_t> sw;
          const uint8_t *data = p.px.data();
          if (b.bgra) {
            sw = swizzled(p.px);
            data = sw.data();
          }
          const D2D1_RECT_U r =
              D2D1::RectU(static_cast<UINT32>(p.x), static_cast<UINT32>(p.y),
                          static_cast<UINT32>(p.x + p.w),
                          static_cast<UINT32>(p.y + p.h));
          b.bmp->CopyFromMemory(&r, data, static_cast<UINT32>(p.w) * 4);
        });
    return e ? e->handle.bmp : nullptr;
  }

void D2DTextureCache::clear() {
    table_.clear([](Bmp &b) {
      if (b.bmp)
        b.bmp->Release();
    });
  }

std::vector<uint8_t> D2DTextureCache::swizzled(const std::vector<uint8_t> &rgba) {
    std::vector<uint8_t> out(rgba);
    for (size_t i = 0; i + 3 < out.size(); i += 4)
      std::swap(out[i], out[i + 2]);
    return out;
  }

CanvasContextImpl::~CanvasContextImpl() {
    // Leave the device context's layer stack balanced even if onPaint
    // forgot to restore() every save()/clip() — an imbalanced PushLayer
    // would make the caller's EndDraw() fail.
    while (!clipLayers_.empty()) {
      rt_->PopLayer();
      clipLayers_.back()->Release();
      clipLayers_.pop_back();
    }
    // The device context is shared by every canvas node, so don't leak
    // this canvas's blend mode into the next one.
    dc_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
    if (factory_)
      factory_->Release();
  }

void CanvasContextImpl::save() {
    State s;
    s.transform = transform_;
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
    s.clipDepth = clipLayers_.size();
    stack_.push_back(std::move(s));
  }

void CanvasContextImpl::restore() {
    if (stack_.empty())
      return;
    State s = std::move(stack_.back());
    stack_.pop_back();
    while (clipLayers_.size() > s.clipDepth) {
      rt_->PopLayer();
      clipLayers_.back()->Release();
      clipLayers_.pop_back();
    }
    transform_ = s.transform;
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
    applyBlend();
    shadowColor_ = s.shadowColor;
    shadowOffsetX_ = s.shadowOffsetX;
    shadowOffsetY_ = s.shadowOffsetY;
    font_ = s.font;
    textAlign_ = s.textAlign;
    textBaseline_ = s.textBaseline;
  }

void CanvasContextImpl::setFont(const std::string &family, float sizePx,
               FontWeight weight,
               FontStyle style) {
    font_.fontFamily = family;
    font_.fontSize = sizePx;
    font_.fontWeight = weight;
    font_.fontStyle = style;
  }

void CanvasContextImpl::closePath() {
    if (!figureClosed_.empty())
      figureClosed_.back() = true;
    curX_ = startX_;
    curY_ = startY_;
  }

void CanvasContextImpl::moveTo(float x, float y) {
    segs_.push_back(Seg::move(x, y));
    figureClosed_.push_back(false);
    curX_ = startX_ = x;
    curY_ = startY_ = y;
  }

void CanvasContextImpl::lineTo(float x, float y) {
    ensureFigure();
    segs_.push_back(Seg::line(x, y));
    curX_ = x;
    curY_ = y;
  }

void CanvasContextImpl::quadraticCurveTo(float cpx, float cpy, float x, float y) {
    ensureFigure();
    float c1x = curX_ + 2.0f / 3.0f * (cpx - curX_);
    float c1y = curY_ + 2.0f / 3.0f * (cpy - curY_);
    float c2x = x + 2.0f / 3.0f * (cpx - x);
    float c2y = y + 2.0f / 3.0f * (cpy - y);
    segs_.push_back(Seg::cubic(c1x, c1y, c2x, c2y, x, y));
    curX_ = x;
    curY_ = y;
  }

void CanvasContextImpl::bezierCurveTo(float c1x, float c1y, float c2x, float c2y, float x,
                     float y) {
    ensureFigure();
    segs_.push_back(Seg::cubic(c1x, c1y, c2x, c2y, x, y));
    curX_ = x;
    curY_ = y;
  }

void CanvasContextImpl::arcTo(float x1, float y1, float x2, float y2, float radius) {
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

void CanvasContextImpl::rect(float x, float y, float w, float h) {
    moveTo(x, y);
    lineTo(x + w, y);
    lineTo(x + w, y + h);
    lineTo(x, y + h);
    closePath();
  }

void CanvasContextImpl::roundRect(float x, float y, float w, float h, float radius) {
    constexpr float kPi = std::numbers::pi_v<float>;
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

void CanvasContextImpl::fill(FillRule rule) {
    ID2D1PathGeometry *geom = buildGeometry(toFillMode(rule));
    if (!geom)
      return;
    rt_->SetTransform(transform_);
    drawShadowThenReal([&](ID2D1Brush *b) { rt_->FillGeometry(geom, b); },
                       fillPaint_);
    geom->Release();
  }

void CanvasContextImpl::stroke() {
    ID2D1PathGeometry *geom = buildGeometry(D2D1_FILL_MODE_WINDING);
    if (!geom)
      return;
    rt_->SetTransform(transform_);
    ID2D1StrokeStyle *strokeStyle = makeStrokeStyle();
    drawShadowThenReal(
        [&](ID2D1Brush *b) {
          rt_->DrawGeometry(geom, b, lineWidth_, strokeStyle);
        },
        strokePaint_);
    if (strokeStyle)
      strokeStyle->Release();
    geom->Release();
  }

void CanvasContextImpl::clip(FillRule rule) {
    ID2D1PathGeometry *geom = buildGeometry(toFillMode(rule));
    if (!geom)
      return;
    rt_->SetTransform(transform_);
    ID2D1Layer *layer = nullptr;
    rt_->CreateLayer(nullptr, &layer);
    rt_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), geom), layer);
    clipLayers_.push_back(layer);
    geom->Release();
  }

void CanvasContextImpl::fillRect(float x, float y, float w, float h) {
    std::vector<Seg> savedSegs = segs_;
    std::vector<bool> savedClosed = figureClosed_;
    float savedX = curX_, savedY = curY_, savedSX = startX_, savedSY = startY_;
    beginPath();
    rect(x, y, w, h);
    fill();
    segs_ = std::move(savedSegs);
    figureClosed_ = std::move(savedClosed);
    curX_ = savedX;
    curY_ = savedY;
    startX_ = savedSX;
    startY_ = savedSY;
  }

void CanvasContextImpl::strokeRect(float x, float y, float w, float h) {
    std::vector<Seg> savedSegs = segs_;
    std::vector<bool> savedClosed = figureClosed_;
    float savedX = curX_, savedY = curY_, savedSX = startX_, savedSY = startY_;
    beginPath();
    rect(x, y, w, h);
    stroke();
    segs_ = std::move(savedSegs);
    figureClosed_ = std::move(savedClosed);
    curX_ = savedX;
    curY_ = savedY;
    startX_ = savedSX;
    startY_ = savedSY;
  }

void CanvasContextImpl::clearRect(float x, float y, float w, float h) {
    float x0 = std::min(x, x + w), x1 = std::max(x, x + w);
    float y0 = std::min(y, y + h), y1 = std::max(y, y + h);
    ID2D1SolidColorBrush *brush = nullptr;
    rt_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f), &brush);
    if (!brush)
      return;
    rt_->SetTransform(transform_);
    dc_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
    rt_->FillRectangle(D2D1::RectF(x0, y0, x1, y1), brush);
    applyBlend(); // back to whatever globalCompositeOperation asked for
    brush->Release();
  }

CanvasContext::TextMetricsResult CanvasContextImpl::measureText(const std::string &text) {
    TextStyle ts = fontToTextStyle();
    liteui_text::Measurement m = liteui_text::measure(
        text, ts, resolveStatic(ts.fontSize), resolveStatic(ts.fontWeight),
        resolveStatic(ts.fontStyle), -1);
    return {m.width};
  }

void CanvasContextImpl::drawImage(const CanvasImage &img, float sx, float sy, float sw, float sh,
                 float dx, float dy, float dw, float dh) {
    if (img.width <= 0 || img.height <= 0)
      return;
    ID2D1Bitmap *bmp = nullptr;
    bool cacheHit =
        imageCacheOwner_ && imageCacheOwner_->cachedImageBitmap &&
        imageCacheOwner_->cachedImagePixels == img.pixels.data() &&
        imageCacheOwner_->cachedImagePixelsSize == img.pixels.size() &&
        imageCacheOwner_->cachedImageW == img.width &&
        imageCacheOwner_->cachedImageH == img.height;
    if (cacheHit) {
      bmp = imageCacheOwner_->cachedImageBitmap;
    } else {
      bmp = makeBitmap(img);
      if (!bmp)
        return;
      if (imageCacheOwner_) {
        if (imageCacheOwner_->cachedImageBitmap)
          imageCacheOwner_->cachedImageBitmap->Release();
        imageCacheOwner_->cachedImageBitmap = bmp;
        imageCacheOwner_->cachedImagePixels = img.pixels.data();
        imageCacheOwner_->cachedImagePixelsSize = img.pixels.size();
        imageCacheOwner_->cachedImageW = img.width;
        imageCacheOwner_->cachedImageH = img.height;
      }
    }
    rt_->SetTransform(transform_);
    D2D1_RECT_F dst = D2D1::RectF(dx, dy, dx + dw, dy + dh);
    D2D1_RECT_F src = D2D1::RectF(sx, sy, sx + sw, sy + sh);

    // transform_ excludes the DPI scale (the device context applies that),
    // so the pixel ratio is passed separately.
    const auto filter = liteui_canvas_sampling::pickFilter(
        imageSampling_, transform_._11, transform_._12, transform_._21,
        transform_._22, sw != 0.0f ? dw / sw : 1.0f,
        sh != 0.0f ? dh / sh : 1.0f, devicePixelRatio());
    if (filter == liteui_canvas_sampling::ImageFilter::Mipmap) {
      // Minified: plain LINEAR only looks at 2x2 texels and aliases badly on
      // heavy reductions. The device context's high-quality cubic mode
      // adapts to the scale (it pre-filters when shrinking). Needs the
      // ID2D1DeviceContext overload, which takes pointers.
      dc_->DrawBitmap(bmp, &dst, globalAlpha_,
                      D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &src,
                      nullptr);
    } else {
      rt_->DrawBitmap(bmp, dst, globalAlpha_,
                      filter == liteui_canvas_sampling::ImageFilter::Nearest
                          ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                          : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                      src);
    }
    // Only release when NOT cache-owned: an uncached draw (imageCacheOwner_
    // null) still owns bmp itself and must free it here, exactly as
    // before; a cached one is now owned by imageCacheOwner_ and lives on
    // for a future hit.
    if (!imageCacheOwner_)
      bmp->Release();
  }

void CanvasContextImpl::drawTexture(const std::shared_ptr<CanvasTexture> &t, float dx, float dy) {
    if (t)
      drawTexture(t, 0, 0, static_cast<float>(t->width()),
                  static_cast<float>(t->height()), dx, dy,
                  static_cast<float>(t->width()),
                  static_cast<float>(t->height()));
  }

void CanvasContextImpl::drawTexture(const std::shared_ptr<CanvasTexture> &t, float sx, float sy,
                   float sw, float sh, float dx, float dy, float dw, float dh) {
    if (!textures_ || !t || !t->valid() || sw <= 0 || sh <= 0 || dw == 0 ||
        dh == 0)
      return;
    const float iw = static_cast<float>(t->width()),
                ih = static_cast<float>(t->height());
    const float cx0 = std::max(sx, 0.0f), cy0 = std::max(sy, 0.0f);
    const float cx1 = std::min(sx + sw, iw), cy1 = std::min(sy + sh, ih);
    if (cx1 <= cx0 || cy1 <= cy0)
      return;
    const float rx = dw / sw, ry = dh / sh;
    ID2D1Bitmap1 *bmp = textures_->get(dc_, t);
    if (!bmp)
      return;
    rt_->SetTransform(transform_);
    const float ox = dx + (cx0 - sx) * rx, oy = dy + (cy0 - sy) * ry;
    D2D1_RECT_F dst =
        D2D1::RectF(ox, oy, ox + (cx1 - cx0) * rx, oy + (cy1 - cy0) * ry);
    D2D1_RECT_F src = D2D1::RectF(cx0, cy0, cx1, cy1);
    const auto filter = liteui_canvas_sampling::pickFilter(
        imageSampling_, transform_._11, transform_._12, transform_._21,
        transform_._22, rx, ry, devicePixelRatio());
    if (filter == liteui_canvas_sampling::ImageFilter::Mipmap) {
      dc_->DrawBitmap(bmp, &dst, globalAlpha_,
                      D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &src,
                      nullptr);
    } else {
      rt_->DrawBitmap(bmp, dst, globalAlpha_,
                      filter == liteui_canvas_sampling::ImageFilter::Nearest
                          ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                          : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                      src);
    }
  }

std::optional<CanvasImage> CanvasContextImpl::getImageData(float x, float y, float w, float h) {
    if (!target_)
      return std::nullopt;
    int ix = static_cast<int>(std::floor(x));
    int iy = static_cast<int>(std::floor(y));
    int iw = std::max(0, static_cast<int>(std::round(w)));
    int ih = std::max(0, static_cast<int>(std::round(h)));
    CanvasImage out(iw, ih);
    if (iw == 0 || ih == 0)
      return out;
    D2D1_SIZE_U sz = target_->GetPixelSize();
    int clipX0 = std::max(0, ix), clipY0 = std::max(0, iy);
    int clipX1 = std::min(static_cast<int>(sz.width), ix + iw);
    int clipY1 = std::min(static_cast<int>(sz.height), iy + ih);
    if (clipX1 <= clipX0 || clipY1 <= clipY0)
      return out; // entirely off-canvas: transparent black, like Cairo path

    // Commit everything drawn earlier in this onPaint before copying.
    rt_->Flush(nullptr, nullptr);

    // Reuse the node's cached staging texture when it matches the canvas
    // size; otherwise make a new one (kept on the node if there is one,
    // else freed again below).
    ID2D1Bitmap1 *staging = nullptr;
    bool ownsStaging = false;
    if (imageCacheOwner_ && imageCacheOwner_->canvasStaging) {
      D2D1_SIZE_U ss = imageCacheOwner_->canvasStaging->GetPixelSize();
      if (ss.width == sz.width && ss.height == sz.height)
        staging = imageCacheOwner_->canvasStaging;
    }
    if (!staging) {
      D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
          D2D1_BITMAP_OPTIONS_CANNOT_DRAW | D2D1_BITMAP_OPTIONS_CPU_READ,
          D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                            D2D1_ALPHA_MODE_PREMULTIPLIED),
          96.0f, 96.0f);
      if (FAILED(dc_->CreateBitmap(sz, nullptr, 0, &props, &staging)) ||
          !staging)
        return out;
      if (imageCacheOwner_) {
        if (imageCacheOwner_->canvasStaging)
          imageCacheOwner_->canvasStaging->Release();
        imageCacheOwner_->canvasStaging = staging;
      } else {
        ownsStaging = true;
      }
    }
    D2D1_POINT_2U dstPt =
        D2D1::Point2U(static_cast<UINT32>(clipX0), static_cast<UINT32>(clipY0));
    D2D1_RECT_U srcRect =
        D2D1::RectU(static_cast<UINT32>(clipX0), static_cast<UINT32>(clipY0),
                    static_cast<UINT32>(clipX1), static_cast<UINT32>(clipY1));
    D2D1_MAPPED_RECT mapped = {};
    if (SUCCEEDED(staging->CopyFromBitmap(&dstPt, target_, &srcRect)) &&
        SUCCEEDED(staging->Map(D2D1_MAP_OPTIONS_READ, &mapped))) {
      for (int row = clipY0; row < clipY1; ++row) {
        const BYTE *src = mapped.bits +
                          static_cast<size_t>(row) * mapped.pitch +
                          static_cast<size_t>(clipX0) * 4;
        int destRow = row - iy;
        for (int col = clipX0; col < clipX1; ++col) {
          const BYTE *p = src + static_cast<size_t>(col - clipX0) * 4;
          int destCol = col - ix;
          unsigned char b = p[0], g = p[1], r = p[2], a = p[3];
          unsigned char *dst =
              out.pixels.data() +
              (static_cast<size_t>(destRow) * iw + destCol) * 4;
          dst[0] =
              a ? static_cast<unsigned char>(std::min(255, r * 255 / a)) : 0;
          dst[1] =
              a ? static_cast<unsigned char>(std::min(255, g * 255 / a)) : 0;
          dst[2] =
              a ? static_cast<unsigned char>(std::min(255, b * 255 / a)) : 0;
          dst[3] = a;
        }
      }
      staging->Unmap();
    }
    if (ownsStaging)
      staging->Release();
    return out;
  }

void CanvasContextImpl::putImageData(const CanvasImage &img, float dx, float dy) {
    if (img.width <= 0 || img.height <= 0)
      return;
    ID2D1Bitmap *bmp = makeBitmap(img);
    if (!bmp)
      return;
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    // dx/dy and the image size are raw DEVICE pixels; the context works in
    // DIPs, so divide by the pixel ratio for a 1:1 texel-to-pixel blit.
    const float k = 1.0f / devicePixelRatio();
    D2D1_RECT_F dst = D2D1::RectF(dx * k, dy * k,
                                  (dx + static_cast<float>(img.width)) * k,
                                  (dy + static_cast<float>(img.height)) * k);
    rt_->DrawBitmap(bmp, dst, 1.0f,
                    D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    bmp->Release();
  }

Color CanvasContextImpl::colorOf(const Paint &p) {
    if (!p.isGradient)
      return p.color;
    return p.gradient.stops.empty() ? Color{0, 0, 0, 255}
                                    : p.gradient.stops.front().color;
  }

void CanvasContextImpl::appendArc(float cx, float cy, float rx, float ry, float rotation,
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
        1, static_cast<int>(std::ceil(std::abs(delta) / (std::numbers::pi_v<float> / 2))));
    float segAngle = delta / segCount;
    float ang = a0;
    for (int i = 0; i < segCount; ++i) {
      float ang1 = ang + segAngle;
      // Control-point length for a circular arc of angle (ang1 - ang): the
      // formula needs tan of HALF the sweep (a quarter made arcs and rounded
      // corners come out visibly too small).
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

ID2D1PathGeometry * CanvasContextImpl::buildGeometry(D2D1_FILL_MODE fillMode) {
    if (segs_.empty())
      return nullptr;
    ID2D1PathGeometry *geom = nullptr;
    factory_->CreatePathGeometry(&geom);
    if (!geom)
      return nullptr;
    ID2D1GeometrySink *sink = nullptr;
    geom->Open(&sink);
    sink->SetFillMode(fillMode);
    bool figureOpen = false;
    size_t figIdx = 0;
    bool first = true;
    for (auto &s : segs_) {
      if (s.kind == Seg::Kind::Move) {
        if (figureOpen)
          sink->EndFigure(figureClosed_[figIdx] ? D2D1_FIGURE_END_CLOSED
                                                : D2D1_FIGURE_END_OPEN);
        sink->BeginFigure(D2D1::Point2F(s.x, s.y), D2D1_FIGURE_BEGIN_FILLED);
        figureOpen = true;
        figIdx = first ? 0 : figIdx + 1;
        first = false;
      } else if (s.kind == Seg::Kind::Line) {
        sink->AddLine(D2D1::Point2F(s.x, s.y));
      } else {
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(s.c1x, s.c1y),
                                            D2D1::Point2F(s.c2x, s.c2y),
                                            D2D1::Point2F(s.x, s.y)));
      }
    }
    if (figureOpen)
      sink->EndFigure(figureClosed_[figIdx] ? D2D1_FIGURE_END_CLOSED
                                            : D2D1_FIGURE_END_OPEN);
    sink->Close();
    sink->Release();
    return geom;
  }

ID2D1Brush * CanvasContextImpl::makeBrush(const Paint &p) {
    if (!p.isGradient) {
      ID2D1SolidColorBrush *b = nullptr;
      Color c = p.color;
      rt_->CreateSolidColorBrush(D2D1::ColorF(c.r / 255.0f, c.g / 255.0f,
                                              c.b / 255.0f,
                                              (c.a / 255.0f) * globalAlpha_),
                                 &b);
      return b;
    }
    if (p.gradient.stops.empty())
      return nullptr;
    std::vector<D2D1_GRADIENT_STOP> stops;
    for (auto &s : p.gradient.stops) {
      D2D1_GRADIENT_STOP gs;
      gs.position = std::clamp(s.offset, 0.0f, 1.0f);
      gs.color =
          D2D1::ColorF(s.color.r / 255.0f, s.color.g / 255.0f,
                       s.color.b / 255.0f, (s.color.a / 255.0f) * globalAlpha_);
      stops.push_back(gs);
    }
    if (p.gradient.kind == CanvasGradient::Kind::Radial) {
      // D2D1's radial brush models a single circle plus a focal offset
      // point, unlike canvas's two-circle (r0..r1) model — approximate
      // by rescaling stop offsets so t=0 lands at r0/r1 of the way into
      // the D2D circle (see Canvas limitations note).
      float r1 = std::max(1.0f, p.gradient.r1);
      float innerFrac = std::clamp(p.gradient.r0 / r1, 0.0f, 0.99f);
      for (auto &gs : stops)
        gs.position = innerFrac + gs.position * (1.0f - innerFrac);
    }
    ID2D1GradientStopCollection *coll = nullptr;
    rt_->CreateGradientStopCollection(stops.data(),
                                      static_cast<UINT32>(stops.size()), &coll);
    if (!coll)
      return nullptr;
    ID2D1Brush *brush = nullptr;
    if (p.gradient.kind == CanvasGradient::Kind::Linear) {
      ID2D1LinearGradientBrush *lb = nullptr;
      rt_->CreateLinearGradientBrush(
          D2D1::LinearGradientBrushProperties(
              D2D1::Point2F(p.gradient.x0, p.gradient.y0),
              D2D1::Point2F(p.gradient.x1, p.gradient.y1)),
          coll, &lb);
      brush = lb;
    } else {
      float r1 = std::max(1.0f, p.gradient.r1);
      float ox =
          std::clamp(p.gradient.x0 - p.gradient.x1, -r1 * 0.99f, r1 * 0.99f);
      float oy =
          std::clamp(p.gradient.y0 - p.gradient.y1, -r1 * 0.99f, r1 * 0.99f);
      ID2D1RadialGradientBrush *rb = nullptr;
      rt_->CreateRadialGradientBrush(
          D2D1::RadialGradientBrushProperties(
              D2D1::Point2F(p.gradient.x1, p.gradient.y1),
              D2D1::Point2F(ox, oy), r1, r1),
          coll, &rb);
      brush = rb;
    }
    coll->Release();
    return brush;
  }

ID2D1StrokeStyle * CanvasContextImpl::makeStrokeStyle() {
    D2D1_CAP_STYLE cap = lineCap_ == LineCap::Round    ? D2D1_CAP_STYLE_ROUND
                         : lineCap_ == LineCap::Square ? D2D1_CAP_STYLE_SQUARE
                                                       : D2D1_CAP_STYLE_FLAT;
    D2D1_LINE_JOIN join = lineJoin_ == LineJoin::Round   ? D2D1_LINE_JOIN_ROUND
                          : lineJoin_ == LineJoin::Bevel ? D2D1_LINE_JOIN_BEVEL
                                                         : D2D1_LINE_JOIN_MITER;
    // D2D interprets dash array/offset values as multiples of stroke
    // width, whereas canvas's setLineDash/lineDashOffset are absolute
    // pixels — rescale to match.
    float lw = std::max(0.0001f, lineWidth_);
    std::vector<float> scaled;
    scaled.reserve(dashes_.size());
    for (float d : dashes_)
      scaled.push_back(d / lw);
    D2D1_DASH_STYLE dashStyle =
        scaled.empty() ? D2D1_DASH_STYLE_SOLID : D2D1_DASH_STYLE_CUSTOM;
    D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
        cap, cap, cap, join, miterLimit_, dashStyle, dashOffset_ / lw);
    ID2D1StrokeStyle *style = nullptr;
    factory_->CreateStrokeStyle(props, scaled.empty() ? nullptr : scaled.data(),
                                static_cast<UINT32>(scaled.size()), &style);
    return style;
  }

ID2D1Bitmap * CanvasContextImpl::makeBitmap(const CanvasImage &img) {
    ID2D1Bitmap *bmp = nullptr;
    // D2D1 bitmaps require BGRA byte order AND premultiplied alpha for
    // CreateBitmap on an ID2D1RenderTarget (straight alpha is rejected
    // with D2DERR_UNSUPPORTED_PIXEL_FORMAT for this creation path).
    const size_t n = static_cast<size_t>(img.width) * img.height * 4;
    if (img.pixels.size() < n)
      return nullptr; // malformed image; don't read past the buffer
    std::vector<uint8_t> bgra(n);
    // Raw pointers (not vector operator[]) so an unoptimized Debug build
    // doesn't pay a checked function call per byte; and an opaque pixel
    // (a == 255, i.e. every pixel of a typical photo) skips the
    // premultiply math — b * 255 / 255 == b, so the result is identical.
    const uint8_t *src = img.pixels.data();
    uint8_t *dst = bgra.data();
    for (size_t i = 0; i + 3 < n; i += 4) {
      uint8_t r = src[i + 0];
      uint8_t g = src[i + 1];
      uint8_t b = src[i + 2];
      uint8_t a = src[i + 3];
      if (a == 255) {
        dst[i + 0] = b;
        dst[i + 1] = g;
        dst[i + 2] = r;
        dst[i + 3] = 255;
      } else {
        dst[i + 0] = static_cast<uint8_t>(b * a / 255);
        dst[i + 1] = static_cast<uint8_t>(g * a / 255);
        dst[i + 2] = static_cast<uint8_t>(r * a / 255);
        dst[i + 3] = a;
      }
    }
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f); // explicit: 0 would inherit the context's scaled dpi
    HRESULT hr = rt_->CreateBitmap(
        D2D1::SizeU(static_cast<UINT32>(img.width),
                    static_cast<UINT32>(img.height)),
        bgra.data(), static_cast<UINT32>(img.width) * 4, props, &bmp);
    return FAILED(hr) ? nullptr : bmp;
  }

void CanvasContextImpl::drawTextImpl(const std::string &text, float x, float y, float,
                    bool stroked) {
    TextStyle ts = fontToTextStyle();
    IDWriteTextLayout *layout = liteui_text::makeLayout(
        text, ts, resolveStatic(ts.fontSize), resolveStatic(ts.fontWeight),
        resolveStatic(ts.fontStyle), 1.0e6f, 1.0e6f);
    DWRITE_TEXT_METRICS m;
    layout->GetMetrics(&m);
    float drawX = x, drawY = y;
    switch (textAlign_) {
    case TextAlign::Center:
      drawX -= m.widthIncludingTrailingWhitespace / 2.0f;
      break;
    case TextAlign::End:
      drawX -= m.widthIncludingTrailingWhitespace;
      break;
    default:
      break;
    }
    switch (textBaseline_) {
    case TextBaseline::Top:
      break;
    case TextBaseline::Middle:
      drawY -= m.height / 2.0f;
      break;
    case TextBaseline::Bottom:
      drawY -= m.height;
      break;
    case TextBaseline::Alphabetic:
    default:
      // Approximate ascent as 80% of line height (DirectWrite line
      // metrics would give an exact figure; kept simple here).
      drawY -= m.height * 0.8f;
      break;
    }
    rt_->SetTransform(transform_);
    auto paintOnce = [&](Color c) {
      ID2D1SolidColorBrush *brush = nullptr;
      rt_->CreateSolidColorBrush(D2D1::ColorF(c.r / 255.0f, c.g / 255.0f,
                                              c.b / 255.0f,
                                              (c.a / 255.0f) * globalAlpha_),
                                 &brush);
      if (brush) {
        rt_->DrawTextLayout(D2D1::Point2F(drawX, drawY), layout, brush);
        brush->Release();
      }
    };
    if (shadowColor_.a > 0 && (shadowOffsetX_ != 0 || shadowOffsetY_ != 0)) {
      D2D1_MATRIX_3X2_F saved = transform_;
      rt_->SetTransform(
          D2D1::Matrix3x2F::Translation(shadowOffsetX_, shadowOffsetY_) *
          transform_);
      paintOnce(shadowColor_);
      rt_->SetTransform(saved);
    }
    if (!stroked) {
      paintOnce(colorOf(fillPaint_));
    } else {
      // Approximates a stroked glyph outline by drawing the fill text in
      // the stroke color, nudged across a ring of directions — not a
      // true outline of the glyph contours (see Canvas limitations note).
      Color base = colorOf(strokePaint_);
      float r = std::max(1.0f, lineWidth_ / 2.0f);
      static const float offs[8][2] = {
          {1, 0},       {-1, 0},       {0, 1},        {0, -1},
          {0.7f, 0.7f}, {-0.7f, 0.7f}, {0.7f, -0.7f}, {-0.7f, -0.7f}};
      for (auto &o : offs) {
        D2D1_MATRIX_3X2_F saved = transform_;
        rt_->SetTransform(D2D1::Matrix3x2F::Translation(o[0] * r, o[1] * r) *
                          transform_);
        paintOnce(base);
        rt_->SetTransform(saved);
      }
    }
    layout->Release();
  }

void CanvasContextImpl::applyBlend() {
    D2D1_PRIMITIVE_BLEND b = D2D1_PRIMITIVE_BLEND_SOURCE_OVER;
    if (composite_ == CompositeOp::Copy)
      b = D2D1_PRIMITIVE_BLEND_COPY;
    else if (composite_ == CompositeOp::Lighter)
      b = D2D1_PRIMITIVE_BLEND_ADD;
    dc_->SetPrimitiveBlend(b);
  }
