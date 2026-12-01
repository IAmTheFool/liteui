#pragma once

// Pure-CPU helpers of the OpenGL ES canvas backend (no GL calls, so the unit
// tests exercise them directly): vertex layout, gradient ramps, blend-factor
// tables, glyph-atlas packing.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "liteui/core/color.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_types.hpp"

#if !defined(_WIN32)
#include "platform/linux_common.hpp"
#endif

namespace liteui_canvas_gl {

// One vertex. Position is in canvas pixels (y down, already transformed by
// the CTM on the CPU so that draws with different transforms can share one
// batch). The fragment colour is  paint * (r,g,b,a):  for a solid paint the
// paint is 1 and (r,g,b,a) is the premultiplied colour; for textures and
// gradients (r,g,b,a) is just the premultiplied globalAlpha. u,v are
// texture coordinates (0,0 = first row of the image), unused by other paints.
struct Vertex {
  float x, y;
  float r, g, b, a;
  float u = 0, v = 0;
};

// ---- pure CPU helpers (no GL; unit-testable) ----------------------------

// Inverse of the affine map x' = a*x + c*y + e, y' = b*x + d*y + f, written
// as a column-major 3x3 for glUniformMatrix3fv. False if it is singular.
inline bool invert2x3(float a, float b, float c, float d, float e, float f,
                      float out[9]) {
  float det = a * d - b * c;
  if (!(std::fabs(det) > 1e-12f))
    return false;
  float id = 1.0f / det;
  float ia = d * id, ib = -b * id, ic = -c * id, idd = a * id;
  float ie = -(ia * e + ic * f), iff = -(ib * e + idd * f);
  const float m[9] = {ia, ib, 0, ic, idd, 0, ie, iff, 1};
  std::copy(m, m + 9, out);
  return true;
}

// Gradient colour ramp: kRampSize premultiplied RGBA8 texels sampled by the
// shader with t in [0,1]. Colours interpolate in straight (non-premultiplied)
// RGBA and are premultiplied afterwards, like Cairo/pixman. Before the first
// stop and after the last the end colours extend. No stops -> transparent.
constexpr int kRampSize = 1024;
inline void buildRamp(const CanvasGradient &g, uint8_t *out) {
  std::vector<CanvasGradientStop> s = g.stops;
  for (auto &st : s)
    st.offset = std::clamp(st.offset, 0.0f, 1.0f);
  std::stable_sort(s.begin(), s.end(),
                   [](const CanvasGradientStop &a, const CanvasGradientStop &b) {
                     return a.offset < b.offset;
                   });
  for (int i = 0; i < kRampSize; ++i) {
    float t = static_cast<float>(i) / (kRampSize - 1);
    float c[4] = {0, 0, 0, 0};
    if (!s.empty()) {
      size_t j = 0; // first stop with offset > t
      while (j < s.size() && s[j].offset <= t)
        ++j;
      auto col = [](const Color &k, float *o) {
        o[0] = k.r;
        o[1] = k.g;
        o[2] = k.b;
        o[3] = k.a;
      };
      if (j == 0) {
        col(s.front().color, c);
      } else if (j == s.size()) {
        col(s.back().color, c);
      } else {
        float l[4], r[4];
        col(s[j - 1].color, l);
        col(s[j].color, r);
        float span = s[j].offset - s[j - 1].offset;
        float k = span > 0 ? (t - s[j - 1].offset) / span : 1.0f;
        for (int q = 0; q < 4; ++q)
          c[q] = l[q] + (r[q] - l[q]) * k;
      }
    }
    float a = c[3] / 255.0f;
    out[i * 4 + 0] = static_cast<uint8_t>(std::lround(c[0] * a));
    out[i * 4 + 1] = static_cast<uint8_t>(std::lround(c[1] * a));
    out[i * 4 + 2] = static_cast<uint8_t>(std::lround(c[2] * a));
    out[i * 4 + 3] = static_cast<uint8_t>(std::lround(c[3]));
  }
}

// Straight RGBA8 -> premultiplied RGBA8 (what the GPU textures hold).
inline void premultiplyImage(const CanvasImage &img,
                             std::vector<uint8_t> &out) {
  size_t n = static_cast<size_t>(img.width) * img.height;
  out.resize(n * 4);
  for (size_t i = 0; i < n; ++i) {
    const uint8_t *s = &img.pixels[i * 4];
    uint8_t *d = &out[i * 4];
    d[0] = static_cast<uint8_t>((s[0] * s[3] + 127) / 255);
    d[1] = static_cast<uint8_t>((s[1] * s[3] + 127) / 255);
    d[2] = static_cast<uint8_t>((s[2] * s[3] + 127) / 255);
    d[3] = s[3];
  }
}

// Blend factors for each globalCompositeOperation (premultiplied alpha;
// "source" = the shape being drawn, "destination" = the canvas so far).
// Kept as plain data so the algebra can be unit-tested against the W3C
// compositing formulas without a GL context; the Renderer maps them to GL.
// Multiply is not expressible with blend factors (it needs both the source
// and destination colour in one product plus extra terms), so the shader
// computes it from a copy of the destination and blending just replaces.
enum class BlendFactor {
  Zero,
  One,
  SrcAlpha,
  OneMinusSrcAlpha,
  DstAlpha,
  OneMinusDstAlpha,
  DstColor,
  OneMinusDstColor
};
struct BlendFactors {
  BlendFactor srcRgb, dstRgb, srcA, dstA;
};
inline BlendFactors blendFactorsFor(CompositeOp op) {
  using F = BlendFactor;
  auto same = [](F s, F d) { return BlendFactors{s, d, s, d}; };
  switch (op) {
  case CompositeOp::SourceIn:
    return same(F::DstAlpha, F::Zero);
  case CompositeOp::SourceOut:
    return same(F::OneMinusDstAlpha, F::Zero);
  case CompositeOp::SourceAtop:
    return same(F::DstAlpha, F::OneMinusSrcAlpha);
  case CompositeOp::DestinationOver:
    return same(F::OneMinusDstAlpha, F::One);
  case CompositeOp::DestinationIn:
    return same(F::Zero, F::SrcAlpha);
  case CompositeOp::DestinationOut:
    return same(F::Zero, F::OneMinusSrcAlpha);
  case CompositeOp::DestinationAtop:
    return same(F::OneMinusDstAlpha, F::SrcAlpha);
  case CompositeOp::Lighter:
    return same(F::One, F::One);
  case CompositeOp::Copy:
  case CompositeOp::Multiply: // shader writes the finished colour: replace
    return same(F::One, F::Zero);
  case CompositeOp::Xor:
    return same(F::OneMinusDstAlpha, F::OneMinusSrcAlpha);
  case CompositeOp::Screen:
    // Cs + Cb - Cs*Cb = Cs*(1-Cb) + Cb;  alpha: as + ab - as*ab likewise.
    return {F::OneMinusDstColor, F::One, F::OneMinusDstAlpha, F::One};
  case CompositeOp::SourceOver:
  default:
    return same(F::One, F::OneMinusSrcAlpha);
  }
}

// True if `text` contains characters that commonly render as colour glyphs
// (emoji, pictographs, flags, variation selector-16, zero-width joiner).
// Only such strings pay for the colour (RGBA) rasterization path. A false
// positive is harmless: the result looks identical to the normal path.
inline bool mayHaveColorGlyphs(const std::string &s) {
  const size_t n = s.size();
  for (size_t i = 0; i < n;) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp = c;
    size_t len = 1;
    if (c >= 0xF0 && c < 0xF8)
      len = 4, cp = c & 0x07;
    else if (c >= 0xE0)
      len = 3, cp = c & 0x0F;
    else if (c >= 0xC0)
      len = 2, cp = c & 0x1F;
    if (c >= 0x80 && (len == 1 || i + len > n)) { // malformed: skip a byte
      ++i;
      continue;
    }
    for (size_t k = 1; k < len; ++k)
      cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += len;
    if ((cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x2600 && cp <= 0x27BF) ||
        (cp >= 0x2300 && cp <= 0x23FF) || (cp >= 0x2B00 && cp <= 0x2BFF) ||
        cp == 0xFE0F || cp == 0x200D || cp == 0x00A9 || cp == 0x00AE ||
        cp == 0x203C || cp == 0x2049 || cp == 0x2122 || cp == 0x2139)
      return true;
  }
  return false;
}

