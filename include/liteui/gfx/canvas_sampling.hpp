#pragma once

#include <algorithm>
#include <cmath>

#include "liteui/gfx/canvas_types.hpp"

namespace liteui_canvas_sampling {
// Auto picks Nearest from this many device pixels per source pixel upwards;
// below it, smooth draws are "minified" and use the downscale filter.
inline constexpr float kAutoNearestMinScale = 1.0f;

// The concrete filter a backend applies to one drawImage().
//   Linear  - plain bilinear (magnified or ~1:1 smooth draws)
//   Nearest - nearest neighbour
//   Mipmap  - minified smooth draw: use the backend's downscale filter
enum class ImageFilter { Linear, Nearest, Mipmap };

// True when the image should be sampled nearest-neighbour.
//   a,b,c,d : linear part of the transform that maps user space to device
//             space (x' = a*x + c*y, y' = b*x + d*y). Column (a,b) is where
//             the user x axis goes, (c,d) where the y axis goes.
//   rx,ry   : destination size / source size of the drawImage rectangle.
//   dpr     : device pixels per unit that is NOT already inside a..d. The GL
//             backend's matrix already contains the device scale, so it
//             passes 1; the Direct2D and Cairo transforms exclude it, so they
//             pass devicePixelRatio().
// Auto uses the SMALLER axis scale: an image squeezed on one axis aliases
// even if it is stretched on the other. Degenerate or non-finite scales fall
// back to Smooth.
inline bool useNearest(ImageSampling mode, float a, float b, float c, float d,
                       float rx, float ry, float dpr = 1.0f) {
  if (mode == ImageSampling::Nearest)
    return true;
  if (mode == ImageSampling::Smooth)
    return false;
  const float sx = std::hypot(a, b) * std::fabs(rx) * dpr;
  const float sy = std::hypot(c, d) * std::fabs(ry) * dpr;
  if (!std::isfinite(sx) || !std::isfinite(sy) || !(sx > 0.0f) || !(sy > 0.0f))
    return false;
  // The tolerance absorbs float noise: 0.8 * 1.25 must count as 1.
  return std::min(sx, sy) >= kAutoNearestMinScale - 1e-3f;
}

// useNearest() plus the minified case. Same inputs and conventions; Smooth and
// Auto draws whose smaller axis scale is below kAutoNearestMinScale are
// Mipmap, everything else smooth is Linear. Degenerate scales are Linear.
inline ImageFilter pickFilter(ImageSampling mode, float a, float b, float c,
                              float d, float rx, float ry, float dpr = 1.0f) {
  if (useNearest(mode, a, b, c, d, rx, ry, dpr))
    return ImageFilter::Nearest;
  const float sx = std::hypot(a, b) * std::fabs(rx) * dpr;
  const float sy = std::hypot(c, d) * std::fabs(ry) * dpr;
  if (!std::isfinite(sx) || !std::isfinite(sy) || !(sx > 0.0f) || !(sy > 0.0f))
    return ImageFilter::Linear;
  return std::min(sx, sy) < kAutoNearestMinScale - 1e-3f ? ImageFilter::Mipmap
                                                         : ImageFilter::Linear;
}
} // namespace liteui_canvas_sampling
