#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "liteui/core/input.hpp"

// ---------------------------------------------------------------------------
// Pointer events (modelled on the DOM pointer-events API).
//
// Dispatch model, written down once:
//
//  * Down / move / up / click / wheel go to the DEEPEST view under the pointer
//    that has a handler for that event, then BUBBLE to its ancestors (also
//    only those with a handler) until a handler calls e.stopPropagation().
//    A Position::Absolute view bubbles to its parent in the tree, like the
//    DOM, not to whatever happens to be painted beneath it.
//  * Views without a handler are transparent to the pointer; so are disabled
//    views.
//  * Capture: a press captures the pointer. The capture target is the view
//    that called stopPropagation() in its onPointerDown, or, if none did, the
//    deepest view whose onPointerDown ran. While any button is held, moves
//    and the final up go to the capture target (then bubble from it) even
//    when the pointer is outside it. It ends when the last button is
//    released, or via onPointerCancel (focus loss, OS taking over the mouse).
//    onPointerCancel is NOT fired for a view that is being destroyed (a
//    keyed-list rebuild, setRoot()): the view may already be gone.
//  * onPointerEnter / onPointerLeave do not bubble. They follow the same
//    hover flag that drives Style::hoverColor, so they are purely geometric
//    and are not suppressed while another view holds capture.
//  * onClick fires for the LEFT button only, and only if the release lands on
//    the same view the press did. Middle = onAuxClick, right = onContextMenu
//    (fired on release). onDoubleClick follows a second left click within
//    500 ms and 4 px; PointerEvent::clickCount holds the running count.
//  * onWheel: if no handler calls stopPropagation(), the wheel falls through
//    to the existing overflow scrolling.
//  * Pen and touch use the same events. A pen tip touching down, or a finger,
//    is MouseButton::Left (so clicks and double-clicks work for them with no
//    extra code); the pen's barrel button is Right and its second barrel
//    button Middle; the eraser end sets PointerEvent::eraser. Each pen tool
//    and finger has its own pointerId, capture, and click pairing. A pen
//    reports hover (moves with buttons == 0, pressure 0) before and after
//    contact and drives onPointerEnter/Leave and hover colours like a mouse;
//    a finger has no hover, so it only produces events while it is down.
//    Touch panning of scrollable content (Style::contentPanEnabled) and
//    scrollbar grabs work for fingers and pens as for the mouse, one pointer
//    at a time. onPointerCancel is also what a touch gets when the system
//    takes it over (a compositor gesture, a lost capture).
//  * Coordinates in an event are rewritten for each view the event reaches:
//    x/y are local to the view whose handler is running; windowX/windowY
//    are not.
// ---------------------------------------------------------------------------
enum class PointerType : uint8_t { Mouse, Pen, Touch };

// The mouse cursor shown over a view; see Style::cursor. The names follow
// CSS's `cursor` keywords. `Inherit` (the default) means "use my parent's";
// the root's fallback is `Default`.
enum class Cursor : uint8_t {
  Inherit, // CSS `inherit`/`auto`: take the nearest ancestor's cursor
  Default, // the ordinary arrow
  None,    // hide the cursor
  Pointer, // hand, for things that are clickable
  Text,    // I-beam
  Crosshair,
  Move,     // four-way arrows
  Grab,     // open hand
  Grabbing, // closed hand
  NotAllowed,
  Wait,     // busy, blocks the UI
  Progress, // busy, but still interactive
  Help,
  ResizeEW, // <->
  ResizeNS,
  ResizeNESW, // diagonal
  ResizeNWSE,
  ZoomIn,
  ZoomOut,
};

// One position sample of a pointer, in WINDOW coordinates (see
// PointerEvent::coalesced and PointerEvent::toLocal).
struct PointerSample {
  float x = 0, y = 0;
  float pressure = 0;
  float tiltX = 0, tiltY = 0, twist = 0;
  uint64_t timeMs = 0;
};

struct PointerEvent {
  float x = 0, y = 0; // local to the view whose handler is running
  float windowX = 0, windowY = 0;
  // Which pointer this is. The mouse is always 1; every pen tool and every
  // finger contact gets its own id for as long as it exists, so several
  // touches can be in flight at once, each with its own capture and clicks.
  uint32_t pointerId = 1;
  // The primary pointer of its type: the mouse; the first finger that went
  // down (until it lifts); a pen.
  bool isPrimary = true;
  MouseButton button = MouseButton::None; // the button that changed (down/up)
  uint8_t buttons = 0; // bitmask (buttonBit) of buttons currently held,
                       // AFTER this event's change
  KeyModifiers mods;
  PointerType type = PointerType::Mouse;
  float pressure = 0.5f; // 0..1 (mouse: 0.5 while a button is held, else 0)
  float tiltX = 0, tiltY = 0, twist = 0;
  bool eraser = false;
  uint8_t clickCount = 0; // onClick / onDoubleClick only; 0 elsewhere
  uint64_t timeMs = 0;    // monotonic milliseconds (arbitrary epoch)

