#pragma once

#include "liteui/core/dynamic.hpp"
#include "liteui/core/events.hpp"
#include "liteui/core/input.hpp"
#include "liteui/layout/view.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <vector>

// ---------------------------------------------------------------------------
// liteui_pointer — pointer hit-testing and event routing, with no window,
// platform or renderer dependency (so the unit tests can drive it directly).
// LiteUIImpl owns one Router and its platform backends translate native
// mouse messages into PointerEvent / WheelEvent calls on it. See the
// "Pointer events" comment above PointerEvent for the semantics.
// ---------------------------------------------------------------------------
namespace liteui_pointer {

// A rectangle used to accumulate the intersection of every scrollable
// ancestor's viewport as we walk down the tree, so painting and
// hit-testing can both tell "is this point/pixel actually visible, or
// has it scrolled behind a clipping ancestor". Defaults to "the whole
// plane" so the root of any walk starts unclipped.
struct ClipRect {
  float x0 = -std::numeric_limits<float>::infinity();
  float y0 = -std::numeric_limits<float>::infinity();
  float x1 = std::numeric_limits<float>::infinity();
  float y1 = std::numeric_limits<float>::infinity();
  bool contains(float px, float py) const {
    return px >= x0 && px < x1 && py >= y0 && py < y1;
  }
  // Narrows this clip to also be inside the given box — used every time
  // we descend into a scroll container's children.
  ClipRect intersect(float bx, float by, float bw, float bh) const {
    return {std::max(x0, bx), std::max(y0, by), std::min(x1, bx + bw),
            std::min(y1, by + bh)};
  }
};

// Global z-index stacking, shared by both renderers and by hit-testing.
struct AbsoluteEntry {
  const View *view;
  int order;     // document/discovery order, for stable z-index ties
  ClipRect clip; // intersection of every scrollable ancestor's viewport
};

// Returns whether (px, py) lies within v's already-computed border-box.
inline bool containsPoint(const View &v, float px, float py) {
  return px >= v.computed.x && px < v.computed.x + v.computed.w &&
         py >= v.computed.y && py < v.computed.y + v.computed.h;
}

// Walks the whole tree (not just direct children) collecting every
// Position::Absolute node, tagged with its pre-order discovery index.
// Recurses into every node regardless of its own position, so nested
// absolutes (an absolute inside another absolute's subtree) still get
// their own top-level slot in the global list. Each entry also carries
// the clip of its scrollable ancestors, so absolutes scrolled out of
// view are neither painted nor hit-tested.
void collectAbsolutes(const View &v, std::vector<AbsoluteEntry> &out,
                      ClipRect clip = ClipRect{});

// Sorts absolute entries by zIndex ascending, document order breaking ties.
void sortAbsolutes(std::vector<AbsoluteEntry> &absolutes);

// The id of the mouse; PointerEvent::pointerId defaults to it.
inline constexpr uint32_t kMousePointerId = 1;

class Router {
public:
  // ---- Wiring (set by the owner) -----------------------------------------
  View *root = nullptr; // null until a tree exists
  // Polls dynamic sources and relayouts (LiteUIImpl::pollAndRelayout).
  // Returns whether anything changed. Called after dispatch, never between
  // two handlers of one event.
  std::function<bool()> poll;
  // Moves keyboard focus (LiteUIImpl::setFocus); called on a left press.
  std::function<void(View *)> focus;

  static constexpr uint64_t kDoubleClickMs = 500;
  static constexpr float kDoubleClickSlop = 4.0f;

  Router() {
    pointers_.push_back(
        std::make_unique<PointerState>(kMousePointerId, PointerType::Mouse));
  }

  // ---- Introspection (tests, and the platform layer) ---------------------
  // Mouse unless a pointer id is given.
  uint8_t buttonsHeld(uint32_t id = kMousePointerId) const {
    const PointerState *s = find(id);
    return s ? s->held : 0;
  }
  View *capturedView(uint32_t id = kMousePointerId) const {
    const PointerState *s = find(id);
    return s ? s->captured : nullptr;
  }
  View *pressedView(MouseButton b, uint32_t id = kMousePointerId) const {
    const PointerState *s = find(id);
    return (s && b != MouseButton::None) ? s->pressed[idx(b)] : nullptr;
  }
  // Pointers the router currently tracks: the mouse, plus every finger down
  // and every pen that is in range.
  size_t pointerCount() const { return pointers_.size(); }
  bool knows(uint32_t id) const { return find(id) != nullptr; }

