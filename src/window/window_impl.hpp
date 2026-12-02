#pragma once

// LiteUIImpl: the window and event loop behind the public LiteUI class. One
// class with the shared logic and both platform backends; its member functions
// are defined in window_core.cpp (shared), win32/ and wayland/. Private.

#include <liteui/liteui.hpp>

#include "canvas/canvas_impl.hpp"
#include "clipboard/clipboard_internal.hpp"
#include "core/drop.hpp"
#include "core/layout.hpp"
#include "core/pointer_router.hpp"
#include "core/wheel.hpp"
#include "image/codec_internal.hpp"
#include "svg/svg.hpp"
#include "svg/xml.hpp"
#include "text/text_backend.hpp"
#include "text/text_platform.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>
#if defined(_WIN32)
#include "platform/win32_common.hpp"
#include "platform/win32_drop_target.hpp"
#else
#include "platform/linux_common.hpp"
#include "platform/wayland/keymap.hpp"
#endif

class LiteUIImpl {

public:
  // Constructor: explicit prevents accidental implicit conversions from a bare

  explicit LiteUIImpl(const std::string &title = "Window", int width = -1,
                      int height = -1, bool hideTitlebar = true);
  // Destructor: tears down whatever platform resources were created.
  ~LiteUIImpl();
  // Copying is disabled — a LiteUI owns unique OS handles that can't be
  // safely duplicated.
  LiteUIImpl(const LiteUIImpl &) = delete;
  // Copy-assignment is disabled too.
  LiteUIImpl &operator=(const LiteUIImpl &) = delete;

  // Public entry point that blocks the calling thread and pumps the platform's
  // event loop.
  void run(); // blocks, runs the event loop

  // Sets (or replaces) the root of the layout tree, lays it out immediately,
  // and triggers a repaint. Ownership of the tree is copied/moved in.
  void setRoot(View view);

  void requestClose();

  void requestMinimize();

  // Toggles: maximizes if the window is normal, restores it if it's maximized.
  void requestMaximize();

  bool isMaximized() const;

  void requestMove();

  // Installs a handler invoked whenever the user asks to close the window
  // (the system close button, an app-drawn titlebar/menu-bar close button
  // via requestClose(), Alt+F4, or a window-manager "Close" action) —
  // instead of the window closing immediately. The handler is fully
  // responsible for deciding what happens next: call forceClose() right
  // away if there's nothing to lose, or show a confirmation UI first and
  // call forceClose() later once the user has responded. With no handler
  // installed, a close request closes the window immediately (the
  // previous, unconditional behavior).
  void setOnCloseRequest(std::function<void()> fn) {
    onCloseRequest_ = std::move(fn);
  }

  // Closes the window immediately and unconditionally, bypassing
  // onCloseRequest — call this from within the onCloseRequest handler
  // once it's safe to actually close.
  void forceClose();

  KeyModifiers modifiers() const;

  // Everything below is internal implementation detail.
private:
  // Requested window width in pixels, stored so pixel-drawing helpers can
  // bounds-check.
  int width_;
  // Requested window height in pixels, same purpose as width_.
  int height_;
  bool startMaximized_ = false;
  bool hideTitlebar_ = false;

  View root_;
  bool hasRoot_ = false;
  static inline LiteUIImpl *activeInstance_ = nullptr;

  std::function<void()> wakeHandler_; // see setWakeHandler
  std::function<void()> scaleChanged_; // see setScaleChangedHandler
  std::function<void()> onCloseRequest_;
  void handleCloseRequested();

  // Re-runs the layout algorithm over root_ against the current window size.
  void relayout();

  // Hit-testing geometry and the pointer router live in liteui_pointer (no
  // window needed, so the tests can drive them); these are the names the
  // renderers have always used.
  using ClipRect = liteui_pointer::ClipRect;
  using AbsoluteEntry = liteui_pointer::AbsoluteEntry;

  // Plain float rectangle for scrollbar geometry (track/thumb), kept
  // separate from Wayland's integer-pixel `Rect` below since scrollbar math
  // wants to stay in the same float space as View::Computed.
  struct PixRect {
    float x, y, w, h;
  };

  // Whether view v's vertical/horizontal scrollbar is currently showing —
  // thin wrappers around axisScrollbarVisible() using v's own already-
  // computed sizes, so callers don't have to repeat the h vs. contentH /
  // w vs. contentW pairing correctly every time.
  static bool wantVBar(const View &v) {
    return v.scrollsY() &&
           liteui_layout::axisScrollbarVisible(
               v.style.overflowY, v.computed.contentH, v.computed.h);
  }
  static bool wantHBar(const View &v) {
    return v.scrollsX() &&
           liteui_layout::axisScrollbarVisible(
               v.style.overflowX, v.computed.contentW, v.computed.w);
  }

  // Track rectangles run the full length of their edge, minus the corner
  // square where both bars would otherwise overlap (only relevant when
  // both axes scroll at once).
  static PixRect vTrackRect(const View &v) {
    float h = v.computed.h - (wantHBar(v) ? kScrollbarThickness : 0.0f);
    return {v.computed.x + v.computed.w - kScrollbarThickness, v.computed.y,
            kScrollbarThickness, std::max(0.0f, h)};
  }
  static PixRect hTrackRect(const View &v) {
    float w = v.computed.w - (wantVBar(v) ? kScrollbarThickness : 0.0f);
    return {v.computed.x, v.computed.y + v.computed.h - kScrollbarThickness,
            std::max(0.0f, w), kScrollbarThickness};
  }

  // Minimum thumb length so a very long scrollable area doesn't shrink the
  // thumb down to an unclickable sliver.
  static constexpr float kMinThumb = 20.0f;

  // Thumb length is proportional to viewport/content (how much of the
  // content is visible at once); thumb position is proportional to how far
  // through the scrollable range the current offset is.
  static PixRect vThumbRect(const View &v);
  static PixRect hThumbRect(const View &v);
  static bool pixRectContains(const PixRect &r, float px, float py) {
    return px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
  }

  // ---- Press/drag/wheel resolution against scrollbars & scrollable content
  // ---- What a press (or a wheel event, which reuses this to find its target)
  // landed on. VThumb/HThumb mean "start dragging that thumb"; VTrack/
  // HTrack mean "clicked empty track — jump the thumb to click position;
  // Content means "this is inside some scrollable view's content area
  // (not its scrollbar)" — used both to start a possible pan-to-scroll
  // drag and, for wheel events, as the view to scroll.
  enum class ScrollHit { None, VThumb, HThumb, VTrack, HTrack, Content };
  struct ScrollPress {
    ScrollHit kind = ScrollHit::None;
    View *view = nullptr;
    float trackFrac = 0; // 0..1 position along the track, for VTrack/HTrack
  };

  // Walks down from v looking for the deepest relevant scroll interaction
  // under (x, y). Each node's own scrollbars are checked before recursing
  // into its children, which is always correct because layout already
  // reserves the scrollbar's gutter out of the children's placement area —
  // a child box can never overlap its parent's own scrollbar. Known
  // limitation shared with hitTestFlow below: Position::Absolute
  // descendants aren't threaded through this clip-aware walk at all (they
  // bypass the normal recursion entirely, same as elsewhere in this file),
  // so an absolute view inside a scrolled-out region can still be found —
  // acceptable for v1, matching this file's existing absolute-positioning
  // trade-offs.
  static ScrollPress resolveScrollTarget(View &v, float x, float y,
                                         ClipRect clip);
  // How a click-and-drag inside scrollable content is currently being
  // interpreted. Mirrors pressedView_'s press/release pairing, but for
  // scroll interactions instead of onClick.
  enum class DragMode { None, VThumb, HThumb, ContentPan };
  struct ScrollDrag {
    DragMode mode = DragMode::None;
    View *target = nullptr;
    float startPointerX = 0, startPointerY = 0;
    float startScrollX = 0, startScrollY = 0;
    // ContentPan only: whether the pointer has moved past the click/drag
    // threshold yet. Until it does, this might still turn out to be an
    // ordinary click (see beginScrollPress/updateScrollDrag/endScrollPress).
    bool moved = false;
  } scrollDrag_;
  // Which pointer (PointerEvent::pointerId) armed scrollDrag_: only it may
  // advance or end the drag, so a finger panning a list isn't moved by mouse
  // motion and vice versa. Meaningful only while scrollDrag_.mode != None.
  uint32_t scrollOwner_ = liteui_pointer::kMousePointerId;

  // Pixels of pointer movement before a press-in-content is treated as a
  // pan-to-scroll drag rather than a click.
  static constexpr float kDragThreshold = 4.0f;

  // Call on every left-button press, before the existing beginPress(). If
  // this returns true, it fully owns the press (a scrollbar grab, or a
  // track-click jump) and the caller must NOT also call beginPress() —
  // there's nothing left to click. If it returns false, the caller should
  // fall through to its normal beginPress(x, y) — resolveScrollTarget()
  // found either nothing scrollable, or plain scrollable *content*, in
  // which case a ContentPan drag is armed here but the ordinary click path
  // still runs too, since a small movement should behave as a click, not a
  // pan (see updateScrollDrag/endScrollPress).
  bool beginScrollPress(float x, float y,
                        uint32_t pointerId = liteui_pointer::kMousePointerId);

  // Call on every pointer-motion event while a button is held. Advances an
  // in-progress scrollbar drag or content pan; a no-op if scrollDrag_ isn't
  // active. Returns true if it changed anything (caller should repaint).
  bool updateScrollDrag(float x, float y,
                        uint32_t pointerId = liteui_pointer::kMousePointerId);

