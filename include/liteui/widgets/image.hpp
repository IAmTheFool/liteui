#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "liteui/core/color.hpp"
#include "liteui/core/dynamic.hpp"
#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_display.hpp"
#include "liteui/layout/style.hpp"

// Mutable state for an Image with a dynamic (callback) source, held by
// shared_ptr so every copy of the View an Image flattens into (addChild
// copies Views — same reasoning as TextInputState above) still shares
// one live "currently resolved pixels" cache. Untouched for a plain
// static source (a fixed shared_ptr, or path/memoryData decoded once at
// build time) — those just populate `pixels` a single time and `dirty`
// never flips again after the first paint.
struct ImageState {
  std::shared_ptr<CanvasImage> pixels;
  // The canvas's damage handle (the very first paint is always a full one).
  std::shared_ptr<CanvasDamage> damage = std::make_shared<CanvasDamage>();
  void markDirty() const { damage->invalidate(DirtyRect::everything()); }
  // High-precision source (Image::hdrSource): the buffer last seen, and the
  // RGBA8 display copy in `pixels` derived from it. Replaced display copies
  // stay in `retired` until the next paint has drawn the new one, so a new
  // copy can never reuse a freed copy's address and fool the backends'
  // bitmap cache (keyed on pixel-buffer identity) into a stale hit.
  std::shared_ptr<ImageBuffer> hdr;
  DisplaySettings settings; // settings `pixels` was built with
  std::vector<std::shared_ptr<CanvasImage>> retired;
};

// Author-facing leaf node, addChild(Image)'d the same way Canvas/Text
// are — flattens into an isCanvas View whose onPaint blits a decoded
// CanvasImage (see View::toView(Image)). Set exactly one of `path` /
// `source`: `path` is decoded synchronously via liteui_image::decodeFile at
// addChild time; `source` is used as-is (for procedurally generated pixels, or
// pixels the app decoded/cached itself). `hdrSource` takes an ImageBuffer
// (e.g. RGBA32_FLOAT) instead and takes precedence over the others; see
// the field. If nothing yields a usable image, the node simply paints
// nothing (onError still fires).
struct Image {
  Style style;
  std::string path;
  std::vector<uint8_t> memoryData;
  // Works exactly like Text::label: assign a plain
  // std::shared_ptr<CanvasImage> for a fixed image (as before), or a
  // std::function<std::shared_ptr<CanvasImage>()> to have it re-polled
  // every dispatch cycle (click/key/timer) the same way a Text label
  // re-polls its own callback. Return a *different* shared_ptr when the
  // picture actually changes (comparison is by pointer, not pixel
  // content — cheap, and matches how the app naturally already tracks
  // "which image is current" in its own state) and this node repaints
  // itself with the new pixels; no addChild/setRoot needed.
  Dynamic<std::shared_ptr<CanvasImage>> source;
  ObjectFit fit = ObjectFit::Fill;
  // How the picture is filtered when it is scaled (see ImageSampling): Smooth
  // by default; Nearest for crisp pixel blocks; Auto for crisp when zoomed in
  // and smooth when zoomed out. Fixed for the life of the node.
  ImageSampling sampling = ImageSampling::Smooth;
  // Painted behind the image before it's drawn — visible in the
  // letterboxed margins Contain/ScaleDown/None can leave. Alpha 0
  // (default) means "leave transparent".
  Color backgroundColor = Color{0, 0, 0, 0};
  // Fired once, synchronously, from addChild(Image) — decoding happens
  // eagerly, not on a background thread — with the image's pixel
  // dimensions if decoding succeeded.
  std::function<void(int width, int height)> onLoad;
  std::function<void(const std::string &error)> onError;
  // High-precision source, same fixed-or-callback rules (and pointer-compare
  // change detection) as `source`. The buffer is converted once per new
  // pointer to an RGBA8 display copy (liteui_image::toCanvasImage): RGBA32F
  // is treated as linear light, clamped and sRGB-encoded, with no tone
  // mapping; an RGBA8 buffer is shown unchanged. Mutating a buffer in place
  // is not detected: hand over a new shared_ptr. Declared last so existing
  // positional initialisation of Image keeps working.
  Dynamic<std::shared_ptr<ImageBuffer>> hdrSource;
  // Output transform for hdrSource (exposure, clamp mode). Fixed, or a
  // callback polled every dispatch cycle like `source`: when the returned
  // settings differ from the last ones the display copy is rebuilt and the
  // node repaints, so an exposure slider needs no new buffer. Ignored for
  // RGBA8 buffers and for the other sources.
  Dynamic<DisplaySettings> displaySettings;
};