  // Drops every raw View* this router holds WITHOUT calling anything. Use
  // whenever views may already be destroyed (tree rebuilt, setRoot). No
  // onPointerCancel is delivered. A dispatch in progress notices
  // (see generation_) and stops bubbling. Pointers stay known (their buttons
  // are still physically held); the releases that follow are no-ops.
  void invalidate();

  // A press-in-scrollable-content has turned into a pan: the eventual
  // release must not count as a click. The pointer's capture stays armed, so
  // a view that is dragging keeps receiving moves while the content pans.
  void dropClick(MouseButton b, uint32_t id = kMousePointerId) {
    if (PointerState *s = find(id); s && b != MouseButton::None)
      s->pressed[idx(b)] = nullptr;
  }

  // ---- Events ------------------------------------------------------------
  // e.windowX/windowY, e.button (down/up), e.mods, e.type, e.pointerId and
  // e.isPrimary must be filled by the caller; e.timeMs may be 0 (stamped with
  // the steady clock). A pen/touch contact is MouseButton::Left (see the
  // "Pointer events" comment).

  void down(PointerEvent e);

  // Returns whether anything changed (caller should repaint).
  bool move(PointerEvent e);

  // Returns whether anything changed (caller should repaint).
  bool up(PointerEvent e);

  // MOUSE: the press of `b` can no longer complete (capture lost, an OS move
  // loop swallowed the release, the release landed in window chrome).
  // Delivers onPointerCancel to the capture target when the last button goes
  // away.
  void cancel(MouseButton b);

  void cancelAll() {
    for (int i = 0; i < 3; ++i)
      cancel(static_cast<MouseButton>(i));
    cancelCapture(mouse());
  }

  // ANY pointer: the system took it away (a compositor gesture, a lost
  // capture, a tool leaving the tablet mid-stroke). onPointerCancel to its
  // capture target, and a touch ceases to exist. For the mouse this is
  // cancelAll().
  void cancelPointer(uint32_t id);

  // A pen left the tablet's range (or any non-mouse pointer stopped
  // existing without a press in flight): drop its state. Nothing is
  // delivered; a press still in flight should be cancelPointer()'d instead.
  void forget(uint32_t id) {
    PointerState *s = find(id);
    if (s && id != kMousePointerId && s->held == 0)
      erase(id);
  }

  // Runs the wheel handlers. Returns whether any handler ran (caller should
  // repaint). If !e.propagationStopped() afterwards, the caller applies the
  // built-in overflow scrolling.
  bool wheel(WheelEvent &e);

  // The cursor to show with the MOUSE at window (x, y): the nearest
  // non-Inherit Style::cursor walking from the deepest view under the pointer
  // up through its ancestors (every view counts, whether or not it has a
  // handler), else Cursor::Default. While a view holds the mouse's capture —
  // a press with an onPointerDown — the walk starts from the capture target
  // instead, wherever the pointer is. Dynamic
  // cursors are read from the cache the owner's poll keeps fresh
  // (computed.resolvedCursor).
  Cursor cursorAt(float x, float y);

  // Refreshes every view's hover flag from the pointer position (clip-aware,
  // so a view scrolled out of view is never hovered) and fires
  // onPointerEnter/Leave. Returns whether any flag flipped. *needPoll is set
  // when a handler may have changed app state, so the caller should
  // pollAndRelayout(). Call it for the mouse and for a hovering pen; a finger
  // has no hover.
  bool hover(PointerEvent e, bool *needPoll);

