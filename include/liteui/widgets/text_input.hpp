#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>

#include "liteui/core/color.hpp"
#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/layout/style.hpp"
#include "liteui/widgets/text.hpp"

// Mutable state for a TextInput, held by shared_ptr so every copy of the
// View a TextInput flattens into (addChild copies Views) still shares one
// live cursor/focus/blink state.
struct TextInputState {
  std::string text;
  size_t cursor = 0; // byte offset; ASCII-only, same limitation as before
  bool focused = false;
  bool blinkOn = true;
  // The canvas's damage handle (the very first paint is always a full one).
  std::shared_ptr<CanvasDamage> damage = std::make_shared<CanvasDamage>();
  void markDirty() const { damage->invalidate(DirtyRect::everything()); }
  int blinkTimerHandle = -1;
  float scrollOffset = 0.0f;
  bool requestFocus = false;
};

// Author-facing single-line text field. addChild(TextInput) flattens this
// into a Canvas-backed View (see View::toView(TextInput)) with a blinking
// caret, click-to-position, arrow-key navigation, and text editing already
// wired up. For anything this doesn't cover, build a Canvas node by hand
// using the same liteui_text::caretIndexForX helper this uses internally.
struct TextInput {
  Style style;
  std::string text;
  std::string placeholder;
  float fontSize = 16.0f;
  FontWeight fontWeight = FontWeight::Regular;
  std::string fontFamily;
  Color textColor = Color{0, 0, 0};
  Color placeholderColor = Color{160, 160, 160};
  Color caretColor = Color{20, 20, 20};
  Color borderColor = Color{180, 180, 180};
  Color focusedBorderColor = Color{50, 120, 220};
  float leftPadding = 6.0f;
  std::function<void(const std::string &)> onChange;
  std::function<void(const std::string &)> onSubmit; // fires on Enter

  std::shared_ptr<TextInputState> state = std::make_shared<TextInputState>();
};