// ---- text ---------------------------------------------------------------
// A shaped string rasterized to an 8-bit coverage bitmap by Pango/Cairo.
// The bitmap includes a transparent border so bilinear sampling can't pick
// up a neighbour's pixels. (offX, offY) is the bitmap's top-left corner in
// user units relative to the layout origin (the layout's own top-left);
// advance/height/baseline are the layout's size and baseline in user units
// (the same numbers the other backends use to place text).
struct RasterText {
  int w = 0, h = 0; // 0 x 0: the string inks nothing (e.g. only spaces)
  // Exactly one of these is filled. a8: 8-bit coverage, tinted by the paint
  // when drawn. rgba (color == true): premultiplied RGBA8 with the fill
  // colour already baked in, so colour glyphs (emoji) keep their own colours.
  std::vector<uint8_t> a8;
  bool color = false;
  std::vector<uint8_t> rgba;
  float offX = 0, offY = 0;
  float advance = 0, height = 0, baseline = 0;
};
// Where a RasterText lives in the atlas, plus the placement numbers above.
struct TextEntry {
  float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
  int w = 0, h = 0;
  bool color = false; // lives in the colour atlas
  float offX = 0, offY = 0, advance = 0, height = 0, baseline = 0;
};
struct OutlineContour {
  std::vector<float> xy; // x0,y0,x1,y1,... relative to the layout origin
  bool closed = false;
};
struct TextBox {
  float advance = 0, height = 0, baseline = 0;
};

// Shelf packer for the glyph atlas: rectangles go left to right along the
// current shelf; when one doesn't fit a new shelf starts below the tallest
// rectangle of the previous one. Simple, and wasteful only when heights vary
// wildly. reset() makes the whole area free again.
struct ShelfPacker {
  int size = 0, cursorX = 0, shelfY = 0, shelfH = 0;
  void reset() { cursorX = shelfY = shelfH = 0; }
  bool allocate(int w, int h, int &x, int &y) {
    if (w <= 0 || h <= 0 || w > size || h > size)
      return false;
    if (cursorX + w > size) {
      shelfY += shelfH;
      shelfH = 0;
      cursorX = 0;
    }
    if (shelfY + h > size)
      return false;
    x = cursorX;
    y = shelfY;
    cursorX += w;
    shelfH = std::max(shelfH, h);
    return true;
  }
};

// BEGIN-PANGO-CAIRO — the only code that talks to Pango/Cairo for canvas
// text; everything else sees RasterText/OutlineContour.

} // namespace liteui_canvas_gl