  // The deepest enabled view under window (x, y) that has an onDrop handler,
  // or null. Dropping is not a pointer press, so this never touches pointer
  // state.
  View *dropTargetAt(float x, float y);
  // Bumped by invalidate(): a raw View* saved before a bump may be dangling.
  uint64_t generation() const { return generation_; }

private:
  struct ClickRecord {
    View *target = nullptr;
    MouseButton button = MouseButton::None;
    float x = 0, y = 0;
    uint64_t timeMs = 0;
    uint8_t count = 0;
  };

  // Everything that is per pointer: which buttons it holds, what each press
  // landed on, its capture, and its click history. The mouse's lives for the
  // router's lifetime; a finger's from down to up; a pen's while in range.
  struct PointerState {
    PointerState(uint32_t i, PointerType t) : id(i), type(t) {}
    uint32_t id;
    PointerType type;
    uint8_t held = 0;     // buttons physically held (buttonBit)
    uint8_t downMask = 0; // buttons whose press this router handled
    View *pressed[3] = {nullptr, nullptr, nullptr}; // click pairing, per button
    View *captured = nullptr;                       // pointer-capture target
    std::vector<View *> captureChain; // captured first, then tree ancestors
    float lastX = 0, lastY = 0;
    KeyModifiers lastMods;
  };

  static int idx(MouseButton b) { return static_cast<int>(b); }

  PointerState &mouse() { return *pointers_.front(); }
  const PointerState *find(uint32_t id) const;
  PointerState *find(uint32_t id) {
    return const_cast<PointerState *>(std::as_const(*this).find(id));
  }
  PointerState &stateFor(const PointerEvent &e);
  void erase(uint32_t id) {
    if (id == kMousePointerId)
      return;
    std::erase_if(pointers_, [id](const auto &p) { return p->id == id; });
  }

  static uint64_t nowMs();

  static void prepare(PointerState &st, PointerEvent &e);
  // A mouse has no pressure sensor: 0.5 while any button is held, else 0.
  // (Pen and touch backends report their own.)
  static void fixPressure(PointerEvent &e) {
    if (e.type == PointerType::Mouse)
      e.pressure = e.buttons ? 0.5f : 0.0f;
  }
  static void setLocal(PointerEvent &e, const View &v) {
    e.x = e.windowX - v.computed.x;
    e.y = e.windowY - v.computed.y;
  }
  static bool isDisabled(const View &v) {
    return resolveDynamic(v.disabled, v.computed.resolvedDisabled);
  }

  // ---- Which views care about a button
  // ---------------------------------------
  static bool hasClickFamily(const View &v, MouseButton b);
  // Whether v takes part in pressing `b`: it handles the down, or a click of
  // that button. Disabled views are transparent.
  static bool wantsPress(const View &v, MouseButton b) {
    if (isDisabled(v))
      return false;
    return (bool)v.onPointerDown || hasClickFamily(v, b);
  }

  // ---- Chains
  // ------------------------------------------------------------------ A
  // reusable vector for building a chain without allocating per event. Handlers
  // can re-enter (and two chains can be alive at once), so each user takes the
  // pooled vector for its lifetime and hands it back.
  struct Scratch {
    Router &r;
    std::vector<View *> v;
    explicit Scratch(Router &rr) : r(rr) { v.swap(r.pool_); }
    ~Scratch() {
      v.clear();
      r.pool_.swap(v);
    }
  };

  // Mirrors the paint order: the topmost Position::Absolute layer (highest
  // zIndex, latest in document order) that has a matching view under the
  // point wins; otherwise the in-flow tree. `out` receives the matching view
  // deepest under the point first, then its matching ancestors up to the
  // root. A layer with no match under the point falls through to the layers
  // below, so a view without a handler never blocks one beneath it.
  template <class Pred>
  void chainAt(float x, float y, Pred pred, std::vector<View *> &out) {
    out.clear();
    if (!root)
      return;
    absolutes_.clear();
    collectAbsolutes(*root, absolutes_);
    sortAbsolutes(absolutes_);
    for (auto it = absolutes_.rbegin(); it != absolutes_.rend(); ++it) {
      View &av = const_cast<View &>(*it->view);
      if (walk(av, x, y, it->clip, pred, out)) {
        // An absolute view bubbles to its parent in the tree (like the DOM).
        ancestors_.clear();
        ancestorsOf(av, ancestors_);
        for (View *a : ancestors_)
          if (pred(*a))
            out.push_back(a);
        return;
      }
    }
    walk(*root, x, y, ClipRect{}, pred, out);
  }

