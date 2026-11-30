#pragma once

#include <cstdint>

// How a scene-linear image (RGBA32_FLOAT) is turned into 8-bit display
// pixels. Only the output transform lives here; storage and colour space
// are separate properties (see PixelFormat / ImageBuffer).
enum class ClampMode : uint8_t {
  PerChannel, // clip each of r,g,b to 0..1 (simple; very bright colours go
              // toward a primary or white)
  PreserveHue // if the brightest channel exceeds 1, scale r,g,b together so
              // it lands on 1 (keeps the r:g:b ratio); negatives still clip
};

// Display transform used by liteui_image::makeDisplayImage and by
// Image::displaySettings. Today: exposure in stops, a clamp mode, and a
// fixed sRGB output encoding. Applies to RGBA32_FLOAT sources only; RGBA8
// images are already display-referred and pass through unchanged, so
// ordinary UI assets keep their expected appearance.
//
// Room for later (deliberately not implemented yet, so this struct can grow
// without changing makeDisplayImage's signature):
//  - tone-mapping curves (filmic / Reinhard / ACES-style) ahead of the clamp
//  - other output colour spaces (Display P3, Rec.2020, gamma 2.2/2.4) and a
//    working-space -> display-space 3x3 matrix; ICC profiles
//  - highlight roll-off / soft clip and a configurable white point
//  - an RGBA16_FLOAT / RGBA32_FLOAT output option to upload float textures
//    directly once a backend supports them (no 8-bit quantisation)
//  - dithering before 8-bit quantisation to hide banding in gradients
//  - black point, contrast and saturation (develop-style adjustments belong
//    in the separate RAW/photo module, not here)
struct DisplaySettings {
  float exposureEv = 0.0f; // stops: linear rgb *= 2^exposureEv (non-finite ->
                           // 0, limited to +-32)
  ClampMode clamp = ClampMode::PerChannel;

  bool operator==(const DisplaySettings &) const = default;
};

// How a decoded image's aspect ratio is reconciled with the box it's
// drawn into — same semantics as CSS object-fit.
enum class ObjectFit { Fill, Contain, Cover, None, ScaleDown };