  // onPointerMove only: EVERY position the pointer reported since the
  // previous move event, oldest first, ending with this event's own position
  // — so a fast pen stroke loses no samples even though handlers run once per
  // frame. Always at least one entry on a move; empty on other events. Valid
  // only while the handler runs: copy what you need. Window coordinates; use
  // toLocal() for the view the handler belongs to.
  std::span<const PointerSample> coalesced;
  PointerSample toLocal(PointerSample sample) const {
    sample.x += x - windowX;
    sample.y += y - windowY;
    return sample;
  }

  // Stops this event from reaching any further (ancestor) view.
  void stopPropagation() { stopped_ = true; }
  bool propagationStopped() const { return stopped_; }
  // True if `b` is currently held.
  bool held(MouseButton b) const { return (buttons & buttonBit(b)) != 0; }
  // A copy that hasn't been stopped yet (for firing a second event off the
  // same data, e.g. onDoubleClick after onClick).
  PointerEvent fresh() const {
    PointerEvent c = *this;
    c.stopped_ = false;
    return c;
  }

private:
  bool stopped_ = false;
};

struct WheelEvent {
  float x = 0, y = 0; // local to the view whose handler is running
  float windowX = 0, windowY = 0;
  float dx = 0, dy = 0; // pixels; +dy = content scrolls down, +dx = right
  bool precise = false; // trackpad-style pixel deltas vs. a notched
                        // wheel. Backends that cannot tell leave false.
  KeyModifiers mods;
  uint64_t timeMs = 0;

  // Stops bubbling AND suppresses the built-in overflow scrolling.
  void stopPropagation() { stopped_ = true; }
  bool propagationStopped() const { return stopped_; }

private:
  bool stopped_ = false;
};

using PointerHandler = std::function<void(PointerEvent &)>;
using WheelHandler = std::function<void(WheelEvent &)>;

// ---- File / text drop ----------------------------------------------------
// Something dragged in from another application (a file manager, a browser,
// an editor) and dropped on the window. Views opt in with onDrop; onDragEnter /
// onDragOver / onDragLeave let the same view show a highlight.
//
//  * The target is the DEEPEST enabled view under the pointer that has an
//    onDrop handler (disabled views are transparent, like pointer events).
//    Only that one view is told: nothing bubbles. When no view qualifies, the
//    window-level LiteUI::setFileDropHandler gets the drop instead, if set.
//  * onDragEnter fires when the drag first reaches the target (followed at
//    once by an onDragOver with the entry position), onDragOver on every
//    motion inside it, onDragLeave when it moves to another target,
//    leaves the window, or is dropped (onDragLeave runs right BEFORE onDrop,
//    so a highlight is always cleared). None of them bubble.
//  * A drag is only accepted (drop cursor/effect "copy") over a target or
//    when a window-level handler exists; elsewhere the OS shows "not allowed".
//  * `paths` and `text` are only filled in onDrop. Before the drop, only
//    `hasFiles` / `hasText` say what is being dragged (Wayland cannot read
//    the data before the drop).
//  * `paths` are absolute UTF-8 file-system paths. `text` is dropped text, or
//    the URL(s) one per line when a URI list holds no files.
//  * Handlers run on the UI thread and should return quickly: on Windows the
//    dragging application waits for them. Start long work elsewhere.
//  * Nothing is moved, deleted or opened: the drop is always a "copy".
struct DropEvent {
  float x = 0, y = 0; // local to the view whose handler is running
  float windowX = 0, windowY = 0;
  bool hasFiles = false;          // the drag carries files
  bool hasText = false;           // the drag carries text or a URL
  std::vector<std::string> paths; // onDrop only
  std::string text;               // onDrop only
  KeyModifiers mods;
};
using DropHandler = std::function<void(DropEvent &)>;

// The type of View::onClick (and Canvas::onClick). Accepts either
//   [&](PointerEvent &e) { ... }   // bubbles to ancestors unless the handler
//                                  // calls e.stopPropagation()
//   [&] { ... }                    // short form: runs, then ENDS bubbling
//                                  // (a no-argument handler cannot call
//                                  // stopPropagation(), so it is taken to have
//                                  // handled the click)
class PointerCallback {
public:
  PointerCallback() = default;
  PointerCallback(std::nullptr_t) {} // NOLINT(misc-explicit-constructor)
  template <class F>
    requires(!std::is_same_v<std::decay_t<F>, PointerCallback> &&
             !std::is_same_v<std::decay_t<F>, std::nullptr_t> &&
             (std::is_invocable_v<std::decay_t<F> &, PointerEvent &> ||
              std::is_invocable_v<std::decay_t<F> &>))
  PointerCallback(F &&f) { // NOLINT(misc-explicit-constructor)
    if constexpr (std::is_invocable_v<std::decay_t<F> &, PointerEvent &>) {
      fn_ = std::forward<F>(f);
    } else {
      endsBubbling_ = true;
      fn_ = [g = std::forward<F>(f)](PointerEvent &) mutable { g(); };
    }
  }
  explicit operator bool() const { return static_cast<bool>(fn_); }
  void operator()(PointerEvent &e) const { fn_(e); }
  // Direct call without an event.
  void operator()() const {
    PointerEvent e;
    fn_(e);
  }
  // True if constructed from a no-argument callable (see above).
  bool endsBubbling() const { return endsBubbling_; }

private:
  std::function<void(PointerEvent &)> fn_;
  bool endsBubbling_ = false;
};
