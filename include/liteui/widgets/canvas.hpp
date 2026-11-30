#pragma once

#include <cstdint>
#include <functional>
#include <memory>

#include "liteui/core/events.hpp"
#include "liteui/core/input.hpp"
#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/layout/style.hpp"

// Author-facing leaf node, addChild(Canvas)'d the same way Text is —
// flattened into a View with isCanvas=true (see View::toView(Canvas)).
// `onPaint` is invoked (with a CanvasContext bound to this node's own
// backing surface) whenever the canvas needs to be redrawn: once after
// the first layout, a resize, and again any time damage is reported through
// `damage` (CanvasDamage::invalidate — that's the mechanism an interactive
// canvas, like a paint program responding to pen strokes via `onPointerMove`,
// uses to request the next redraw; a handler just captures the shared_ptr)
// — plain drawing calls made once are *not* re-issued on every frame the
// way a real-time game loop's draw callback would be. The canvas keeps its
// pixels between onPaint calls and each call repaints only the invalidated
// region (CanvasContext::damage()); treat onPaint as "redraw this region
// from whatever app state it closes over" rather than "run every frame".
struct Canvas {
  Style style;
  std::function<void(CanvasContext &)> onPaint;
  // Pointer events — same semantics as on View (see the "Pointer events"
  // comment near PointerEvent). A paint program wants onPointerDown/Move/Up.
  PointerCallback onClick;
  PointerHandler onDoubleClick;
  PointerHandler onAuxClick;
  PointerHandler onContextMenu;
  PointerHandler onPointerDown;
  PointerHandler onPointerMove;
  PointerHandler onPointerUp;
  PointerHandler onPointerCancel;
  PointerHandler onPointerEnter;
  PointerHandler onPointerLeave;
  WheelHandler onWheel;
  // File / text drop — same semantics as on View (see DropEvent).
  DropHandler onDrop;
  DropHandler onDragEnter;
  DropHandler onDragOver;
  DropHandler onDragLeave;
  // The canvas keeps its pixels between onPaint calls. Report what changed
  // through `damage` (CanvasDamage::invalidate, callable from any thread): the
  // next onPaint then runs with ctx.damage() set to that region, only that
  // region is cleared and drawn into (everything else is clipped away and
  // untouched), and on the GPU backends only that region is resolved/uploaded.
  // A canvas without `damage` is painted once (and again after a resize).
  // Anything that destroys the pixels (first paint, resize, device loss) turns
  // the next onPaint into a full repaint with ctx.isFullRepaint() true, so an
  // onPaint must handle that case too. To repaint everything, invalidate
  // DirtyRect::everything().
  std::shared_ptr<CanvasDamage> damage;
  bool focusable = false;
  std::function<void()> onFocus;
  std::function<void()> onBlur;
  std::function<void(KeyEvent)> onKeyDown;
  std::function<void(uint32_t)> onTextInput;
};