  // Call on every left-button release. Resolves a ContentPan that never
  // crossed the drag threshold back into an ordinary click via the
  // existing endPress(); anything that already became a real drag (a
  // scrollbar grab, or a pan that moved) just ends quietly. Always clears
  // scrollDrag_ so a stale target can't leak into some unrelated later
  // press.
  //
  // `e` is the release as a PointerEvent for a pen or finger (null = the
  // mouse). Only the pointer that armed scrollDrag_ may end it: a release by
  // any other pointer is an ordinary release and leaves the drag alone.
  bool endScrollPress(float x, float y, const PointerEvent *e = nullptr);

  // Call on every wheel/scroll event; deltaX/deltaY are in pixels (already
  // sign-adjusted so positive means "scroll right"/"scroll down" — each
  // platform's wheel callback is responsible for that conversion). Finds
  // the deepest scrollable view under the cursor via the same walk used
  // for press resolution — scrollbar vs. content doesn't matter for wheel
  // input, both count as "the pointer is over this scrollable view".
  // Returns true if it changed anything (caller should repaint).
  //
  // If the resolved view has style.wheelScrollEnabled == false, this is a
  // no-op — the wheel no longer moves that view's scroll position at all,
  // even though it's still scrollable via its scrollbar. This function is
  // entirely separate from dispatchWheel()'s onWheel handlers: a caller that
  // wants "wheel does something custom instead of scrolling" (e.g. zoom)
  // can either call stopPropagation() in its onWheel, or turn this off and
  // rely on onWheel, which fires regardless of wheelScrollEnabled.
  bool applyWheelScroll(float x, float y, float deltaX, float deltaY);

  void collectAbsolutes(const View &v, std::vector<AbsoluteEntry> &out) {
    liteui_pointer::collectAbsolutes(v, out);
  }
  static void sortAbsolutes(std::vector<AbsoluteEntry> &absolutes) {
    liteui_pointer::sortAbsolutes(absolutes);
  }

  static bool containsPoint(const View &v, float px, float py) {
    return liteui_pointer::containsPoint(v, px, py);
  }

  // Polls every dynamic source in the subtree rooted at v, writing
  // changes back in place and marking the affected node dirty. Called
  // after a click is dispatched, since the handler may have mutated the
  // plain variables these sources read from. Returns whether anything
  // changed, so the caller knows whether to relayout/repaint.
  bool checkForUpdates(View &v);

  // Rebuilds v.children to match `keys`, reusing any existing child whose
  // `key` matches. Survivors are std::move'd, so their computed cache
  // carries over; only genuinely new keys are built, and only dropped
  // children are freed. Returns whether anything actually changed.
  //
  // Moved-from entries in `old` keep dangling copies of the survivor's
  // handles (GL textures, IDWriteTextLayout, cairo surfaces), which is
  // harmless precisely because View frees nothing in a destructor (see
  // View::freeTextResources) — we only free the entries we did NOT move
  // out of.
  //
  // Matching is O(new * old). Fine for the list sizes a scroll container
  // realistically holds; swap in a key->index map if that stops being true.
  static bool reconcileChildren(View &v, const std::vector<std::string> &keys);

  // Every raw View* we hold points into a children vector that a reconcile
  // may have just reallocated — or at a row that no longer exists. Drop
  // them all rather than risk resolving a dangling one on the next
  // release/motion/key event. focusedView_ is nulled directly rather than
  // via setFocus(nullptr): the old target may already be freed, so firing
  // its onBlur would be a use-after-free. The pointer router is dropped
  // silently for the same reason: no onPointerCancel here.
  void invalidateViewPointers();

  // The one place that polls dynamic sources and applies the result.
  bool pollAndRelayout();

  // Set by checkForUpdates when a callback-valued Style::cursor changed.
  bool cursorDirty_ = false;

  // All pointer state (press/capture/click pairing) and event
  // routing. The platform backends below only translate native mouse
  // messages into calls on this; see liteui_pointer::Router.
  liteui_pointer::Router ptrRouter_;


  // Set by checkForUpdates whenever reconcileChildren actually rebuilt a
  // child list; consumed (and cleared) by pollAndRelayout above.
  bool structureChanged_ = false;

  static int btnIdx(MouseButton b) { return static_cast<int>(b); }

  // The one view currently receiving keyboard events, or nullptr if
  // nothing has focus. Unlike pressedView_[3] (per-button, click-only)
  // there's exactly one keyboard focus at a time, independent of mouse
  // button state.
  View *focusedView_ = nullptr;
  View *pendingFocusRequest_ = nullptr;

  Color windowBg_{255, 255, 255, 255};
  Color scrollTrack_{0xE0, 0xE0, 0xE0, 255};
  Color scrollThumb_{0x90, 0x90, 0x90, 255};

  // Modifier state, kept current by whichever platform backend is
  // handling raw key events (Win32's GetKeyState polling on each message,
  // or Wayland's xkb_state on every "modifiers" event).
  KeyModifiers modState_;

  void setFocus(View *v);

  // App-global shortcut: fires regardless of what has focus (or whether
  // anything does), checked before the focused view's own onKeyDown. Use
  // this for things like Ctrl+S that should work even while a button (not
  // a text field) has focus.
  struct Shortcut {
    KeyModifiers mods;
    Key key;
    std::function<void()> fn;
  };
  std::vector<Shortcut> shortcuts_;

public:
  // Runs fn every `ms` milliseconds until removeInterval() is called with
  // the returned handle. Each tick automatically triggers the same
  // checkForUpdates+relayout+repaint cycle as a click/key dispatch, so fn
  // can freely flip plain bools/state and have it show up on screen.
  int addInterval(int ms, std::function<void()> fn);
  void removeInterval(int handle);
  void setWindowBackground(Color c) {
    windowBg_ = c;
    requestRepaint();
  }
  // Sets the window-wide default scrollbar colors. A view with
  // Style::scrollTrackColor/scrollThumbColor set overrides these defaults
  // for itself only (see paintScrollbars/renderScrollbars) — there is no
  // separate "global" color to opt back into once a view overrides one.
  void setScrollbarColors(Color track, Color thumb) {
    scrollTrack_ = track;
    scrollThumb_ = thumb;
    requestRepaint();
  }
  void addShortcut(KeyModifiers mods, Key key, std::function<void()> fn) {
    shortcuts_.push_back({mods, key, std::move(fn)});
  }
  void requestRepaint();
  static LiteUIImpl *current() { return activeInstance_; }

  // Wakes the event loop from ANY thread — the one LiteUI call that is safe
  // off the UI thread. The loop normally sleeps until the OS hands it an
  // event, so a background thread that has finished something (a render, a
  // decode, a download) has no other way to make the UI notice. wake() makes
  // the UI thread run the wake handler (if set) and then poll + repaint,
  // exactly as after a click or an interval tick.
  //
  // Wakes coalesce: several wake() calls before the UI thread gets to them
  // produce ONE callback, so a chatty worker cannot flood the loop. A wake
  // is never lost: one issued while the UI thread is busy (or not yet in its
  // loop) is delivered as soon as it next waits.
  //
  // Lifetime: the caller must stop every thread that can still call wake()
  // (join them) before this LiteUI is destroyed.
  void wake();
  // Installs the handler wake() triggers; runs on the UI thread, once per
  // coalesced wake, before the repaint. Optional — with none installed a wake
  // still polls the Dynamic<> sources and repaints, which is all a worker
  // needs when the UI reads its results from a CanvasDamage. Set it from
  // the UI thread before the first wake().
  void setWakeHandler(std::function<void()> fn) {
    wakeHandler_ = std::move(fn);
  }
  float contentScale() const { return scale_; }
  void setScaleChangedHandler(std::function<void()> fn) {
    scaleChanged_ = std::move(fn);
  }

  // ---- File / text drop (see DropEvent) ----
  void setFileDropHandler(std::function<void(DropEvent &)> fn) {
    dropDisp_.windowHandler = std::move(fn);
  }
  // The bridge a platform backend calls into (logical coordinates).
  liteui_drop::Hooks makeDropHooks() {
    dropDisp_.modifiers = [this] { return modifiers(); };
    dropDisp_.afterHandlers = [this] { finishDropDispatch(); };
    return dropDisp_.hooks();
  }

private:
  // A handler may have changed app state a Dynamic<> reads: apply it, repaint.
  void finishDropDispatch();

#if defined(_WIN32)
  // Registers the window as a drop target. OLE gives enter/over/leave and the
  // right drop effect; it needs OleInitialize (a single-threaded apartment)
  // on this thread. If that is impossible — the host already initialised COM
  // as a multithreaded apartment here — fall back to WM_DROPFILES.
  void setupFileDrop();
  // Idempotent; runs on WM_DESTROY and again from the destructor.
  void teardownFileDrop();
  liteui_drop::OleDropTarget *oleDrop_ = nullptr;
  bool oleInited_ = false;
  bool legacyDrop_ = false;
#endif

  liteui_drop::Dispatcher dropDisp_{ptrRouter_};


  // Called by both platform backends on every key press. Checks
  // shortcuts_ first (global, focus-independent), then falls through to
  // focusedView_->onKeyDown if nothing claimed it. Polls dynamic sources
  // afterward, same idiom as dispatchClick/dispatchScroll, since a
  // handler may have mutated app state a Dynamic<> field reads from.
  bool dispatchKeyDown(KeyEvent e);

  bool dispatchKeyUp(KeyEvent e);

  bool dispatchTextInput(uint32_t codepoint);

  // A PointerEvent for the router from a window-space position. Timestamp is
  // stamped by the router; modifiers come from the backend's key state.
  PointerEvent makePointerEvent(float x, float y,
                                MouseButton btn = MouseButton::None) const;

