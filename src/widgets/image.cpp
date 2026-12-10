// widgets/image.cpp
//
// View::toView for the Image widget.

#include <liteui/liteui.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include "liteui/core/color.hpp"
#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_codec.hpp"
#include "liteui/gfx/image_display.hpp"
#include "liteui/layout/style.hpp"
#include "liteui/layout/view.hpp"
#include "liteui/widgets/image.hpp"

View View::toView(Image img) {
  auto state = std::make_shared<ImageState>();

  // A dynamic source is polled every dispatch cycle (see
  // canvasPoll below); a fixed value or path/memoryData is
  // resolved exactly once, right here, matching the old one-shot-decode
  // behavior.
  std::function<std::shared_ptr<CanvasImage>()> sourceFn;
  std::function<std::shared_ptr<ImageBuffer>()> hdrFn;
  std::string err;
  std::shared_ptr<ImageBuffer> hdrFixed;
  if (auto *hf = std::get_if<std::function<std::shared_ptr<ImageBuffer>()>>(
          &img.hdrSource))
    hdrFn = *hf;
  else if (auto *hp = std::get_if<std::shared_ptr<ImageBuffer>>(&img.hdrSource))
    hdrFixed = *hp;

  // High-precision source: resolved to an RGBA8 display copy; the rest of
  // this function (sizing, fit, paint, bitmap cache) is unchanged.
  const bool hdrMode = static_cast<bool>(hdrFn) || hdrFixed;
  std::function<DisplaySettings()> settingsFn;
  if (auto *sf =
          std::get_if<std::function<DisplaySettings()>>(&img.displaySettings))
    settingsFn = *sf;
  if (hdrMode) {
    state->hdr = hdrFn ? hdrFn() : hdrFixed;
    if (settingsFn)
      state->settings = settingsFn();
    else if (auto *fs = std::get_if<DisplaySettings>(&img.displaySettings))
      state->settings = *fs;
    if (state->hdr) {
      if (auto disp = liteui_image::toCanvasImage(*state->hdr, state->settings))
        state->pixels = std::make_shared<CanvasImage>(std::move(*disp));
      else
        err = "liteui: could not convert the high-precision image for display";
    }
  } else if (auto *fn =
                 std::get_if<std::function<std::shared_ptr<CanvasImage>()>>(
                     &img.source)) {
    sourceFn = *fn;
    state->pixels = sourceFn ? sourceFn() : nullptr;
  } else if (auto *fixed =
                 std::get_if<std::shared_ptr<CanvasImage>>(&img.source);
             fixed && *fixed) {
    state->pixels = *fixed;
  } else if (!img.path.empty()) {
    if (auto decoded = liteui_image::decodeFile(img.path, &err))
      state->pixels = std::make_shared<CanvasImage>(std::move(*decoded));
  } else if (!img.memoryData.empty()) {
    if (auto decoded = liteui_image::decodeMemory(img.memoryData.data(),
                                                  img.memoryData.size(), &err))
      state->pixels = std::make_shared<CanvasImage>(std::move(*decoded));
  }

  auto onLoad = img.onLoad;
  auto onError = img.onError;
  if (state->pixels && onLoad)
    onLoad(state->pixels->width, state->pixels->height);
  else if (!state->pixels && onError)
    onError(err.empty() ? "liteui: no image source given" : err);

  View v;
  v.style = std::move(img.style);
  v.isCanvas = true;

  // Fit-size defaulting: for a STATIC source this is a one-time pixel
  // size, same as before. For a DYNAMIC source, install a
  // std::function<Size()> instead — checkForUpdates() already knows how
  // to re-poll a dynamic style.width/height on every View (see its
  // generic per-field handling), so swapping to a differently-sized
  // image reflows automatically with no new machinery.
  bool widthIsFit = std::get_if<Size>(&v.style.width) &&
                    std::get<Size>(v.style.width).kind == Size::Kind::Fit;
  bool heightIsFit = std::get_if<Size>(&v.style.height) &&
                     std::get<Size>(v.style.height).kind == Size::Kind::Fit;
  if (sourceFn || hdrFn) {
    if (widthIsFit)
      v.style.width = std::function<Size()>([state] {
        return state->pixels
                   ? Size::pixel(static_cast<float>(state->pixels->width))
                   : Size::fit();
      });
    if (heightIsFit)
      v.style.height = std::function<Size()>([state] {
        return state->pixels
                   ? Size::pixel(static_cast<float>(state->pixels->height))
                   : Size::fit();
      });
  } else if (state->pixels) {
    if (widthIsFit)
      v.style.width = Size::pixel(static_cast<float>(state->pixels->width));
    if (heightIsFit)
      v.style.height = Size::pixel(static_cast<float>(state->pixels->height));
  }

  ObjectFit fit = img.fit;
  const ImageSampling sampling = img.sampling;
  Color bg = img.backgroundColor;

  // Polled every dispatch cycle exactly like TextInput's blink timer
  // (see toView(TextInput)) — re-invokes sourceFn, and if it handed back
  // a different shared_ptr than last time, swaps it in, re-fires
  // onLoad/onError, and marks this canvas dirty. A no-op (one call, one
  // pointer compare) for a static source, since sourceFn is empty there.
  v.canvasDamage = state->damage;
  v.canvasPoll = [state, sourceFn, hdrFn, hdrMode, settingsFn, onLoad,
                  onError] {
    if (hdrMode && (hdrFn || settingsFn)) {
      std::shared_ptr<ImageBuffer> next = hdrFn ? hdrFn() : state->hdr;
      const DisplaySettings cur = settingsFn ? settingsFn() : state->settings;
      const bool bufferChanged = next != state->hdr;
      if (bufferChanged || !(cur == state->settings)) {
        state->hdr = next;
        state->settings = cur;
        std::shared_ptr<CanvasImage> disp;
        if (next)
          if (auto d = liteui_image::toCanvasImage(*next, cur))
            disp = std::make_shared<CanvasImage>(std::move(*d));
        // The new copy is allocated while the old one is still alive; the
        // old one is parked until the next paint (see ImageState::retired).
        if (state->pixels)
          state->retired.push_back(std::move(state->pixels));
        state->pixels = std::move(disp);
        state->markDirty();
        if (state->pixels && onLoad && bufferChanged)
          onLoad(state->pixels->width, state->pixels->height);
        else if (!state->pixels && onError)
          onError(next ? "liteui: could not convert the high-precision image "
                         "for display"
                       : "liteui: dynamic image source returned null");
      }
    }
    if (sourceFn) {
      std::shared_ptr<CanvasImage> next = sourceFn();
      if (next != state->pixels) {
        state->pixels = std::move(next);
        state->markDirty();
        if (state->pixels && onLoad)
          onLoad(state->pixels->width, state->pixels->height);
        else if (!state->pixels && onError)
          onError("liteui: dynamic image source returned null");
      }
    }
  };

  v.onPaint = [state, fit, bg, sampling](CanvasContext &ctx) {
    if (bg.a > 0) {
      ctx.setFillColor(bg);
      ctx.fillRect(0, 0, ctx.width(), ctx.height());
    }
    if (!state->pixels)
      return;
    const CanvasImage &im = *state->pixels;
    if (im.width <= 0 || im.height <= 0)
      return;
    float cw = ctx.width(), ch = ctx.height();
    float iw = static_cast<float>(im.width), ih = static_cast<float>(im.height);
    float dw = cw, dh = ch, dx = 0, dy = 0;
    switch (fit) {
    case ObjectFit::Fill:
      break;
    case ObjectFit::None:
      dw = iw;
      dh = ih;
      dx = (cw - dw) / 2.0f;
      dy = (ch - dh) / 2.0f;
      break;
    case ObjectFit::Contain:
    case ObjectFit::ScaleDown: {
      float scale = std::min(cw / iw, ch / ih);
      if (fit == ObjectFit::ScaleDown)
        scale = std::min(scale, 1.0f);
      dw = iw * scale;
      dh = ih * scale;
      dx = (cw - dw) / 2.0f;
      dy = (ch - dh) / 2.0f;
      break;
    }
    case ObjectFit::Cover: {
      float scale = std::max(cw / iw, ch / ih);
      dw = iw * scale;
      dh = ih * scale;
      dx = (cw - dw) / 2.0f;
      dy = (ch - dh) / 2.0f;
      break;
    }
    }
    ctx.save();
    ctx.setImageSampling(sampling);
    ctx.drawImage(im, dx, dy, dw, dh);
    ctx.restore();
    state->retired.clear(); // the backend cache now refers to `im`
  };

  return v; // NOLINT(clang-analyzer-core.StackAddressEscape)
}
