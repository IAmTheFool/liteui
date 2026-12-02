// widgets/text_input.cpp
//
// View::toView for the TextInput widget.

#include <liteui/liteui.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include "liteui/core/color.hpp"
#include "liteui/core/dynamic.hpp"
#include "liteui/core/events.hpp"
#include "liteui/core/input.hpp"
#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/layout/view.hpp"
#include "liteui/platform/clipboard.hpp"
#include "liteui/widgets/text.hpp"
#include "liteui/widgets/text_input.hpp"
#include "text/text_backend.hpp"
#include "window/window_impl.hpp"

View View::toView(TextInput ti) {
  auto state = ti.state;
  state->text = ti.text;
  state->cursor = state->text.size();

  TextStyle ts;
  ts.fontSize = ti.fontSize;
  ts.fontWeight = ti.fontWeight;
  ts.fontFamily = ti.fontFamily;

  Color textColor = ti.textColor;
  Color placeholderColor = ti.placeholderColor;
  Color caretColor = ti.caretColor;
  Color borderColor = ti.borderColor;
  Color focusedBorderColor = ti.focusedBorderColor;
  float leftPad = ti.leftPadding;
  std::string placeholder = ti.placeholder;
  auto onChange = ti.onChange;
  auto onSubmit = ti.onSubmit;

  View v;
  v.style = std::move(ti.style);
  v.isCanvas = true;
  v.focusable = true;

  // Border color reflects focus automatically — overrides whatever the
  // caller set on style.borderColor.
  v.style.borderColor = [state, borderColor, focusedBorderColor] {
    return state->focused ? focusedBorderColor : borderColor;
  };

  v.canvasDamage = state->damage;

  v.wantsFocus = [state]() -> bool {
    if (!state->requestFocus)
      return false;
    state->requestFocus = false;
    return true;
  };

  v.onPaint = [state, ts, textColor, placeholderColor, caretColor, leftPad,
               placeholder](CanvasContext &ctx) {
    float availW = std::max(0.0f, ctx.width() - leftPad * 2.0f);

    // Keep the caret in view: scroll right if it's past the visible edge,
    // scroll left if it's before the start of the visible window.
    liteui_text::Measurement cursorM = liteui_text::measure(
        state->text.substr(0, state->cursor), ts, resolveStatic(ts.fontSize),
        resolveStatic(ts.fontWeight), resolveStatic(ts.fontStyle), -1);
    float cursorX = cursorM.width;
    if (cursorX - state->scrollOffset > availW)
      state->scrollOffset = cursorX - availW;
    if (cursorX - state->scrollOffset < 0.0f)
      state->scrollOffset = cursorX;

    // Never scroll past the end of the text (e.g. after deleting chars).
    liteui_text::Measurement fullM = liteui_text::measure(
        state->text, ts, resolveStatic(ts.fontSize),
        resolveStatic(ts.fontWeight), resolveStatic(ts.fontStyle), -1);
    float maxScroll = std::max(0.0f, fullM.width - availW);
    state->scrollOffset = std::clamp(state->scrollOffset, 0.0f, maxScroll);

    // Clip to the field's own bounds so scrolled-off text/caret don't
    // paint outside the box.
    ctx.save();
    ctx.beginPath();
    ctx.rect(0, 0, ctx.width(), ctx.height());
    ctx.clip();

    ctx.setFont(ts.fontFamily, resolveStatic(ts.fontSize),
                resolveStatic(ts.fontWeight), resolveStatic(ts.fontStyle));
    ctx.setTextBaseline(TextBaseline::Middle);
    ctx.setTextAlign(TextAlign::Start);

    float textX = leftPad - state->scrollOffset;
    if (state->text.empty() && !state->focused) {
      ctx.setFillColor(placeholderColor);
      ctx.fillText(placeholder, leftPad, ctx.height() / 2.0f);
    } else {
      ctx.setFillColor(textColor);
      ctx.fillText(state->text, textX, ctx.height() / 2.0f);
    }

    if (state->focused && state->blinkOn) {
      float cx = textX + cursorX;
      ctx.setFillColor(caretColor);
      ctx.fillRect(cx, 5.0f, 1.5f, std::max(0.0f, ctx.height() - 10.0f));
    }

    ctx.restore();
  };

  v.onPointerDown = [state, ts, leftPad](PointerEvent &e) {
    if (e.button != MouseButton::Left)
      return; // only the primary button places the caret
    state->cursor = liteui_text::caretIndexForX(
        state->text, ts, resolveStatic(ts.fontSize),
        resolveStatic(ts.fontWeight), resolveStatic(ts.fontStyle),
        e.x - leftPad + state->scrollOffset);
    state->blinkOn = true;
    state->markDirty();
    e.stopPropagation(); // the field owns the press; don't also click a parent
  };

  v.onFocus = [state] {
    state->focused = true;
    state->blinkOn = true;
    state->markDirty();
    if (state->blinkTimerHandle < 0 && LiteUIImpl::current()) {
      state->blinkTimerHandle =
          LiteUIImpl::current()->addInterval(530, [state] {
            state->blinkOn = !state->blinkOn;
            state->markDirty();
          });
    }
  };
  v.onBlur = [state] {
    state->focused = false;
    state->markDirty();
    if (state->blinkTimerHandle >= 0 && LiteUIImpl::current()) {
      LiteUIImpl::current()->removeInterval(state->blinkTimerHandle);
      state->blinkTimerHandle = -1;
    }
  };

  v.onKeyDown = [state, onChange, onSubmit](KeyEvent e) {
    switch (e.key) {
    case Key::Left:
      if (state->cursor > 0)
        state->cursor--;
      break;
    case Key::Right:
      if (state->cursor < state->text.size())
        state->cursor++;
      break;
    case Key::Home:
      state->cursor = 0;
      break;
    case Key::End:
      state->cursor = state->text.size();
      break;
    case Key::Backspace:
      if (state->cursor > 0) {
        state->text.erase(state->cursor - 1, 1);
        state->cursor--;
        if (onChange)
          onChange(state->text);
      }
      break;
    case Key::Delete:
      if (state->cursor < state->text.size()) {
        state->text.erase(state->cursor, 1);
        if (onChange)
          onChange(state->text);
      }
      break;
    case Key::Enter:
      if (onSubmit)
        onSubmit(state->text);
      return; // don't touch blink/dirty for a submit
    case Key::V: {
      if (!e.mods.ctrl)
        return;
      std::string clip = liteui_clipboard::getTextWithFallback();
      // single-line field: strip line breaks, and keep ASCII-only to match
      // this widget's byte-offset cursor (see note below)
      clip.erase(std::remove_if(clip.begin(), clip.end(),
                                [](unsigned char c) {
                                  return c == '\n' || c == '\r' || c >= 0x80;
                                }),
                 clip.end());
      if (clip.empty())
        return;
      state->text.insert(state->cursor, clip);
      state->cursor += clip.size();
      if (onChange)
        onChange(state->text);
      break;
    }
    default:
      return;
    }
    state->blinkOn = true;
    state->markDirty();
  };

  v.onTextInput = [state, onChange](uint32_t cp) {
    if (cp >= 0x20 && cp < 128) {
      state->text.insert(state->cursor, 1, static_cast<char>(cp));
      state->cursor++;
      state->blinkOn = true;
      state->markDirty();
      if (onChange)
        onChange(state->text);
    }
  };

  return v;
}
