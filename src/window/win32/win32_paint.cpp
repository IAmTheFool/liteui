// window/win32/win32_paint.cpp
//
// LiteUIImpl, Win32 backend: painting views, text, scrollbars and canvases with Direct2D.

#include "window/window_impl.hpp"

void LiteUIImpl::paintRoot(ID2D1RenderTarget *rt) {
    if (hasRoot_) {
      paintView(rt, root_, ClipRect{});
      std::vector<AbsoluteEntry> absolutes;
      collectAbsolutes(root_, absolutes);
      sortAbsolutes(absolutes);
      for (const auto &e : absolutes)
        paintView(rt, *e.view, e.clip);
    }
  }

void LiteUIImpl::paintScrollbars(ID2D1RenderTarget *rt, const View &v) {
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
      d2dFillRect(rt, r.x, r.y, r.w, r.h, c);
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
      d2dFillRect(rt, v.computed.x + v.computed.w - kScrollbarThickness,
                  v.computed.y + v.computed.h - kScrollbarThickness,
                  kScrollbarThickness, kScrollbarThickness, track);
  }

void LiteUIImpl::ensureTextLayout(const View &v) {
    const std::string &text = resolveDynamic(v.text, v.computed.resolvedText);
    float fontSize =
        resolveDynamic(v.textStyle.fontSize, v.computed.resolvedFontSize);
    FontWeight fontWeight =
        resolveDynamic(v.textStyle.fontWeight, v.computed.resolvedFontWeight);
    FontStyle fontStyleVal =
        resolveDynamic(v.textStyle.fontStyle, v.computed.resolvedFontStyle);
    if (v.computed.textLayout &&
        v.computed.textLayoutBuiltForWidth == v.computed.w &&
        v.computed.textLayoutBuiltForText == text &&
        v.computed.textLayoutBuiltForFontSize == fontSize &&
        v.computed.textLayoutBuiltForFontWeight == fontWeight &&
        v.computed.textLayoutBuiltForFontStyle == fontStyleVal)
      return;
    if (v.computed.textLayout) {
      v.computed.textLayout->Release();
      v.computed.textLayout = nullptr;
    }
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float innerW = std::max(0.0f, v.computed.w - pad.left - pad.right);
    float innerH = std::max(0.0f, v.computed.h - pad.top - pad.bottom);
    v.computed.textLayout = liteui_text::makeLayout(
        text, v.textStyle, fontSize, fontWeight, fontStyleVal, innerW, innerH);
    v.computed.textLayoutBuiltForWidth = v.computed.w;
    v.computed.textLayoutBuiltForText = text;
    v.computed.textLayoutBuiltForFontSize = fontSize;
    v.computed.textLayoutBuiltForFontWeight = fontWeight;
    v.computed.textLayoutBuiltForFontStyle = fontStyleVal;
  }

void LiteUIImpl::paintText(ID2D1RenderTarget *rt, const View &v) {
    ensureTextLayout(v);
    ID2D1SolidColorBrush *brush = nullptr;
    rt->CreateSolidColorBrush(
        toD2DColor(
            resolveDynamic(v.textStyle.color, v.computed.resolvedTextColor)),
        &brush);
    if (brush) {
      const EdgeInsets &pad =
          resolveDynamic(v.style.padding, v.computed.resolvedPadding);
      float x = v.computed.x + pad.left;
      float y = v.computed.y + pad.top;
      rt->DrawTextLayout(D2D1::Point2F(x, y), v.computed.textLayout, brush,
                         D2D1_DRAW_TEXT_OPTIONS_CLIP);
      brush->Release();
    }
  }

