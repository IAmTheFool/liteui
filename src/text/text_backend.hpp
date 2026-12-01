#pragma once

#include <string>

#include "liteui/widgets/text.hpp"

// Text measurement backend: DirectWrite on Windows, Pango/Cairo on Linux. Only
// liteui_layout::measureNatural (for sizing) and the renderers (for painting)
// call into it. The rest of the backend is private to its translation unit.
namespace liteui_text {

struct Measurement {
  float width, height;
};

// Natural size of `text` laid out in `availWidth` (< 0: unconstrained).
Measurement measure(const std::string &text, const TextStyle &style,
                    float fontSize, FontWeight fontWeight,
                    FontStyle fontStyleVal, float availWidth);

} // namespace liteui_text
