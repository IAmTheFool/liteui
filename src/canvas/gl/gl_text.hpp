#pragma once

#include <string>
#include <vector>
#include "liteui/core/color.hpp"
#include "liteui/widgets/text.hpp"
#include "canvas/gl/gl_cpu.hpp"

#if !defined(_WIN32)
#include "platform/linux_common.hpp"
#endif

#if !defined(_WIN32)
namespace liteui_canvas_gl {
// Shapes and rasterizes `text` at `scale` device pixels per user unit
// (scale 1 = unscaled). Layout, fonts and metrics come from the same
// liteui_text::makeLayout as every other text in the library, so shaping,
// fallback fonts and line metrics match. With bake == nullptr the result is
// an 8-bit coverage mask; with a colour it is a premultiplied RGBA bitmap in
// which ordinary glyphs are drawn in that colour and colour glyphs (emoji)
// in their own. False if the bitmap would be unreasonably large.
bool rasterizeText(const std::string &text, const TextStyle &ts,
                          float scale, const Color *bake, RasterText &out);

// The glyph outlines of `text` as polylines (curves flattened to within
// `tolerance` user units), relative to the layout origin, plus the layout's
// size and baseline. This is what strokeText strokes.
bool outlineText(const std::string &text, const TextStyle &ts,
                        float tolerance, std::vector<OutlineContour> &out,
                        TextBox &box);
} // namespace liteui_canvas_gl
#endif // !_WIN32
