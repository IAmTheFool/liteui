// widgets/to_view.cpp
//
// View::toView for the Text and Canvas widgets.

#include <liteui/liteui.hpp>

#include <utility>
#include "liteui/layout/view.hpp"
#include "liteui/widgets/canvas.hpp"
#include "liteui/widgets/text.hpp"

View View::toView(Text t) {
  View v;
  v.style = std::move(t.style);
  v.isText = true;
  v.text = std::move(t.label);
  v.textStyle.fontSize = t.fontSize;
  v.textStyle.fontWeight = t.fontWeight;
  v.textStyle.fontStyle = t.fontStyle;
  v.textStyle.fontFamily = std::move(t.fontFamily);
  v.textStyle.color = t.color;
  v.textStyle.align = t.align;
  v.textStyle.overflow = t.overflow;
  v.textStyle.wrap = t.wrap;
  v.textStyle.lineHeight = t.lineHeight;
  v.textStyle.letterSpacing = t.letterSpacing;
  v.textStyle.maxLines = t.maxLines;
  v.textStyle.underline = t.underline;
  v.textStyle.strikethrough = t.strikethrough;
  return v;
}

View View::toView(Canvas c) {
  View v;
  v.style = std::move(c.style);
  v.isCanvas = true;
  v.onPaint = std::move(c.onPaint);
  v.onClick = std::move(c.onClick);
  v.onDoubleClick = std::move(c.onDoubleClick);
  v.onAuxClick = std::move(c.onAuxClick);
  v.onContextMenu = std::move(c.onContextMenu);
  v.onPointerDown = std::move(c.onPointerDown);
  v.onPointerMove = std::move(c.onPointerMove);
  v.onPointerUp = std::move(c.onPointerUp);
  v.onPointerCancel = std::move(c.onPointerCancel);
  v.onPointerEnter = std::move(c.onPointerEnter);
  v.onPointerLeave = std::move(c.onPointerLeave);
  v.onWheel = std::move(c.onWheel);
  v.onDrop = std::move(c.onDrop);
  v.onDragEnter = std::move(c.onDragEnter);
  v.onDragOver = std::move(c.onDragOver);
  v.onDragLeave = std::move(c.onDragLeave);
  v.canvasDamage = std::move(c.damage);
  v.focusable = c.focusable;
  v.onFocus = std::move(c.onFocus);
  v.onBlur = std::move(c.onBlur);
  v.onKeyDown = std::move(c.onKeyDown);
  v.onTextInput = std::move(c.onTextInput);
  return v;
}
