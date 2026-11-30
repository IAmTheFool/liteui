#pragma once

#include <vector>

#include "liteui/core/color.hpp"

struct CanvasGradientStop {
  float offset; // 0..1
  Color color;
};

// A linear or radial gradient paint, built via the static factories and
// addColorStop(). Passed to CanvasContext::setFillGradient/
// setStrokeGradient (copied by value, so it's safe to build one on the
// stack and hand it straight to the setter).
struct CanvasGradient {
  enum class Kind { Linear, Radial } kind = Kind::Linear;
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // Linear: the two endpoints.
                                        // Radial: (x0,y0) inner circle
                                        // center, (x1,y1) outer circle
                                        // center.
  float r0 = 0, r1 = 0; // Radial only: inner/outer circle radii.
  std::vector<CanvasGradientStop> stops;

  static CanvasGradient linear(float x0, float y0, float x1, float y1) {
    CanvasGradient g;
    g.kind = Kind::Linear;
    g.x0 = x0;
    g.y0 = y0;
    g.x1 = x1;
    g.y1 = y1;
    return g;
  }
  static CanvasGradient radial(float x0, float y0, float r0, float x1, float y1,
                               float r1) {
    CanvasGradient g;
    g.kind = Kind::Radial;
    g.x0 = x0;
    g.y0 = y0;
    g.r0 = r0;
    g.x1 = x1;
    g.y1 = y1;
    g.r1 = r1;
    return g;
  }
  void addColorStop(float offset, Color color) {
    stops.push_back({offset, color});
  }
};

enum class LineCap { Butt, Round, Square };
enum class LineJoin { Miter, Round, Bevel };
enum class TextBaseline { Top, Middle, Alphabetic, Bottom };
enum class FillRule { NonZero, EvenOdd };

// Subset of HTML canvas's globalCompositeOperation. Fully honored on
// Linux (maps 1:1 onto cairo_operator_t); on Windows only SourceOver and
// Copy are distinguished (see the file-level Canvas limitations note).
enum class CompositeOp {
  SourceOver,
  SourceIn,
  SourceOut,
  SourceAtop,
  DestinationOver,
  DestinationIn,
  DestinationOut,
  DestinationAtop,
  Lighter,
  Copy,
  Xor,
  Multiply,
  Screen
};

// How drawImage() samples the source image.
//   Smooth  - smooth filtering (the historical behaviour, and the default):
//             bilinear, and where the image is drawn SMALLER than 1 device
//             pixel per source pixel a better downscale filter (mipmaps on GL,
//             high-quality cubic on Direct2D, Cairo's GOOD filter) so heavy
//             reductions average instead of aliasing.
//   Nearest - nearest neighbour: every output pixel is exactly one source
//             pixel, so magnified pixels stay crisp blocks.
//   Auto    - Nearest while the image is drawn at >= 1 device pixel per source
//             pixel (zoomed in), Smooth below that (zoomed out). Decided per
//             drawImage() call from the current transform, the destination/
//             source rectangle ratio and the device pixel ratio.
// Apps that pre-downscale an image themselves (e.g. downscaleImage() for a
// slider preview) should set Smooth explicitly, otherwise Auto sees the
// already-reduced image drawn magnified and picks Nearest.
// Saved and restored by save()/restore(). putImageData() is unaffected: it
// always blits 1:1.
enum class ImageSampling { Smooth, Nearest, Auto };
