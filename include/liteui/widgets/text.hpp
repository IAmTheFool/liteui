#pragma once

#include <cstddef>
#include <string>

#include "liteui/core/color.hpp"
#include "liteui/core/dynamic.hpp"
#include "liteui/layout/style.hpp"

// ---------------- Text: author-facing, leaf-only ----------------
enum class FontWeight : int {
  Thin = 100,
  ExtraLight = 200,
  Light = 300,
  Regular = 400,
  Medium = 500,
  SemiBold = 600,
  Bold = 700,
  ExtraBold = 800,
  Black = 900
};
enum class FontStyle { Normal, Italic };
enum class TextAlign { Start, Center, End, Justify };
enum class TextOverflow { Clip, Ellipsis };
enum class TextWrap { Wrap, NoWrap };

// Internal mirror of Text's styling fields, stored on the View a Text
// flattens into (see View::toView below). Kept as its own struct so View
// doesn't have to duplicate every Text field under a different name.
struct TextStyle {
  Dynamic<float> fontSize = 16.0f;
  Dynamic<FontWeight> fontWeight = FontWeight::Regular;
  Dynamic<FontStyle> fontStyle = FontStyle::Normal;
  std::string fontFamily; // empty = platform default UI font
  Dynamic<Color> color = Color{0, 0, 0};
  TextAlign align = TextAlign::Start;
  TextOverflow overflow = TextOverflow::Clip;
  TextWrap wrap = TextWrap::Wrap;
  float lineHeight = 0; // 0 = auto from font metrics
  float letterSpacing = 0;
  int maxLines = 0; // 0 = unlimited
  bool underline = false;
  bool strikethrough = false;
};

// Author-facing leaf node. addChild(Text) flattens this into a View (see
// View::toView) — Text itself never appears in the retained tree.
struct Text {
  Dynamic<std::string> label = std::string{};
  Style
      style; // layout only — width/height/margin/position/etc, reused from View
  float fontSize = 16.0f;
  FontWeight fontWeight = FontWeight::Regular;
  FontStyle fontStyle = FontStyle::Normal;
  std::string fontFamily;
  Dynamic<Color> color = Color{0, 0, 0};
  TextAlign align = TextAlign::Start;
  TextOverflow overflow = TextOverflow::Clip;
  TextWrap wrap = TextWrap::Wrap;
  float lineHeight = 0;
  float letterSpacing = 0;
  int maxLines = 0;
  bool underline = false;
  bool strikethrough = false;
};

// Text helper documented for authors of hand-built Canvas widgets: returns the
// byte index in `text` whose caret position is closest to `clickX` (measured
// from the text's own left edge).
namespace liteui_text {
size_t caretIndexForX(const std::string &text, const TextStyle &style,
                      float fontSize, FontWeight fontWeight,
                      FontStyle fontStyleVal, float clickX);
} // namespace liteui_text
