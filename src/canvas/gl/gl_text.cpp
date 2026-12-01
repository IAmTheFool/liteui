// src/canvas/gl/gl_text.cpp

// Canvas 2D context on Linux: text rasterization (Pango/Cairo) for the GL
// renderer's glyph atlases.

#include "canvas/gl/gl_text.hpp"
#include "platform/linux_common.hpp"
#include "text/text_platform.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "liteui/core/color.hpp"
#include "liteui/core/dynamic.hpp"
#include "liteui/widgets/text.hpp"
#include "text/text_backend.hpp"

namespace liteui_canvas_gl {
bool rasterizeText(const std::string &text, const TextStyle &ts,
                          float scale, const Color *bake, RasterText &out) {
  constexpr int kPad = 2, kMaxDim = 1024;
  cairo_surface_t *probeSurf = cairo_image_surface_create(CAIRO_FORMAT_A8, 1, 1);
  cairo_t *probe = cairo_create(probeSurf);
  cairo_scale(probe, scale, scale);
  PangoLayout *layout = liteui_text::makeLayout(
      text, ts, resolveStatic(ts.fontSize), resolveStatic(ts.fontWeight),
      resolveStatic(ts.fontStyle), -1, probe);
  PangoRectangle ink, logical;
  pango_layout_get_extents(layout, &ink, &logical);
  int pw = 0, ph = 0;
  pango_layout_get_pixel_size(layout, &pw, &ph);
  PangoLayoutIter *iter = pango_layout_get_iter(layout);
  int baseline = pango_layout_iter_get_baseline(iter) / PANGO_SCALE;
  pango_layout_iter_free(iter);
  out = RasterText{};
  out.advance = static_cast<float>(pw);
  out.height = static_cast<float>(ph);
  out.baseline = static_cast<float>(baseline);
  bool ok = true;
  if (ink.width > 0 && ink.height > 0) {
    // Whole-pixel box around the ink, in device pixels. The layout origin is
    // placed on a whole device pixel inside the bitmap so glyphs keep the
    // same pixel alignment they would have when drawn directly.
    const float k = 1.0f / PANGO_SCALE;
    int x0 = static_cast<int>(std::floor(ink.x * k * scale));
    int y0 = static_cast<int>(std::floor(ink.y * k * scale));
    int x1 = static_cast<int>(std::ceil((ink.x + ink.width) * k * scale));
    int y1 = static_cast<int>(std::ceil((ink.y + ink.height) * k * scale));
    int bw = x1 - x0 + 2 * kPad, bh = y1 - y0 + 2 * kPad;
    if (bw > kMaxDim || bh > kMaxDim) {
      ok = false;
    } else {
      const bool color = bake != nullptr;
      cairo_surface_t *surf = cairo_image_surface_create(
          color ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_A8, bw, bh);
      cairo_t *cr = cairo_create(surf);
      if (color) {
        // Greyscale antialiasing only: LCD subpixel fringes would be baked
        // into the bitmap as coloured edges.
        cairo_font_options_t *fo = cairo_font_options_create();
        cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY);
        cairo_set_font_options(cr, fo);
        cairo_font_options_destroy(fo);
      }
      cairo_translate(cr, kPad - x0, kPad - y0);
      cairo_scale(cr, scale, scale);
      pango_cairo_update_layout(cr, layout);
      if (color)
        cairo_set_source_rgba(cr, bake->r / 255.0, bake->g / 255.0,
                              bake->b / 255.0, bake->a / 255.0);
      else
        cairo_set_source_rgba(cr, 1, 1, 1, 1); // alpha only: A8 stores coverage
      cairo_move_to(cr, 0, 0);
      pango_cairo_show_layout(cr, layout);
      cairo_surface_flush(surf);
      const unsigned char *data = cairo_image_surface_get_data(surf);
      const int stride = cairo_image_surface_get_stride(surf);
      out.w = bw;
      out.h = bh;
      out.color = color;
      if (color) {
        // Cairo ARGB32 is premultiplied, stored B,G,R,A on little-endian
        // machines (a native 32-bit word otherwise); read it as a word and
        // write RGBA bytes.
        out.rgba.resize(static_cast<size_t>(bw) * bh * 4);
        for (int r = 0; r < bh; ++r) {
          const uint32_t *row = reinterpret_cast<const uint32_t *>(
              data + static_cast<size_t>(r) * stride);
          uint8_t *dst = &out.rgba[static_cast<size_t>(r) * bw * 4];
          for (int x = 0; x < bw; ++x) {
            uint32_t px = row[x];
            dst[x * 4 + 0] = static_cast<uint8_t>((px >> 16) & 0xFF);
            dst[x * 4 + 1] = static_cast<uint8_t>((px >> 8) & 0xFF);
            dst[x * 4 + 2] = static_cast<uint8_t>(px & 0xFF);
            dst[x * 4 + 3] = static_cast<uint8_t>((px >> 24) & 0xFF);
          }
        }
      } else {
        out.a8.resize(static_cast<size_t>(bw) * bh);
        for (int r = 0; r < bh; ++r)
          std::copy_n(data + static_cast<size_t>(r) * stride, bw,
                      out.a8.begin() + static_cast<size_t>(r) * bw);
      }
      out.offX = static_cast<float>(x0 - kPad) / scale;
      out.offY = static_cast<float>(y0 - kPad) / scale;
      cairo_destroy(cr);
      cairo_surface_destroy(surf);
    }
  }
  g_object_unref(layout);
  cairo_destroy(probe);
  cairo_surface_destroy(probeSurf);
  return ok;
}