  // Button `btn` went down at (x, y). Focus, onPointerDown (bubbling),
  // capture, and click pairing — all in the router.
  void beginPress(float x, float y, MouseButton btn = MouseButton::Left) {
    ptrRouter_.down(makePointerEvent(x, y, btn));
    refreshCursor(); // a press may start a capture, which pins the cursor
  }

  // Call on every pointer-motion event: onPointerMove (to the capture target
  // while a button is held, else to the view under the pointer). Cheap when
  // nothing cares.
  // Returns true if it changed anything (caller should repaint).
  bool dispatchPointerMove(float x, float y) {
    return ptrRouter_.move(makePointerEvent(x, y));
  }

  // Hover flags and onPointerEnter/Leave.
  // Returns whether any hover flag flipped; *needPoll is set if a handler may
  // have changed app state (caller then runs pollAndRelayout()).
  bool updateHoverAt(float x, float y, bool *needPoll) {
    return ptrRouter_.hover(makePointerEvent(x, y), needPoll);
  }

  // Button `btn` went up at (x, y): onPointerUp, then the click family if the
  // release landed on the press target. Returns whether anything changed.
  bool endPress(float x, float y, MouseButton btn = MouseButton::Left) {
    bool changed = ptrRouter_.up(makePointerEvent(x, y, btn));
    refreshCursor();
    return changed;
  }

  // The press of `btn` can't complete (capture lost, OS move loop, release
  // in the titlebar): delivers onPointerCancel.
  void cancelPress(MouseButton btn) {
    ptrRouter_.cancel(btn);
    refreshCursor();
  }
  void cancelAllPresses() {
    ptrRouter_.cancelAll();
    refreshCursor();
  }

  // ---- Pen and touch ----------------------------------------------------------
  // Backends deliver pen/finger input as *frames*: the full state of one
  // pointer at one instant, plus every position it reported since the last
  // frame. feedPointer() turns that into router events, so the backends only
  // translate native data and never reimplement press/release bookkeeping.

  // Id ranges: the mouse is 1; fingers and pens are numbered by the backend
  // from these bases so they can never collide.
  static constexpr uint32_t kTouchIdBase = 0x1000;
  static constexpr uint32_t kPenIdBase = 0x2000;

  struct PointerFrame {
    uint32_t id = 0;
    PointerType type = PointerType::Touch;
    bool primary = true;
    float x = 0, y = 0;     // window coordinates of the latest position
    uint8_t buttons = 0;    // buttonBit mask that should be held NOW
                            // (tip/finger contact = Left, barrel = Right,
                            // second barrel = Middle)
    float pressure = 0, tiltX = 0, tiltY = 0, twist = 0;
    bool eraser = false;
    uint64_t timeMs = 0;
    // Every position since the previous frame, oldest first, ending with
    // (x, y). Empty = no motion in this frame (a pure button change).
    std::span<const PointerSample> samples;
  };

  // Buttons feedPointer believes each non-mouse pointer holds. Separate from
  // the router's own record because a press that scrolled instead of
  // clicking (a scrollbar grab) is never handed to the router.
  std::unordered_map<uint32_t, uint8_t> fedButtons_;

  // Applies one frame: a move (coalesced samples, hover for a pen, scroll
  // pans), then any button releases, then any presses. Returns true if
  // anything changed (caller should repaint).
  bool feedPointer(const PointerFrame &f);

  // The system took pointer `id` away (compositor gesture, lost capture):
  // onPointerCancel, and the pointer is forgotten.
  bool cancelPointerInput(uint32_t id);

  // A pen left the tablet's range: cancels a press still in flight, drops its
  // state, and un-hovers (the mouse's hover, if it's in the window, is
  // restored by refreshMouseHover()).
  bool penLeftRange(uint32_t id);

  // A backend's 32-bit millisecond event time (it wraps every ~49 days) as
  // the 64-bit monotonic milliseconds PointerEvent::timeMs uses. Assumes the
  // backend's clock is the same one the steady clock reads (true for
  // compositors and for Windows' tick count modulo 2^32); if it isn't, times
  // are still monotonic and correctly spaced, just on an arbitrary epoch.
  static uint64_t widenMs32(uint32_t t);

  // Wheel / trackpad scroll at (x, y); dx/dy in pixels (+dy = scroll down,
  // +dx = right — each backend converts to that). Runs onWheel (bubbling),
  // then, unless a handler called stopPropagation(), the built-in overflow
  // scrolling. Returns true if anything changed (caller should repaint).
  bool dispatchWheel(float x, float y, float dx, float dy,
                     bool precise = false);

// Windows-only member/method block.
#if defined(_WIN32)
  // Native window handle; null until CreateWindowExW succeeds.
  HWND hwnd_ = nullptr;
  bool moveRequested_ = false;
  // Width in logical pixels of the resize handles on a frameless window.
  static constexpr int kResizeBorder = 6;
  std::unordered_map<UINT_PTR, std::function<void()>> timers_;

  // ---- DPI scaling -----------------------------------------------------
  // Device pixels per logical unit: 1.0 at 96 dpi, 1.5 at 144, 2.0 at 192.
  // The library lays out, hit-tests and reports events in LOGICAL units
  // (what width_/height_ hold). Everything physical -- the swap chain, the
  // back-buffer bitmap, Canvas textures -- is that times scale_. Direct2D
  // does the multiplication: both device contexts run at 96 * scale_ dpi,
  // so painting code keeps drawing in logical units and lands on a
  // physical-resolution target. Mouse/wheel/pen coordinates arrive in
  // device pixels and are divided by scale_ on the way in.
  float scale_ = 1.0f;
  float dpi() const { return 96.0f * scale_; }
  // Rounds a logical coordinate to the nearest whole device pixel.
  float snapPx(float v) const { return std::round(v * scale_) / scale_; }
  float toLogical(float px) const { return px / scale_; }
  int toPhysical(float logical) const {
    return static_cast<int>(std::lround(logical * scale_));
  }
  float mouseX(LPARAM lp) const {
    return toLogical(static_cast<float>(static_cast<short>(LOWORD(lp))));
  }
  float mouseY(LPARAM lp) const {
    return toLogical(static_cast<float>(static_cast<short>(HIWORD(lp))));
  }

  // user32 DPI entry points are looked up at run time so the header still
  // builds against older SDKs / MinGW defaults (WINVER < Win10 1607/1703).
  static UINT dpiForWindow(HWND h);

  // Opts the process into per-monitor-v2 awareness so Windows stops
  // bitmap-stretching the window. Must run before the first window exists.
  // A manifest or an earlier call that already fixed the awareness makes
  // this fail harmlessly. Define LITEUI_NO_DPI_AWARENESS to manage it
  // yourself (manifest, or SetProcessDpiAwarenessContext in main()).
  static void enablePerMonitorDpiAwareness();

  // Re-derives everything physical after scale_ changed (WM_DPICHANGED).
  // Canvas textures are sized in device pixels, so they are dropped here and
  // rebuilt (and repainted) on demand by the next paint.
  void applyScale();

  void applyDpi();

  // wake(): a private window message posted from any thread. `wakePending_`
  // keeps at most one such message in the queue (see wake / WndProc).
  static constexpr UINT kWakeMsg = WM_APP + 1;
  std::atomic<bool> wakePending_{false};

  // Device-independent: created once in the constructor, lives for the
  // process (well, the LiteUI instance's) lifetime.
  ID2D1Factory1 *d2dFactory_ = nullptr;

  // ---- GPU device objects (Direct3D 11 + Direct2D 1.1) ----------------
  // Device-dependent. Everything the window and every Canvas node draw
  // with hangs off one Direct3D 11 device, so a canvas texture can be
  // drawn straight into the window without ever leaving the GPU:
  //
  //   d3dDevice_ -> d2dDevice_ -> renderTarget_ (window context)
  //                            \-> canvasDc_    (canvas-node context)
  //   d3dDevice_ + hwnd_ -> swapChain_ -> backBuffer_ (renderTarget_'s target)
  //
  // The window and the canvases use separate device contexts because a
  // canvas is rendered (from paintCanvas) while the window's context is
  // already inside BeginDraw()/EndDraw(), and a context can't switch
  // targets or start a second draw in the middle of one.
  ID3D11Device *d3dDevice_ = nullptr;
  IDXGISwapChain1 *swapChain_ = nullptr;
  ID2D1Device *d2dDevice_ = nullptr;
  // The window's context (kept under its old name: it is still "the render
  // target" every paint function draws through; a device context is an
  // ID2D1RenderTarget).
  ID2D1DeviceContext *renderTarget_ = nullptr;
  ID2D1Bitmap1 *backBuffer_ = nullptr;
  ID2D1DeviceContext *canvasDc_ = nullptr;
  D2DTextureCache d2dTextures_; // GPU copies of the app's Textures
  // Set when something reports the device is gone (D2DERR_RECREATE_TARGET,
  // DXGI_ERROR_DEVICE_REMOVED/RESET); WM_PAINT/WM_SIZE then tear every
  // device object down and the next paint rebuilds them.
  bool deviceLost_ = false;

  template <class T> static void releaseCom(T *&p) {
    if (p) {
      p->Release();
      p = nullptr;
    }
  }

  // Wraps the swap chain's current back buffer as renderTarget_'s target.
  HRESULT createBackBufferTarget();

  HRESULT createDeviceResources();

  // Drops every device-dependent object, including each Canvas node's GPU
  // texture (the tree is walked via freeTextResources; canvases rebuild and
  // repaint themselves on demand because their texture pointer is null).
  // Also the destructor's teardown path. Safe to call repeatedly.
  void releaseDeviceResources();

  // Lazily (re)creates the whole device stack against hwnd_'s current
  // client size. A no-op once it exists; WM_SIZE resizes the swap chain
  // instead of tearing anything down, so this only really runs at startup
  // and after a device loss.
  void ensureRenderTarget();