  // Clip-aware descent, same geometry rules as painting. Children are tried
  // last-to-first (later siblings paint on top); absolute children are
  // separate layers handled by chainAt. Pushes post-order, so deeper matches
  // come first. Returns whether anything matched.
  template <class Pred>
  static bool walk(View &v, float x, float y, ClipRect clip, Pred &pred,
                   std::vector<View *> &out) {
    if (resolveDynamic(v.style.visibility, v.computed.resolvedVisibility) ==
        Visibility::Hidden)
      return false;
    if (!clip.contains(x, y) || !containsPoint(v, x, y))
      return false;
    ClipRect childClip = (v.scrollsX() || v.scrollsY())
                             ? clip.intersect(v.computed.x, v.computed.y,
                                              v.computed.w, v.computed.h)
                             : clip;
    bool found = false;
    for (auto it = v.children.rbegin(); it != v.children.rend(); ++it) {
      if (it->style.position == Position::Absolute ||
          resolveDynamic(it->style.display, it->computed.resolvedDisplay) ==
              Display::None)
        continue;
      if (walk(*it, x, y, childClip, pred, out)) {
        found = true;
        break;
      }
    }
    if (pred(v)) {
      out.push_back(&v);
      found = true;
    }
    return found;
  }

  // Appends target's ancestors (parent first, root last) to `out`.
  bool ancestorsOf(View &target, std::vector<View *> &out) {
    return root && pathTo(*root, &target, out);
  }
  static bool pathTo(View &v, const View *target, std::vector<View *> &out);

  // ---- Delivery
  // ------------------------------------------------------------------ Fires
  // `h` along `chain` (deepest first) until a handler stops the event. Returns
  // whether any handler ran. `filter` is for capture chains, which (unlike hit
  // chains) were not filtered for disabled views when built.
  bool bubble(const std::vector<View *> &chain, PointerEvent e,
              PointerHandler View::*h, uint64_t gen, bool filter);

  // Counts consecutive clicks on the same view by the same KIND of pointer
  // (DOM's `detail`). Kept per type rather than per pointer: each finger
  // contact is a new, short-lived pointer, so a double-tap is two different
  // pointers; mouse, pen and touch each keep their own history.
  uint8_t countClick(View *target, const PointerEvent &e);

  // Click-family dispatch: onClick (left) / onAuxClick (middle) /
  // onContextMenu (right), then onDoubleClick on the second left click.
  void dispatchClick(const std::vector<View *> &chain, PointerEvent e,
                     uint64_t gen);

  // Delivers onPointerCancel to the capture chain and drops the capture.
  void cancelCapture(PointerState &st);

  // ---- Hover
  // ---------------------------------------------------------------------
  static void fireBoundary(View &v, PointerHandler View::*h,
                           const PointerEvent &proto, bool *needPoll);

  // Updates v's (and its descendants') isHovered flag based on the pointer
  // position, mirroring walk()'s clip-aware descent so a node scrolled out of
  // view is never marked hovered. Returns whether any flag actually flipped,
  // so callers only repaint when hover state visibly changes.
  static bool updateHover(View &v, const PointerEvent &p, ClipRect clip,
                          bool *needPoll);

  // ---- State
  // -----------------------------------------------------------------------
  // Bumped by invalidate(); a dispatch that sees it change mid-flight stops
  // touching its (possibly dangling) chain.
  uint64_t generation_ = 0;
  ClickRecord lastClick_[3]; // indexed by PointerType
  // pointers_[0] is always the mouse. unique_ptr keeps a PointerState's
  // address stable while another pointer is added.
  std::vector<std::unique_ptr<PointerState>> pointers_;
  std::vector<View *> pool_, ancestors_;
  std::vector<AbsoluteEntry> absolutes_;
};

} // namespace liteui_pointer