bool outlineText(const std::string &text, const TextStyle &ts,
                        float tolerance, std::vector<OutlineContour> &out,
                        TextBox &box) {
  cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_A8, 1, 1);
  cairo_t *cr = cairo_create(surf);
  cairo_set_tolerance(cr, std::max(0.001f, tolerance));
  PangoLayout *layout = liteui_text::makeLayout(
      text, ts, resolveStatic(ts.fontSize), resolveStatic(ts.fontWeight),
      resolveStatic(ts.fontStyle), -1, cr);
  int pw = 0, ph = 0;
  pango_layout_get_pixel_size(layout, &pw, &ph);
  PangoLayoutIter *iter = pango_layout_get_iter(layout);
  int baseline = pango_layout_iter_get_baseline(iter) / PANGO_SCALE;
  pango_layout_iter_free(iter);
  box.advance = static_cast<float>(pw);
  box.height = static_cast<float>(ph);
  box.baseline = static_cast<float>(baseline);
  out.clear();
  cairo_move_to(cr, 0, 0);
  pango_cairo_layout_path(cr, layout);
  cairo_path_t *path = cairo_copy_path_flat(cr);
  for (int i = 0; i < path->num_data; i += path->data[i].header.length) {
    cairo_path_data_t *d = &path->data[i];
    switch (d->header.type) {
    case CAIRO_PATH_MOVE_TO:
      out.emplace_back();
      out.back().xy.push_back(static_cast<float>(d[1].point.x));
      out.back().xy.push_back(static_cast<float>(d[1].point.y));
      break;
    case CAIRO_PATH_LINE_TO:
      if (!out.empty()) {
        out.back().xy.push_back(static_cast<float>(d[1].point.x));
        out.back().xy.push_back(static_cast<float>(d[1].point.y));
      }
      break;
    case CAIRO_PATH_CLOSE_PATH:
      if (!out.empty())
        out.back().closed = true;
      break;
    default: // CURVE_TO can't occur in a flattened path
      break;
    }
  }
  cairo_path_destroy(path);
  g_object_unref(layout);
  cairo_destroy(cr);
  cairo_surface_destroy(surf);
  return true;
}
// END-PANGO-CAIRO
} // namespace liteui_canvas_gl