void LiteUIImpl::ensureCanvasTarget(const View &v) {
    if (!canvasDc_)
      return;
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float innerW = std::max(1.0f, v.computed.w - pad.left - pad.right);
    float innerH = std::max(1.0f, v.computed.h - pad.top - pad.bottom);
    bool resized = !v.computed.canvasBitmap ||
                   v.computed.canvasBuiltForWidth != innerW ||
                   v.computed.canvasBuiltForHeight != innerH;
    if (resized) {
      releaseCom(v.computed.canvasBitmap);
      releaseCom(v.computed.canvasStaging); // sized for the old texture
      // cachedImageBitmap is deliberately kept: it is a device resource,
      // not tied to the old texture, so a resize can reuse it.
      // The texture is allocated in DEVICE pixels (logical size * scale_) at
      // 96 * scale_ dpi, so onPaint keeps drawing in logical units but every
      // texel maps 1:1 onto a screen pixel. CanvasContext::devicePixelRatio()
      // / pixelWidth() / pixelHeight() expose this; getImageData/putImageData
      // work on the raw device pixels.
      D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
          D2D1_BITMAP_OPTIONS_TARGET,
          D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                            D2D1_ALPHA_MODE_PREMULTIPLIED),
          dpi(), dpi());
      canvasDc_->CreateBitmap(
          D2D1::SizeU(static_cast<UINT32>(std::max(
                          1, static_cast<int>(
                                 std::ceil(innerW * scale_ - 0.001f)))),
                      static_cast<UINT32>(std::max(
                          1, static_cast<int>(
                                 std::ceil(innerH * scale_ - 0.001f))))),
          nullptr, 0, &props, &v.computed.canvasBitmap);
      v.computed.canvasBuiltForWidth = innerW;
      v.computed.canvasBuiltForHeight = innerH;
      v.computed.canvasNeedsRedraw = true;
      v.computed.canvasFullRepaint = true; // new storage: nothing to keep
    }
    if (!v.computed.canvasBitmap)
      return;
    if (v.computed.canvasNeedsRedraw && v.onPaint) {
      // Repaint only the damaged box (see liteui_canvas_damage::plan); a
      // full request (first paint, resize, device loss) repaints everything.
      const D2D1_SIZE_U bmpPx = v.computed.canvasBitmap->GetPixelSize();
      const auto plan = liteui_canvas_damage::plan(
          v.computed.canvasFullRepaint, v.computed.canvasDamageRect, scale_,
          static_cast<int>(bmpPx.width), static_cast<int>(bmpPx.height));
      if (!plan.nothing) {
        canvasDc_->SetTarget(v.computed.canvasBitmap);
        canvasDc_->SetDpi(dpi(), dpi());
        canvasDc_->BeginDraw();
        canvasDc_->SetTransform(D2D1::Matrix3x2F::Identity());
        bool pushedClip = false;
        if (plan.full) {
          canvasDc_->Clear(D2D1::ColorF(0, 0, 0, 0));
        } else {
          // The box is in whole device pixels; DIPs are device / scale_. An
          // aliased clip keeps every later draw (and a stray putImageData)
          // inside it, and a COPY-blend fill of transparent black clears just
          // that box (the same primitive clearRect uses).
          const float k = 1.0f / scale_;
          const D2D1_RECT_F box =
              D2D1::RectF(plan.dev.x0 * k, plan.dev.y0 * k, plan.dev.x1 * k,
                          plan.dev.y1 * k);
          canvasDc_->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
          pushedClip = true;
          ID2D1SolidColorBrush *clearBrush = nullptr;
          canvasDc_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0),
                                           &clearBrush);
          if (clearBrush) {
            canvasDc_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
            canvasDc_->FillRectangle(box, clearBrush);
            canvasDc_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
            clearBrush->Release();
          }
        }
        {
          // Scoped so ~CanvasContextImpl (which pops any clip layers onPaint
          // left open) runs BEFORE the clip pop and EndDraw().
          CanvasContextImpl ctx(canvasDc_, v.computed.canvasBitmap, innerW,
                                innerH, &v.computed);
          static_cast<CanvasContext &>(ctx).setDamageState(plan.logical,
                                                           plan.full);
          ctx.setTextureCache(&d2dTextures_);
          v.onPaint(ctx);
        }
        if (pushedClip)
          canvasDc_->PopAxisAlignedClip();
        HRESULT hr = canvasDc_->EndDraw();
        canvasDc_->SetTarget(nullptr);
        if (hr == D2DERR_RECREATE_TARGET)
          deviceLost_ = true; // WM_PAINT tears the device down after this frame
      }
      v.computed.canvasNeedsRedraw = false;
      v.computed.canvasFullRepaint = false;
      v.computed.canvasDamageRect = DirtyRect{};
    }
  }

void LiteUIImpl::paintCanvas(ID2D1RenderTarget *rt, const View &v) {
    ensureCanvasTarget(v);
    ID2D1Bitmap1 *bmp = v.computed.canvasBitmap;
    if (!bmp)
      return;
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float x = v.computed.x + pad.left;
    float y = v.computed.y + pad.top;
    // Snap the destination to whole device pixels so the texture is blitted
    // 1:1 (no bilinear blur) even at fractional scales like 125% / 150%.
    D2D1_SIZE_U px = bmp->GetPixelSize();
    const float l = std::round(x * scale_) / scale_;
    const float t = std::round(y * scale_) / scale_;
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->DrawBitmap(bmp, D2D1::RectF(l, t, l + px.width / scale_,
                                    t + px.height / scale_));
  }