  // Swap-chain buffers can only be resized once nothing references them,
  // so drop the Direct2D wrapper first and re-wrap afterwards.
  void resizeBackBuffer(UINT w, UINT h);

  // Converts our own Color into the D2D1::ColorF Direct2D brushes want.
  static D2D1::ColorF toD2DColor(Color c) {
    return D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
  }

  // Draws a filled rectangle in one shot: create brush, fill, release.
  // Mirrors the old gdiFillRect's create-use-delete pattern 1:1.
  // Edges are snapped to whole device pixels (see snapPx), so fills stay
  // crisp at fractional scales and neighbours sharing an edge never leave a
  // seam.
  void d2dFillRect(ID2D1RenderTarget *rt, float x, float y, float w, float h,
                   Color c);

  // The Win32 window procedure: Windows calls this for every message sent to
  // hwnd.
  // Win32 resource for a Style::cursor value. Windows has no stock "grab"
  // cursors or zoom cursors: Grab/Grabbing use the hand / four-way arrow, and
  // ZoomIn/ZoomOut fall back to the crosshair.
  static LPCTSTR cursorResource(Cursor c);

  // The cursor to show with the pointer at client (x, y); null hides it.
  HCURSOR cursorHandleAt(float x, float y) {
    Cursor c = ptrRouter_.cursorAt(x, y);
    return c == Cursor::None ? nullptr : LoadCursor(nullptr, cursorResource(c));
  }

  // Applies the right cursor right now, without waiting for the next mouse
  // message — after a press/release/cancel changes capture, or a relayout
  // puts a different view under a stationary pointer. WM_SETCURSOR covers
  // ordinary motion.
  void refreshCursor();

  // ---- Pen and touch (WM_POINTER*, Windows 8+) ---------------------------------
  // Pen and finger input arrives as WM_POINTERDOWN/UPDATE/UP. We handle those
  // two pointer types ourselves and return 0, which also stops Windows from
  // promoting them to fake mouse messages; mouse and touchpad pointers are
  // passed to DefWindowProc, which promotes them to the WM_MOUSE* messages the
  // rest of this file already handles.

  // Hover of the mouse (so a pen leaving range doesn't leave a stale hover):
  // re-derive it from where the mouse is, or un-hover everything if it isn't
  // over the client area.
  bool refreshMouseHover(bool *needPoll);

  // Returns true if the message was a pen or finger and has been handled.
  bool handleWinPointer(UINT msg, WPARAM wp);

  // A pen left range (WM_POINTERLEAVE) or any pointer lost its capture
  // (WM_POINTERCAPTURECHANGED). Both ids are tried because the pointer type
  // can no longer be queried at this point.
  void winPointerGone(UINT msg, UINT32 wid);

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

  // Draws the layout tree (if any). Border-radius is handled natively by
  // D2D1_ROUNDED_RECT — no manual pixel math needed on this platform,
  // same as the old RoundRect approach, just anti-aliased for free.
  void paintRoot(ID2D1RenderTarget *rt);

  // Draws v's vertical/horizontal scrollbar (whichever are currently
  // showing) using flat fills — same classic fixed track+thumb styling as
  // before, unclipped by the content clip beyond whatever `clip` already
  // restricts (a scrollbar always sits fully within its own view's box,
  // which is itself already visible or this function wouldn't have been
  // reached).
  void paintScrollbars(ID2D1RenderTarget *rt, const View &v);

  // Rebuilds v.computed.textLayout if it's missing or was built for a
  // different final width — a resize/relayout can change how the text
  // wraps even with no string/style change. `v` is const here (called
  // from paintView), which is exactly why the cache fields are mutable.
  static void ensureTextLayout(const View &v);

  void paintText(ID2D1RenderTarget *rt, const View &v);

  // (Re)builds v.computed.canvasBitmap — a GPU render-target texture sized
  // to v's inner (padding-excluded) content box, living on the same
  // Direct3D 11 device as the window — whenever that size has changed
  // since it was last built, then v.onPaint is (re)invoked into it
  // whenever the size changed OR damage was reported through Canvas::damage
  // (canvasNeedsRedraw starts true, so this always happens at least once). A plain repaint with neither condition
  // true is a no-op: the previous frame's texture is simply reused.
  void ensureCanvasTarget(const View &v);

  // Draws v's canvas texture into the window's render target at v's final
  // on-screen position (inset by padding, same convention as paintText's
  // x/y). Both contexts share one Direct2D device, so this is a GPU-to-GPU
  // textured quad: no pixel is copied or uploaded.
  void paintCanvas(ID2D1RenderTarget *rt, const View &v);

  // `clip` is the accumulated visible region from scrollable ancestors.
  // Direct2D's clip stack is push/pop rather than GDI's set-and-restore,
  // but since this function is itself called recursively (one call frame
  // per View), pushing on entry and popping on exit naturally nests
  // correctly with the call tree — no need to save/restore a previous
  // clip handle the way SelectClipRgn did.
  void paintView(ID2D1RenderTarget *rt, const View &v, ClipRect clip);

#else // Linux / Wayland

  wl_display *display_ =
      nullptr; // Connection handle to the Wayland compositor; null until
               // wl_display_connect succeeds.
  wl_compositor *compositor_ =
      nullptr; // The compositor global, used to create surfaces.
  xdg_wm_base *wm_base_ = nullptr;  // The xdg-shell global, used to turn a raw
                                    // surface into a desktop window.
  wl_surface *surface_ = nullptr;   // The raw drawable surface for this window.
  xdg_surface *xdg_surf_ = nullptr; // The xdg_surface wrapping surface_, needed
                                    // for configure/ack handshakes.
  xdg_toplevel *toplevel_ =
      nullptr; // The xdg_toplevel representing this as a top-level
               // (movable/resizable/closable) window.
  wl_shm *shm_ =
      nullptr; // The shared-memory global used to allocate pixel buffers.

  wl_seat *seat_ = nullptr; // The seat global, representing one user's set of
                            // input devices (keyboard/mouse/etc.).
  wl_keyboard *keyboard_ = nullptr;
  xkb_context *xkbContext_ = nullptr;
  xkb_keymap *xkbKeymap_ = nullptr;
  xkb_state *xkbState_ = nullptr;

  struct IntervalTimer {
    int fd;
    std::function<void()> fn;
  };
  std::vector<IntervalTimer> intervalTimers_;

  // wake(): an eventfd folded into run()'s poll() set. write() from any
  // thread makes it readable (writes add to a counter, so they coalesce);
  // the loop drains it with one read(). Created with the object, so the
  // descriptor is valid before any other thread can possibly call wake().
  int wakeFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  int nextIntervalHandle_ = 1;
  std::unordered_map<int, int>
      intervalHandleToFd_; // handle -> fd, for removeInterval

  // Key-repeat: Wayland does NOT auto-repeat key events for you (unlike
  // Win32). The compositor's repeat_info event gives the rate and delay,
  // and the client drives its own timer. Here that is a POSIX timerfd,
  // armed on key press (armRepeatTimer) and polled in run() alongside
  // the Wayland display fd; each expiry calls fireRepeatIfDue(), which
  // re-dispatches the held key.
  int repeatTimerFd_ = -1;
  uint32_t repeatKeycode_ = 0;
  int32_t repeatRateHz_ = 0; // 0 = repeat disabled by compositor
  int32_t repeatDelayMs_ = 0;

  // Wheel / touchpad scroll events accumulated between wl_pointer.frame
  // events. One physical scroll can arrive as several events (vertical
  // axis, horizontal axis, axis_source, axis_value120, ...); the compositor
  // closes the group with frame(), and we dispatch ONE WheelEvent for it.
  // The normalization itself lives in liteui_wheel (window-free, unit
  // tested); this is only the per-frame accumulation state.
  liteui_wheel::Axis axis_[2]; // [0] = vertical, [1] = horizontal
  liteui_wheel::Source axisSource_ = liteui_wheel::Source::Unknown;
  bool axisPending_ = false;

  wl_pointer *pointer_ =
      nullptr; // The pointer (mouse) device obtained from
               // the seat, once it announces pointer capability.
  wl_cursor_theme *cursorTheme_ =
      nullptr; // Loaded cursor theme (arrow, resize handles, etc.), used to
               // look up the pixel images for wl_pointer_set_cursor.
  wl_surface *cursorSurface_ =
      nullptr; // Dedicated surface that holds whichever cursor image is
               // currently active; the compositor renders this at the
               // pointer position once we call wl_pointer_set_cursor.
  uint32_t pointerEnterSerial_ =
      0; // Serial from the most recent pointer-enter event;
         // wl_pointer_set_cursor requires one and it's not resent on motion, so
         // we cache it.
  uint32_t lastPressSerial_ = 0;
  std::string currentCursorName_; // Name of the cursor image currently shown,
                                  // so we don't reissue set_cursor every
                                  // single motion event for no reason.

  zxdg_decoration_manager_v1 *decoration_manager_ =
      nullptr; // Global for negotiating who draws window decorations (server vs
               // client).

  zxdg_toplevel_decoration_v1 *toplevel_decoration_ =
      nullptr; // Per-window decoration-mode object obtained from
               // decoration_manager_.

  // Raw Linux input-event code for the left mouse button (from
  // linux/input-event-codes.h).
  static constexpr uint32_t BTN_LEFT_CODE = 0x110;  // linux/input-event-codes.h
  static constexpr uint32_t BTN_RIGHT_CODE = 0x111; // linux/input-event-codes.h
  static constexpr uint32_t BTN_MIDDLE_CODE =
      0x112; // linux/input-event-codes.h

  double pointer_x_ = 0,
         pointer_y_ = 0; // Last known pointer position within
                         // the surface, in surface-local coordinates.

  // Set by pointerMotion; cleared by flushPendingMotion. Motion events only
  // record the newest position — the real work (drag handlers, hover,
  // cursor, redraw) runs once per event-loop iteration instead of
  // once per event. See flushPendingMotion for why.
  bool motionPending_ = false;

  bool maximized_ =
      false; // Tracks whether the window currently believes
             // itself to be maximized (for toggling and icon state).

  // ---- HiDPI ------------------------------------------------------------
  // Device pixels per logical unit. Layout, hit-testing, pointer coordinates
  // and width_/height_ stay LOGICAL (Wayland surface-local units); only the
  // EGL buffer, the GL viewport/scissor, glyph and Canvas textures and the
  // cursor images are physical. Source of the scale, best first:
  //   1. wp_fractional_scale_v1.preferred_scale (needs wp_viewporter): the
  //      buffer is width_*scale_ pixels and wp_viewport maps it to width_.
  //   2. wl_surface.preferred_buffer_scale (compositor v6), else the largest
  //      wl_output.scale among the outputs the surface is on: integer scale
  //      via wl_surface_set_buffer_scale.
  // LITEUI_SCALE=<float> in the environment overrides this (testing, or
  // compositors without either protocol; fractional values need wp_viewporter).
  float scale_ = 1.0f;
  int bufferScale_ = 1;           // integer scale set on the surface (non-fractional path)
  bool fractionalActive_ = false; // buffer size is mapped through wp_viewport
  int cursorScale_ = 1;           // integer scale of the loaded cursor theme
  wp_viewporter *viewporter_ = nullptr;
  wp_viewport *viewport_ = nullptr;
  wp_fractional_scale_manager_v1 *fracMgr_ = nullptr;
  wp_fractional_scale_v1 *fracScale_ = nullptr;
  uint32_t fracPreferred_ = 0;     // preferred_scale, in 120ths; 0 = none yet
  int surfacePreferredScale_ = 0;  // wl_surface.preferred_buffer_scale; 0 = none
  struct OutputInfo {
    wl_output *output;
    int scale;
    bool entered;
  };
  std::vector<OutputInfo> outputs_;

  int bufferW() const {
    return std::max(1, static_cast<int>(std::lround(width_ * scale_)));
  }
  int bufferH() const {
    return std::max(1, static_cast<int>(std::lround(height_ * scale_)));
  }
  // Device-pixel size of a texture covering `logical` units, and a position
  // snapped to a whole device pixel (so textures blit 1:1, not resampled).
  int deviceDim(int logical) const {
    return std::max(1, static_cast<int>(std::ceil(logical * scale_)));
  }
  float snapPx(float v) const { return std::round(v * scale_) / scale_; }
  // Device-pixel size of a Canvas covering a fractional logical size. At
  // scale 1 this is the historical truncation; above 1 it rounds up (with a
  // little slack for float error) so a canvas sized as N device pixels /
  // scale_ gets exactly N pixels back rather than N-1.
  int deviceDimF(float logical) const {
    if (scale_ == 1.0f)
      return std::max(1, static_cast<int>(logical));
    return std::max(1, static_cast<int>(std::ceil(logical * scale_ - 0.001f)));
  }

  OutputInfo * findOutput(wl_output *o);

  void chooseScale();

  void setScale(float s, bool frac);

  // Tells the compositor how our buffer relates to the surface, and resizes
  // the EGL buffer to match. Buffer-scale and viewport state is double
  // buffered: it takes effect with the next frame's swap.
  void applyScaleGeometry();

  // Glyph and Canvas textures are rasterized at the current scale, so a
  // scale change drops them; the next paint rebuilds them.
  void freeScaleDependentResources();

  // Cursor images come from an XCursor theme loaded at a pixel size; on a
  // HiDPI output load it at base size * ceil(scale) and tag the cursor
  // surfaces with that integer buffer scale.
  void reloadCursorTheme();

  static void fracPreferredScale(void *data, wp_fractional_scale_v1 *,
                                 uint32_t scale120) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->fracPreferred_ = scale120;
    self->chooseScale();
  }
  static constexpr wp_fractional_scale_v1_listener fracListener = {
      fracPreferredScale};

  static void surfaceEnter(void *data, wl_surface *, wl_output *o);
  static void surfaceLeave(void *data, wl_surface *, wl_output *o);
#ifdef WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION
  static void surfacePreferredBufferScale(void *data, wl_surface *,
                                          int32_t factor) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->surfacePreferredScale_ = factor;
    self->chooseScale();
  }
  static void surfacePreferredBufferTransform(void *, wl_surface *, uint32_t) {}
#endif
  static constexpr wl_surface_listener surfaceListener = {
      surfaceEnter, surfaceLeave
#ifdef WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION
      ,
      surfacePreferredBufferScale, surfacePreferredBufferTransform
#endif
  };

  static void outputGeometry(void *, wl_output *, int32_t, int32_t, int32_t,
                             int32_t, int32_t, const char *, const char *,
                             int32_t) {}
  static void outputMode(void *, wl_output *, uint32_t, int32_t, int32_t,
                         int32_t) {}
  static void outputDone(void *data, wl_output *) {
    static_cast<LiteUIImpl *>(data)->chooseScale();
  }
  static void outputScale(void *data, wl_output *o, int32_t factor) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (auto *i = self->findOutput(o))
      i->scale = std::max(1, factor);
  }
  static constexpr wl_output_listener outputListener = {
      outputGeometry, outputMode, outputDone, outputScale};

  // ---- EGL / GLES 3.0 ----
  // GPU-accelerated replacement for the old wl_shm double buffer. The
  // compositor owns presentation timing via eglSwapBuffers (backed by
  // wayland-egl's own internal buffer queue), so there's no manual
  // busy-tracking/retry logic to maintain anymore — swap is synchronous
  // from our point of view.
  wl_egl_window *eglWindow_ = nullptr;
  EGLDisplay eglDisplay_ = EGL_NO_DISPLAY;
  EGLContext eglContext_ = EGL_NO_CONTEXT;
  EGLSurface eglSurface_ = EGL_NO_SURFACE;
  bool eglReady_ = false; // true once initEgl() has completed
  EGLConfig eglConfig_ = nullptr; // kept so a lost context can be recreated
  bool recoveringContext_ = false;
  int contextLossStreak_ = 0; // consecutive lost swaps (recovery gives up at 3)

  GLuint rectProgram_ = 0, flatProgram_ = 0;
  GLuint texProgram_ = 0;
  liteui_canvas_gl::Renderer canvasGl_; // shared by every canvas node
  GLuint canvasProgram_ = 0; // samples RGBA directly, no alpha-tint (unlike
                             // texProgram_'s glyph-coverage tinting)
  GLuint quadVbo_ = 0; // static unit quad, reused by every rectProgram_ draw
  GLuint flatVbo_ = 0; // rewritten per-call for flatProgram_ (line quads)
  GLint rectAPos_ = -1, rectUPos_ = -1, rectUSize_ = -1, rectUScreen_ = -1,
        rectURadius_ = -1, rectUColor_ = -1;
  GLint flatAPos_ = -1, flatUScreen_ = -1, flatUColor_ = -1;

  GLint texAPos_ = -1, texUPos_ = -1, texUSize_ = -1, texUScreen_ = -1,
        texUTex_ = -1, texUColor_ = -1;
  GLint canvasAPos_ = -1, canvasUPos_ = -1, canvasUSize_ = -1,
        canvasUScreen_ = -1, canvasUTex_ = -1;

  bool configured_ =
      false; // Set true once the compositor has sent its first
             // configure event, meaning we're allowed to attach a buffer.
  int pendingWidth_ = 0;  // Size most recently suggested by
  int pendingHeight_ = 0; // toplevelConfigure; 0 means "no suggestion yet"
                          // (the compositor may send 0x0 to mean "you decide").
  bool running_ = true;   // Controls the event loop in run(); set false to
                          // request a clean exit.

  // ---- GLES 3.0 rendering ----
  // Two tiny shader programs cover everything this UI draws:
  //  - rectProgram_: an axis-aligned box with an optional rounded-corner
  //    radius, via a signed-distance test in the fragment shader. Used for
  //    all backgrounds/borders/scrollbars (radius 0 == a plain rect).
  //  - flatProgram_: an arbitrary pixel-space quad with a flat color. Used
  //    only for drawLine's thick-line quads (titlebar icons).
  static constexpr const char *kRectVS = R"(
    precision mediump float;
    attribute vec2 a_pos;      // unit quad, 0..1
    uniform vec2 u_rectPos;    // top-left, window pixels
    uniform vec2 u_rectSize;   // pixels
    uniform vec2 u_screen;     // window size, pixels
    varying vec2 v_local;      // pixel offset within the rect
    void main() {
      v_local = a_pos * u_rectSize;
      vec2 px = u_rectPos + a_pos * u_rectSize;
      gl_Position = vec4(px.x / u_screen.x * 2.0 - 1.0,
                         1.0 - px.y / u_screen.y * 2.0, 0.0, 1.0);
    }
  )";
  static constexpr const char *kRectFS = R"(
    precision mediump float;
    varying vec2 v_local;
    uniform vec2 u_rectSize;
    uniform float u_radius;
    uniform vec4 u_color;
    void main() {
      vec2 half_ = u_rectSize * 0.5;
      vec2 d = abs(v_local - half_) - (half_ - u_radius);
      float dist = length(max(d, 0.0)) - u_radius;
      float alpha = 1.0 - smoothstep(-1.0, 1.0, dist);
      gl_FragColor = vec4(u_color.rgb, u_color.a * alpha);
    }
  )";
  static constexpr const char *kFlatVS = R"(
    precision mediump float;
    attribute vec2 a_pos;   // window pixels, explicit per-vertex
    uniform vec2 u_screen;
    void main() {
      gl_Position = vec4(a_pos.x / u_screen.x * 2.0 - 1.0,
                         1.0 - a_pos.y / u_screen.y * 2.0, 0.0, 1.0);
    }
  )";
  static constexpr const char *kFlatFS = R"(
    precision mediump float;
    uniform vec4 u_color;
    void main() { gl_FragColor = u_color; }
  )";

  // Draws a cached glyph-coverage texture (see ensureTextTexture) tinted
  // by u_color. The texture stores coverage in its alpha channel only —
  // rasterized once in plain white so the same texture can be recolored
  // without re-rendering glyphs.
  static constexpr const char *kTexVS = R"(
    precision mediump float;
    attribute vec2 a_pos;   // unit quad, 0..1 — doubles as UV
    uniform vec2 u_pos;
    uniform vec2 u_size;
    uniform vec2 u_screen;
    varying vec2 v_uv;
    void main() {
      v_uv = a_pos;
      vec2 px = u_pos + a_pos * u_size;
      gl_Position = vec4(px.x / u_screen.x * 2.0 - 1.0,
                         1.0 - px.y / u_screen.y * 2.0, 0.0, 1.0);
    }
  )";
  static constexpr const char *kTexFS = R"(
    precision mediump float;
    varying vec2 v_uv;
    uniform sampler2D u_tex;
    uniform vec4 u_color;
    void main() {
      float a = texture2D(u_tex, v_uv).a;
      gl_FragColor = vec4(u_color.rgb, u_color.a * a);
    }
  )";

  // Draws a Canvas node's GPU backing texture (see ensureCanvasTargetGl).
  // Unlike kTexFS (which stores only glyph coverage in alpha and tints it
  // with a separate u_color), a canvas texture already carries real RGBA
  // color data, so this simply samples it as-is — reuses kTexVS unchanged.
  static constexpr const char *kCanvasRgbaFS = R"(
    precision mediump float;
    varying vec2 v_uv;
    uniform sampler2D u_tex;
    void main() {
      gl_FragColor = texture2D(u_tex, v_uv);
    }
  )";

  static GLuint compileShader(GLenum type, const char *src);
  static GLuint linkProgram(const char *vs, const char *fs);

  // xdg_wm_base ping handler: the compositor periodically checks we're alive.
  static void wmBasePing(void *, xdg_wm_base *base, uint32_t serial) {
    // Echo the serial straight back so the compositor knows we're responsive.
    xdg_wm_base_pong(base, serial);
  }
  // Listener struct binding the ping callback above to xdg_wm_base's single
  // event.
  static constexpr xdg_wm_base_listener wmBaseListener = {wmBasePing};