void LiteUIImpl::paintView(ID2D1RenderTarget *rt, const View &v, ClipRect clip) {
    if (resolveDynamic(v.style.visibility, v.computed.resolvedVisibility) ==
        Visibility::Hidden)
      return; // space already reserved by layout; just don't draw it

    const Style &s = v.style;
    float x = v.computed.x, y = v.computed.y, w = v.computed.w,
          h = v.computed.h;

    bool clipped = clip.x0 != -std::numeric_limits<float>::infinity() ||
                   clip.y0 != -std::numeric_limits<float>::infinity() ||
                   clip.x1 != std::numeric_limits<float>::infinity() ||
                   clip.y1 != std::numeric_limits<float>::infinity();
    if (clipped)
      rt->PushAxisAlignedClip(D2D1::RectF(clip.x0, clip.y0, clip.x1, clip.y1),
                              D2D1_ANTIALIAS_MODE_ALIASED);

    // Text leaves never paint their own background/border — Text::style is
    // layout-only (see the struct's comment); a solid backgroundColor here
    // would otherwise paint an opaque box under the glyphs on every text
    // node, since Style::backgroundColor defaults to opaque white rather
    // than "none" (Color has no alpha channel to express transparent).
    if (v.isText) {
      paintText(rt, v);
      if (clipped)
        rt->PopAxisAlignedClip();
      return;
    }

    float borderRadius =
        resolveDynamic(s.borderRadius, v.computed.resolvedBorderRadius);
    // Box edges on whole device pixels: no soft edges at 125%/150%, and two
    // boxes sharing a logical edge share the same device edge.
    D2D1_ROUNDED_RECT rr = {
        D2D1::RectF(snapPx(x), snapPx(y), snapPx(x + w), snapPx(y + h)),
        borderRadius, borderRadius};
    Color bg = (v.computed.isHovered && s.hoverColor)
                   ? *s.hoverColor
                   : resolveDynamic(s.backgroundColor,
                                    v.computed.resolvedBackgroundColor);
    ID2D1SolidColorBrush *bgBrush = nullptr;
    rt->CreateSolidColorBrush(toD2DColor(bg), &bgBrush);
    if (bgBrush) {
      rt->FillRoundedRectangle(rr, bgBrush);
      bgBrush->Release();
    }
    float borderWidth =
        resolveDynamic(s.borderWidth, v.computed.resolvedBorderWidth);
    if (borderWidth > 0) {
      ID2D1SolidColorBrush *borderBrush = nullptr;
      rt->CreateSolidColorBrush(
          toD2DColor(
              resolveDynamic(s.borderColor, v.computed.resolvedBorderColor)),
          &borderBrush);
      if (borderBrush) {
        // Whole device pixels wide (at least one), so the stroke doesn't
        // alternate between 1 and 2 pixels with position.
        const float crispBorder =
            std::max(1.0f, std::round(borderWidth * scale_)) / scale_;
        rt->DrawRoundedRectangle(rr, borderBrush, crispBorder);
        borderBrush->Release();
      }
    }

    // A canvas node paints its own Style background/border like any
    // other box (above), then has its cached onPaint bitmap blitted on
    // top — unlike a text leaf, which skips background/border entirely.
    // Canvas nodes aren't expected to have children, so control falls
    // through to the (harmless, normally no-op) children loop below.
    if (v.isCanvas)
      paintCanvas(rt, v);

    ClipRect childClip = (v.scrollsX() || v.scrollsY())
                             ? clip.intersect(v.computed.x, v.computed.y,
                                              v.computed.w, v.computed.h)
                             : clip;
    for (const auto &child : v.children)
      if (child.style.position != Position::Absolute &&
          resolveDynamic(child.style.display, child.computed.resolvedDisplay) !=
              Display::None)
        paintView(rt, child, childClip);

    // Scrollbars are drawn after children, still under v's own (ancestor,
    // not child-narrowed) clip — we haven't popped it yet, so this is
    // still exactly `clip`, matching the old GDI re-selection semantics.
    // Scrollbars sit in the gutter layout already reserved outside the
    // children's placement area, so drawing them after children never
    // overlaps content, and keeps them on top the way an overlay
    // scrollbar should be.
    if (v.scrollsX() || v.scrollsY())
      paintScrollbars(rt, v);

    if (clipped)
      rt->PopAxisAlignedClip();
  }