// Called when the compositor wants us to (re)configure our xdg_surface.
  static void surfaceConfigure(void *data, xdg_surface *xs, uint32_t serial);
  // Listener struct binding surfaceConfigure to xdg_surface's single event.
  static constexpr xdg_surface_listener surfListener = {surfaceConfigure};

  // Called when the compositor suggests a new size/state for the toplevel.
  static void toplevelConfigure(void *data, xdg_toplevel *, int32_t width,
                                int32_t height, wl_array *states);
  // Called when the compositor/user requests the window be closed (e.g. via a
  // taskbar close action).
  static void toplevelClose(void *data, xdg_toplevel *) {
    // Flip the running flag so run()'s dispatch loop exits on its next check.
    static_cast<LiteUIImpl *>(data)->running_ = false;
  }
  // Listener struct binding the two callbacks above to xdg_toplevel's
  // configure/close events.
  static constexpr xdg_toplevel_listener toplevelListener = {toplevelConfigure,
                                                             toplevelClose};

  // wl_seat/wl_pointer

  // Called when the seat announces which input capabilities
  // (pointer/keyboard/touch) it has.
  static void seatCapabilities(void *data, wl_seat *seat, uint32_t caps);

  // Called when the seat reports its human-readable name; unused here.
  static void seatName(void *, wl_seat *, const char *) {}
  // Listener struct binding the two seat callbacks above to wl_seat's events.
  static constexpr wl_seat_listener seatListener = {seatCapabilities, seatName};

  // ---- Touch (wl_touch) and pen (zwp_tablet_v2) ---------------------------------
  // Both report in *frames*: a burst of events describing one instant, closed
  // by a frame event. We fold each frame into a state per finger / pen tool,
  // and hand it to feedPointer(). A frame that only moves things is parked and
  // applied once per event-loop iteration with every sample it collected (so a
  // 400 Hz pen costs one handler call per display frame yet loses nothing —
  // PointerEvent::coalesced); a frame that presses, lifts, or changes a button
  // first applies everything older, so ordering is preserved.

  // One finger currently on the surface.
  struct TouchPoint {
    int32_t wlId = 0;     // the compositor's id for this contact
    uint32_t id = 0;      // ours: unique for the process lifetime
    bool primary = false; // the first finger down while no other was
    float x = 0, y = 0;
    bool isNew = true;    // down seen, not yet delivered
    bool lifted = false;  // up seen, not yet delivered
    uint64_t timeMs = 0;
    std::vector<PointerSample> pending; // motion not yet delivered
  };
  std::vector<TouchPoint> touchPoints_;
  uint32_t nextTouchId_ = kTouchIdBase;

  // One pen/eraser/etc. tool the tablet has announced.
  struct TabletTool {
    LiteUIImpl *owner = nullptr;
    zwp_tablet_tool_v2 *tool = nullptr;
    uint32_t id = 0;
    bool eraser = false;
    // Latest raw values (events of a frame update these).
    float x = 0, y = 0, pressure = 0, tiltX = 0, tiltY = 0, twist = 0;
    bool havePosition = false, inProximity = false, contact = false,
         stylus1 = false, stylus2 = false;
    // Set by the events of the frame being assembled; consumed at frame().
    bool dirty = false, proxIn = false, proxOut = false;
    uint32_t proxSerial = 0;
    uint8_t desired = 0;   // buttonBit mask the pen should hold after the frame
    uint64_t lastMs = 0;
    std::vector<PointerSample> pending;
  };
  std::vector<std::unique_ptr<TabletTool>> tabletTools_;
  uint32_t nextPenId_ = kPenIdBase;

  // Motion parked by a touch/tablet frame, waiting for the loop's next flush.
  bool penTouchPending_ = false;

  zwp_tablet_manager_v2 *tabletManager_ = nullptr;
  // Native clipboard (wl_data_device): see liteui_clipboard::detail::WlClipboard.
  liteui_clipboard::detail::WlClipboard wlClip_;
  zwp_tablet_seat_v2 *tabletSeat_ = nullptr;
  wl_touch *touch_ = nullptr;
  wl_surface *toolCursorSurface_ = nullptr; // a tablet tool's cursor needs its
                                            // own surface (a different role
                                            // from the pointer's)
  bool pointerInside_ = false; // whether the mouse pointer is over the surface

  // Hover of the mouse (so a pen leaving range doesn't leave a stale hover):
  // re-derive it from where the mouse is, or un-hover everything if it
  // isn't in the window.
  bool refreshMouseHover(bool *needPoll) {
    const float x = pointerInside_ ? static_cast<float>(pointer_x_) : -1e6f;
    const float y = pointerInside_ ? static_cast<float>(pointer_y_) : -1e6f;
    return updateHoverAt(x, y, needPoll);
  }

  // Sends a touch point's parked motion (it is held down).
  bool flushTouch(TouchPoint &p);

  // Sends a pen's parked motion together with its current button state.
  bool flushTool(TabletTool &t);

  // Applies everything parked. Returns whether anything changed.
  bool flushPenTouchPending();
  // The event loop's once-per-iteration flush (see run()).
  void flushPendingPen() {
    if (penTouchPending_ && flushPenTouchPending())
      redraw();
  }

  // -- wl_touch --
  static void touchDown(void *data, wl_touch *, uint32_t serial, uint32_t time,
                        wl_surface *, int32_t wlId, wl_fixed_t sx,
                        wl_fixed_t sy);
  static void touchUp(void *data, wl_touch *, uint32_t, uint32_t time,
                      int32_t wlId);
  static void touchMotion(void *data, wl_touch *, uint32_t time, int32_t wlId,
                          wl_fixed_t sx, wl_fixed_t sy);
  static void touchFrame(void *data, wl_touch *) {
    static_cast<LiteUIImpl *>(data)->processTouchFrame();
  }
  // The compositor took the touches over (e.g. a system gesture): every
  // contact is cancelled, and no up will follow.
  static void touchCancel(void *data, wl_touch *);
  static constexpr wl_touch_listener touchListener = {
      touchDown, touchUp, touchMotion, touchFrame, touchCancel};

  void processTouchFrame();

  // -- zwp_tablet_v2 --
  // Shows an arrow for a tool entering range: the compositor leaves a tablet
  // tool's cursor to the client.
  void setToolCursor(TabletTool &t);

  void processToolFrame(TabletTool &t, uint64_t ms);

  static TabletTool *toolOf(void *data) { return static_cast<TabletTool *>(data); }
  static void toolType(void *data, zwp_tablet_tool_v2 *, uint32_t type) {
    toolOf(data)->eraser = type == ZWP_TABLET_TOOL_V2_TYPE_ERASER;
  }
  static void toolIgnore2(void *, zwp_tablet_tool_v2 *, uint32_t, uint32_t) {}
  static void toolIgnore1(void *, zwp_tablet_tool_v2 *, uint32_t) {}
  static void toolIgnoreI(void *, zwp_tablet_tool_v2 *, int32_t) {}
  static void toolIgnoreNone(void *, zwp_tablet_tool_v2 *) {}
  static void toolIgnoreWheel(void *, zwp_tablet_tool_v2 *, wl_fixed_t,
                              int32_t) {}
  static void toolRemoved(void *data, zwp_tablet_tool_v2 *tool);
  static void toolProximityIn(void *data, zwp_tablet_tool_v2 *, uint32_t serial,
                              zwp_tablet_v2 *, wl_surface *);
  static void toolProximityOut(void *data, zwp_tablet_tool_v2 *) {
    toolOf(data)->proxOut = true;
  }
  static void toolDown(void *data, zwp_tablet_tool_v2 *, uint32_t) {
    toolOf(data)->contact = true;
  }
  static void toolUp(void *data, zwp_tablet_tool_v2 *) {
    toolOf(data)->contact = false;
  }
  static void toolMotion(void *data, zwp_tablet_tool_v2 *, wl_fixed_t x,
                         wl_fixed_t y);
  static void toolPressure(void *data, zwp_tablet_tool_v2 *, uint32_t p) {
    TabletTool *t = toolOf(data);
    t->pressure = static_cast<float>(p) / 65535.0f; // protocol range 0..65535
    t->dirty = true;
  }
  static void toolTilt(void *data, zwp_tablet_tool_v2 *, wl_fixed_t tx,
                       wl_fixed_t ty);
  static void toolRotation(void *data, zwp_tablet_tool_v2 *, wl_fixed_t deg) {
    TabletTool *t = toolOf(data);
    t->twist = static_cast<float>(wl_fixed_to_double(deg));
    t->dirty = true;
  }
  static void toolButton(void *data, zwp_tablet_tool_v2 *, uint32_t,
                         uint32_t button, uint32_t state);
  static void toolFrame(void *data, zwp_tablet_tool_v2 *, uint32_t time) {
    TabletTool *t = toolOf(data);
    t->owner->processToolFrame(*t, widenMs32(time));
  }
  static constexpr zwp_tablet_tool_v2_listener toolListener = {
      toolType,       toolIgnore2,    toolIgnore2,    toolIgnore1,
      toolIgnoreNone, toolRemoved,    toolProximityIn, toolProximityOut,
      toolDown,       toolUp,         toolMotion,     toolPressure,
      toolIgnore1 /*distance*/,       toolTilt,       toolRotation,
      toolIgnoreI /*slider*/,         toolIgnoreWheel, toolButton,
      toolFrame};

  static void tabletSeatTabletAdded(void *, zwp_tablet_seat_v2 *,
                                    zwp_tablet_v2 *) {}
  static void tabletSeatToolAdded(void *data, zwp_tablet_seat_v2 *,
                                  zwp_tablet_tool_v2 *tool);
  static void tabletSeatPadAdded(void *, zwp_tablet_seat_v2 *,
                                 zwp_tablet_pad_v2 *) {}
  static constexpr zwp_tablet_seat_v2_listener tabletSeatListener = {
      tabletSeatTabletAdded, tabletSeatToolAdded, tabletSeatPadAdded};

  // The tablet protocol hangs off the seat, and the registry may announce
  // the manager and the seat in either order.
  void maybeCreateTabletSeat();

  // Called when the pointer enters this surface.
  static void pointerEnter(void *data, wl_pointer *, uint32_t serial,
                           wl_surface *, wl_fixed_t sx, wl_fixed_t sy);
  // Called when the pointer leaves this surface. Reset the cached cursor
  // name so re-entering always re-applies one, rather than skipping the
  // very next setCursor() as a no-op change.
  static void pointerLeave(void *data, wl_pointer *, uint32_t, wl_surface *);
  // Called on every pointer movement while over this surface.
  // Called on every pointer movement while over this surface.
  static void pointerMotion(void *data, wl_pointer *, uint32_t, wl_fixed_t sx,
                            wl_fixed_t sy);

  // Applies the most recent pointer position recorded by pointerMotion, if
  // any: advances scrollbar drags / content pans and onPointerMove handlers,
  // refreshes hover, redraws once if anything
  // changed, and updates the cursor image. Called once per event-loop
  // iteration (see run()), and first thing in any handler that acts on the
  // pointer position (button, axis, leave) so a press/release never sees a
  // drag that is a few motion events behind.
  //
  // MUST NOT be called while a wl_display_prepare_read() is outstanding:
  // redraw() -> eglSwapBuffers can read the display itself, which would
  // wait forever on our own pending read intent.
  void flushPendingMotion();
  // ---- Scrolling ------------------------------------------------------
  // Wayland describes one scroll as a group of events closed by
  // wl_pointer.frame (v5+): per-axis `axis` (continuous pixels), optional
  // `axis_source` (wheel / finger / continuous), `axis_discrete` (v5-v7) or
  // `axis_value120` (v8) for notched wheels, and `axis_stop`. We accumulate
  // them and dispatch ONE wheel event per frame in flushAxisFrame().
  //
  // Compositors older than v5 never send frame (or a source), so there each
  // axis event is dispatched immediately.
  //
  // `value` is a relative-movement amount in surface-local coordinates, like
  // pointer motion. Wayland's sign is already positive for scroll-down/right,
  // which is WheelEvent's convention.
  static void pointerAxis(void *data, wl_pointer *, uint32_t, uint32_t axis,
                          wl_fixed_t value);
#ifdef WL_POINTER_FRAME_SINCE_VERSION
  // End of one logical group of pointer events: dispatch what we collected.
  static void pointerFrame(void *data, wl_pointer *) {
    static_cast<LiteUIImpl *>(data)->flushAxisFrame();
  }
  // What physically produced this scroll (wheel / finger / continuous /
  // wheel tilt). Sent before the axis events of the frame it belongs to.
  static void pointerAxisSource(void *data, wl_pointer *, uint32_t source);
  // The user lifted their fingers (kinetic scrolling would begin here).
  // We don't implement kinetic scrolling, so there's nothing to do; the
  // zero-delta frame that follows is ignored by flushAxisFrame().
  static void pointerAxisStop(void *, wl_pointer *, uint32_t, uint32_t) {}
  // Whole wheel notches (v5-v7). Superseded by axis_value120 in v8.
  static void pointerAxisDiscrete(void *data, wl_pointer *, uint32_t axis,
                                  int32_t discrete);
#endif
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
  // High-resolution wheel steps: 120 == one full notch, smaller values are
  // fractions of one (free-spinning / hi-res wheels).
  static void pointerAxisValue120(void *data, wl_pointer *, uint32_t axis,
                                  int32_t v120);
#endif
#ifdef WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION
  // v9 (we bind at most v8, so never sent): natural-scrolling hint.
  static void pointerAxisRelDir(void *, wl_pointer *, uint32_t, uint32_t) {}
#endif

  // Turns the accumulated axis state into one WheelEvent and resets it. The
  // math (wheel notches -> 40px, touchpad pixels pass through, `precise`)
  // is liteui_wheel::normalize().
  void flushAxisFrame();
  // Called on every pointer button press/release.
  static void pointerButton(void *data, wl_pointer *, uint32_t serial, uint32_t,
                            uint32_t button, uint32_t state);
  // Listener struct binding the pointer callbacks above to wl_pointer's
  // events. Designated initializers keep each slot explicit; the newer
  // events exist only when the wayland headers we compile against do.
  static constexpr wl_pointer_listener pointerListener = {
      .enter = pointerEnter,
      .leave = pointerLeave,
      .motion = pointerMotion,
      .button = pointerButton,
      .axis = pointerAxis,
#ifdef WL_POINTER_FRAME_SINCE_VERSION
      .frame = pointerFrame,
      .axis_source = pointerAxisSource,
      .axis_stop = pointerAxisStop,
      .axis_discrete = pointerAxisDiscrete,
#endif
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
      .axis_value120 = pointerAxisValue120,
#endif
#ifdef WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION
      .axis_relative_direction = pointerAxisRelDir,
#endif
  };

  static void keyboardKeymap(void *data, wl_keyboard *, uint32_t format,
                             int32_t fd, uint32_t size);

  // Keyboard focus arrived: the compositor now sends us clipboard
  // (`selection`) events, and this serial is valid for set_selection.
  static void keyboardEnter(void *data, wl_keyboard *, uint32_t serial,
                            wl_surface *, wl_array *) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->wlClip_.noteSerial(serial);
    self->wlClip_.setFocused(true);
  }

  // Keyboard focus left our surface entirely (switched to another window)
  // — blur, and stop any in-flight repeat, same reasoning as WM_KILLFOCUS.
  static void keyboardLeave(void *data, wl_keyboard *, uint32_t, wl_surface *);

  static void keyboardKey(void *data, wl_keyboard *, uint32_t serial, uint32_t,
                          uint32_t key, uint32_t state);

  static void keyboardModifiers(void *data, wl_keyboard *, uint32_t,
                                uint32_t modsDepressed, uint32_t modsLatched,
                                uint32_t modsLocked, uint32_t group);

  static void keyboardRepeatInfo(void *data, wl_keyboard *, int32_t rate,
                                 int32_t delay) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->repeatRateHz_ = rate;
    self->repeatDelayMs_ = delay;
  }

  static constexpr wl_keyboard_listener keyboardListener = {
      keyboardKeymap, keyboardEnter,     keyboardLeave,
      keyboardKey,    keyboardModifiers, keyboardRepeatInfo};

  void armRepeatTimer(int delayMs);

  void fireRepeatIfDue();

  // Called once per global object the compositor advertises via the registry.
  static void registryGlobal(void *data, wl_registry *registry, uint32_t name,
                             const char *interface, uint32_t version);
  // Called when a global is removed; this minimal window doesn't need to react.
  static void registryRemove(void *, wl_registry *, uint32_t) {}
  // Listener struct binding the two registry callbacks above to wl_registry's
  // events.
  static constexpr wl_registry_listener registryListener = {registryGlobal,
                                                            registryRemove};

  // How close (in pixels) the pointer must be to the window's outer edge
  // before we treat it as a resize grab instead of ordinary content. There is
  // no built-in titlebar, so an app-drawn top bar should keep its buttons
  // inset by at least this much from the window edge.
  static constexpr int kResizeMargin = 6;

  // Maps a pointer position to which edge (if any) an interactive resize
  // should grab, mirroring how most CSD toolkits treat a thin strip along
  // each window edge as a resize handle rather than ordinary content.
  uint32_t resizeEdgeAt(double px, double py) const;

  // Standard XCursor names for each edge/corner; "left_ptr" is the ordinary
  // arrow shown everywhere else.
  static const char * cursorNameForEdge(uint32_t edge);

  // XCursor names for a Style::cursor value: the CSS-style name most
  // current themes ship, then the classic X11 name older themes use.
  struct CursorNames {
    const char *primary;
    const char *alt;
  };
  static CursorNames xcursorNames(Cursor c);

  // Shows the cursor for wherever the pointer is: a window-edge resize
  // handle wins, otherwise the Style::cursor of what's under it (or of the
  // view holding capture). Cheap enough to call often: setCursor() does
  // nothing when the cursor is already showing.
  void refreshCursor();

  // Swaps the pointer's visible cursor to the named XCursor image (trying
  // `alt` if the theme lacks `name`), skipping the work entirely if it's
  // already showing (motion events fire far more often than the cursor
  // actually needs to change). "none" hides the cursor.
  void setCursor(const char *name, const char *alt = nullptr);

  // Handles a compositor-driven resize: tears down the old shm buffers,
  // updates width_/height_, re-runs layout against the new size, and
  // allocates+attaches fresh buffers at the new dimensions. Buffers can't
  // be resized in place — wl_shm buffers are fixed-size — so this is a full
  // destroy/recreate rather than a realloc.
  void resize(int newWidth, int newHeight);

  // Creates the EGL context/surface for this window's wl_surface and
  // compiles the two shader programs. Called once, from surfaceConfigure(),
  // the first time the compositor hands us a configure event — mirroring
  // when attachBuffer() used to run.
  // ---- GL context lifecycle ----------------------------------------------
  // Creates the OpenGL ES 3.0 context for eglConfig_.
  void createEglContext();

  // Binds the context to the window surface and checks what we really got.
  void makeContextCurrent();

  // Every GL object the window renderer owns: programs, shared buffers and
  // fixed pipeline state. Run once at startup and again after the context
  // is recreated.
  void createGlResources();

  // Forgets (does NOT delete) every GL name held by the view tree. Used when
  // the context is gone: all names died with it, and deleting a stale name
  // inside the replacement context could destroy an unrelated new object
  // that happens to reuse the number. Everything is rebuilt lazily: text
  // and canvas textures are re-created because their handle is now 0.
  static void forgetGlHandles(View &v) {
    Computed_forget(v.computed);
    for (auto &c : v.children)
      forgetGlHandles(c);
  }
  static void Computed_forget(const View::Computed &c);

  // Called when eglSwapBuffers reports EGL_CONTEXT_LOST (GPU reset, driver
  // restart, suspend/resume on some stacks). The window surface survives; the
  // context and everything created in it does not. Builds a fresh context,
  // recreates the window's GL objects, and repaints. Gives up after three
  // consecutive losses so a dead GPU can't spin forever; the window then
  // simply stops updating.
  void recoverFromContextLoss();

  void initEgl();

  // Restricts subsequent draws to `clip`, intersected with the window
  // bounds. GL's scissor origin is bottom-left, so the y range is flipped
  // relative to ClipRect's top-left/y-down convention.
  void applyScissor(const ClipRect &clip);

  // Draws one filled, optionally rounded-corner rectangle. radius <= 0
  // renders a plain rect (same shader — the SDF collapses correctly).
  void drawRectGL(float x, float y, float w, float h, float radius, Color c,
                  const ClipRect &clip);

  // Thick line as an oriented quad — needed (rather than a bbox rect) since
  // Used by drawLine() for diagonal strokes.
  void drawLineGL(float x0, float y0, float x1, float y1, Color c,
                  float thickness = 2.0f);

  // Fills an axis-aligned rectangle with a solid color by calling setPixel for
  // every point inside it. Same unclipped/clipped overload split as setPixel.
  void fillRect(int x0, int y0, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    fillRect(x0, y0, w, h, r, g, b, ClipRect{});
  }
  void fillRect(int x0, int y0, int w, int h, uint8_t r, uint8_t g, uint8_t b,
                const ClipRect &clip) {
    drawRectGL(static_cast<float>(x0), static_cast<float>(y0),
               static_cast<float>(w), static_cast<float>(h), 0.0f, {r, g, b},
               clip);
  }

  // Fills an axis-aligned rectangle with rounded corners, clamping the
  // radius so it can't exceed half the shorter side. Per-pixel distance
  // check against each corner's circle center — fine at this scale, not
  // meant for huge boxes. Same unclipped/clipped overload split as setPixel.
  void fillRoundedRect(int x0, int y0, int w, int h, int radius, uint8_t r,
                       uint8_t g, uint8_t b) {
    fillRoundedRect(x0, y0, w, h, radius, r, g, b, ClipRect{});
  }
  void fillRoundedRect(int x0, int y0, int w, int h, int radius, uint8_t r,
                       uint8_t g, uint8_t b, const ClipRect &clip);

  // Rasterizes v.text under v.textStyle into an alpha-only glyph-coverage
  // surface sized to v's final content box (via Pango/Cairo), uploads it
  // as a GL texture, and caches the result until v.computed.w changes —
  // the only thing that can change how the text wraps without the
  // string/style themselves changing.
  //
  // Uploads as a single-channel GL_ALPHA texture (see below) rather than
  // cairo's native ARGB32 buffer — GL_ALPHA is core GLES2, unlike the
  // BGRA extension and non-tightly-packed row uploads that ARGB32 would
  // otherwise require.
  void ensureTextTexture(const View &v);

  void drawTextTexture(const View &v, const ClipRect &clip);

  // (Re)builds v's GPU target — an RGBA8 texture + FBO(s) sized to v's inner
  // (padding-excluded) content box — whenever that size changed, then
  // re-invokes v.onPaint into it whenever the size changed OR damage was
  // reported through Canvas::damage (canvasNeedsRedraw starts true, so this
  // always happens at least once). A plain repaint with
  // neither condition true reuses the texture untouched: no CPU work, no
  // upload. Drawing happens between canvasGl_.begin()/end(), which save and
  // restore the window renderer's GL state around it.
  void ensureCanvasTargetGl(const View &v);

  void drawCanvasTexture(const View &v, const ClipRect &clip);

  // showing) as flat filled rectangles — classic fixed track+thumb
  // styling, matching the Windows/GDI renderer's look. `clip` is v's own
  // ancestor-level clip (not narrowed by v's own children), so a
  // scrollbar correctly disappears if v itself has scrolled out of some
  // outer ancestor's viewport, same reasoning as the GDI version.
  void renderScrollbars(const View &v, const ClipRect &clip);

  // Draws one View (background + border) using its already-computed layout,
  // then recurses into children. Border is drawn as an outer rounded rect in
  // borderColor with an inner rounded rect in backgroundColor inset by
  // borderWidth — simple and correct for a uniform border on all sides.
  // Paints v's own background/border, then recurses into in-flow
  // children only. Any Position::Absolute descendant, at any depth, is
  // skipped here — it's collected separately and painted in a single
  // global-stacking pass afterward, so it can interleave correctly with
  // absolute nodes from entirely different subtrees.
  //
  // `clip` is the accumulated intersection of every scrollable ancestor's
  // viewport, exactly mirroring hitTestFlow()'s clip parameter — v's own
  // background/border is drawn under `clip` (the ancestor-level one, not
  // narrowed by v itself), while children are drawn under a further-
  // narrowed clip if v itself scrolls, which is what actually makes
  // scrolled-out content invisible instead of just mispositioned.
  void renderView(const View &v, ClipRect clip);

  // Simple stepped line, good enough for axis-aligned/diagonal 18px icons.
  // Draws a crude line between two points by linear interpolation, stepping
  // once per pixel along the longer axis.
  void drawLine(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g,
                uint8_t b) {
    drawLineGL(static_cast<float>(x0), static_cast<float>(y0),
               static_cast<float>(x1), static_cast<float>(y1), {r, g, b});
  }

  // Repaints the entire window content and commits it to the compositor.
  // Draws into whichever of the two buffers (drawBuf_) isn't currently
  // still owned by the compositor — see the "Double buffering" comment
  // block for why that matters. If it's still busy, the draw is skipped
  // entirely (never blocks) and redrawPending_ is set so bufferRelease()
  // retries automatically the moment that buffer frees up — a call to
  // redraw() should therefore be thought of as "request a repaint soon",
  // not "repaint synchronously right now".
  void redraw();

  // Hit-tests a press against the resize edges, then hands it to scrollbars /
  // widgets. Resize grabs act immediately on press; widget clicks wait for a
  // matching release (see beginPress/endPress). There is no built-in
  // titlebar: apps move/close/minimize/maximize via requestMove() etc. from
  // their own top bar, which is why lastPressSerial_ is recorded here.
  void handlePress(uint32_t serial, MouseButton btn = MouseButton::Left);

  // Resolves a pending widget click (or in-progress scroll drag) on button
  // release. Resize grabs don't need this — they already acted on press.
  void handleRelease(MouseButton btn = MouseButton::Left);

// Ends the Windows/Linux member block.
#endif
};
