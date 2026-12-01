// src/liteui_impl.cpp


#include <liteui/liteui.hpp>

#include "core/drop.hpp"
#include "core/layout.hpp"
#include "core/pointer_router.hpp"
#include "core/wheel.hpp"
#include "svg/svg.hpp"
#include "svg/xml.hpp"
#include "text/text_backend.hpp"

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
#endif
#include "text/text_platform.hpp"
#include "canvas/canvas_impl.hpp"
#include "clipboard/clipboard_internal.hpp"
#include "image/codec_internal.hpp"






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







#if !defined(_WIN32)
inline Key xkbKeysymToKey(xkb_keysym_t sym) {
  if (sym >= XKB_KEY_a && sym <= XKB_KEY_z)
    return static_cast<Key>(static_cast<int>(Key::A) + (sym - XKB_KEY_a));
  if (sym >= XKB_KEY_A && sym <= XKB_KEY_Z)
    return static_cast<Key>(static_cast<int>(Key::A) + (sym - XKB_KEY_A));
  if (sym >= XKB_KEY_0 && sym <= XKB_KEY_9)
    return static_cast<Key>(static_cast<int>(Key::N0) + (sym - XKB_KEY_0));
  if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12)
    return static_cast<Key>(static_cast<int>(Key::F1) + (sym - XKB_KEY_F1));
  switch (sym) {
  case XKB_KEY_Return:
  case XKB_KEY_KP_Enter:
    return Key::Enter;
  case XKB_KEY_Escape:
    return Key::Escape;
  case XKB_KEY_BackSpace:
    return Key::Backspace;
  case XKB_KEY_Tab:
    return Key::Tab;
  case XKB_KEY_space:
    return Key::Space;
  case XKB_KEY_Delete:
    return Key::Delete;
  case XKB_KEY_Left:
    return Key::Left;
  case XKB_KEY_Right:
    return Key::Right;
  case XKB_KEY_Up:
    return Key::Up;
  case XKB_KEY_Down:
    return Key::Down;
  case XKB_KEY_Home:
    return Key::Home;
  case XKB_KEY_End:
    return Key::End;
  case XKB_KEY_Prior:
    return Key::PageUp;
  case XKB_KEY_Next:
    return Key::PageDown;
  case XKB_KEY_Shift_L:
  case XKB_KEY_Shift_R:
    return Key::Shift;
  case XKB_KEY_Control_L:
  case XKB_KEY_Control_R:
    return Key::Control;
  case XKB_KEY_Alt_L:
  case XKB_KEY_Alt_R:
    return Key::Alt;
  case XKB_KEY_Super_L:
  case XKB_KEY_Super_R:
    return Key::Super;
  case XKB_KEY_minus:
    return Key::Minus;
  case XKB_KEY_equal:
    return Key::Equal;
  case XKB_KEY_bracketleft:
    return Key::LeftBracket;
  case XKB_KEY_bracketright:
    return Key::RightBracket;
  case XKB_KEY_backslash:
    return Key::Backslash;
  case XKB_KEY_semicolon:
    return Key::Semicolon;
  case XKB_KEY_apostrophe:
    return Key::Quote;
  case XKB_KEY_comma:
    return Key::Comma;
  case XKB_KEY_period:
    return Key::Period;
  case XKB_KEY_slash:
    return Key::Slash;
  case XKB_KEY_grave:
    return Key::Grave;
  default:
    return Key::Unknown;
  }
}
#endif

void View::freeTextResources() {
#if defined(_WIN32)
  if (computed.textLayout) {
    computed.textLayout->Release();
    computed.textLayout = nullptr;
  }
  if (computed.canvasBitmap) {
    computed.canvasBitmap->Release();
    computed.canvasBitmap = nullptr;
  }
  if (computed.canvasStaging) {
    computed.canvasStaging->Release();
    computed.canvasStaging = nullptr;
  }
  if (computed.cachedImageBitmap) {
    computed.cachedImageBitmap->Release();
    computed.cachedImageBitmap = nullptr;
  }
#else
  if (computed.textTexture) {
    glDeleteTextures(1, &computed.textTexture);
    computed.textTexture = 0;
  }
  if (computed.cachedImageTexture) {
    glDeleteTextures(1, &computed.cachedImageTexture);
    computed.cachedImageTexture = 0;
    computed.cachedImageMips = false;
    computed.cachedImagePixels = nullptr;
  }
  if (computed.canvasFbo) {
    glDeleteFramebuffers(1, &computed.canvasFbo);
    computed.canvasFbo = 0;
  }
  if (computed.canvasMsaaFbo) {
    glDeleteFramebuffers(1, &computed.canvasMsaaFbo);
    computed.canvasMsaaFbo = 0;
  }
  if (computed.canvasMsaaColorRb) {
    glDeleteRenderbuffers(1, &computed.canvasMsaaColorRb);
    computed.canvasMsaaColorRb = 0;
  }
  if (computed.canvasDsRb) {
    glDeleteRenderbuffers(1, &computed.canvasDsRb);
    computed.canvasDsRb = 0;
  }
  if (computed.canvasTexture) {
    glDeleteTextures(1, &computed.canvasTexture);
    computed.canvasTexture = 0;
  }
#endif
  for (auto &c : children)
    c.freeTextResources();
}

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

  void requestClose() {
#if defined(_WIN32)
    if (hwnd_)
      PostMessageW(hwnd_, WM_CLOSE, 0, 0);
#else
    running_ = false;
#endif
  }

  void requestMinimize() {
#if defined(_WIN32)
    if (hwnd_)
      ShowWindow(hwnd_, SW_MINIMIZE);
#else
    if (toplevel_)
      xdg_toplevel_set_minimized(toplevel_);
#endif
  }

  // Toggles: maximizes if the window is normal, restores it if it's maximized.
  void requestMaximize() {
#if defined(_WIN32)
    if (hwnd_)
      ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
#else
    if (!toplevel_)
      return;
    if (maximized_)
      xdg_toplevel_unset_maximized(toplevel_);
    else
      xdg_toplevel_set_maximized(toplevel_);
    maximized_ = !maximized_;
#endif
  }

  bool isMaximized() const {
#if defined(_WIN32)
    return hwnd_ && IsZoomed(hwnd_);
#else
    return maximized_;
#endif
  }

  void requestMove() {
#if defined(_WIN32)
    // Can't start the move from here: we're still inside WM_LBUTTONDOWN,
    // which is about to grab the mouse. Leave a note for that handler.
    moveRequested_ = true;
#else
    if (seat_ && toplevel_)
      xdg_toplevel_move(toplevel_, seat_, lastPressSerial_);
#endif
  }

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
  void forceClose() {
#if defined(_WIN32)
    if (hwnd_)
      DestroyWindow(hwnd_);
#else
    running_ = false;
#endif
  }

  KeyModifiers modifiers() const {
#if defined(_WIN32)
    return currentModifiers();
#else
    return modState_;
#endif
  }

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
  void handleCloseRequested() {
    if (onCloseRequest_)
      onCloseRequest_();
    else
      forceClose();
  }

  // Re-runs the layout algorithm over root_ against the current window size.
  void relayout() {
    if (!hasRoot_)
      return;
    // No built-in titlebar on Linux, and on Windows either none (frameless,
    // the default) or the native one outside the client area — in every case
    // the root view owns the whole client area.
    liteui_layout::layoutRoot(root_, static_cast<float>(width_),
                              static_cast<float>(height_));
  }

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
  static PixRect vThumbRect(const View &v) {
    PixRect track = vTrackRect(v);
    float minThumb = std::min(kMinThumb, track.h); // never exceeds track
    float thumbH =
        v.computed.contentH > 0
            ? std::clamp(track.h * (v.computed.h / v.computed.contentH),
                         minThumb, track.h)
            : track.h;
    float maxScroll = v.maxScrollY();
    float pos = maxScroll > 0
                    ? (v.computed.scrollY / maxScroll) * (track.h - thumbH)
                    : 0.0f;
    return {track.x, track.y + pos, track.w, thumbH};
  }
  static PixRect hThumbRect(const View &v) {
    PixRect track = hTrackRect(v);
    float minThumb = std::min(kMinThumb, track.w);
    float thumbW =
        v.computed.contentW > 0
            ? std::clamp(track.w * (v.computed.w / v.computed.contentW),
                         minThumb, track.w)
            : track.w;
    float maxScroll = v.maxScrollX();
    float pos = maxScroll > 0
                    ? (v.computed.scrollX / maxScroll) * (track.w - thumbW)
                    : 0.0f;
    return {track.x + pos, track.y, thumbW, track.h};
  }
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
                                         ClipRect clip) {
    if (resolveDynamic(v.style.visibility, v.computed.resolvedVisibility) ==
        Visibility::Hidden)
      return {};
    if (!clip.contains(x, y) || !containsPoint(v, x, y))
      return {};
    if (wantVBar(v)) {
      PixRect track = vTrackRect(v);
      if (pixRectContains(track, x, y)) {
        PixRect thumb = vThumbRect(v);
        if (pixRectContains(thumb, x, y))
          return {ScrollHit::VThumb, &v, 0};
        float frac = track.h > 0 ? (y - track.y) / track.h : 0;
        return {ScrollHit::VTrack, &v, frac};
      }
    }
    if (wantHBar(v)) {
      PixRect track = hTrackRect(v);
      if (pixRectContains(track, x, y)) {
        PixRect thumb = hThumbRect(v);
        if (pixRectContains(thumb, x, y))
          return {ScrollHit::HThumb, &v, 0};
        float frac = track.w > 0 ? (x - track.x) / track.w : 0;
        return {ScrollHit::HTrack, &v, frac};
      }
    }
    ClipRect childClip = (v.scrollsX() || v.scrollsY())
                             ? clip.intersect(v.computed.x, v.computed.y,
                                              v.computed.w, v.computed.h)
                             : clip;
    for (auto it = v.children.rbegin(); it != v.children.rend(); ++it) {
      if (it->style.position == Position::Absolute ||
          resolveDynamic(it->style.display, it->computed.resolvedDisplay) ==
              Display::None)
        continue;
      ScrollPress r = resolveScrollTarget(*it, x, y, childClip);
      if (r.kind != ScrollHit::None)
        return r;
    }
    if (v.scrollsX() || v.scrollsY())
      return {ScrollHit::Content, &v, 0};
    return {};
  }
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
                        uint32_t pointerId = liteui_pointer::kMousePointerId) {
    if (!hasRoot_)
      return false;
    ScrollPress r = resolveScrollTarget(root_, x, y, ClipRect{});
    switch (r.kind) {
    case ScrollHit::VThumb:
      scrollDrag_ = {
          DragMode::VThumb,         r.view, x, y, r.view->computed.scrollX,
          r.view->computed.scrollY, true};
      scrollOwner_ = pointerId;
      return true;
    case ScrollHit::HThumb:
      scrollDrag_ = {
          DragMode::HThumb,         r.view, x, y, r.view->computed.scrollX,
          r.view->computed.scrollY, true};
      scrollOwner_ = pointerId;
      return true;
    case ScrollHit::VTrack: {
      PixRect track = vTrackRect(*r.view), thumb = vThumbRect(*r.view);
      float target = r.trackFrac * track.h - thumb.h / 2;
      float maxScroll = r.view->maxScrollY();
      float range = track.h - thumb.h;
      r.view->computed.scrollY = std::clamp(
          range > 0 ? (target / range) * maxScroll : 0.0f, 0.0f, maxScroll);
      relayout();
      return true;
    }
    case ScrollHit::HTrack: {
      PixRect track = hTrackRect(*r.view), thumb = hThumbRect(*r.view);
      float target = r.trackFrac * track.w - thumb.w / 2;
      float maxScroll = r.view->maxScrollX();
      float range = track.w - thumb.w;
      r.view->computed.scrollX = std::clamp(
          range > 0 ? (target / range) * maxScroll : 0.0f, 0.0f, maxScroll);
      relayout();
      return true;
    }
    case ScrollHit::Content:
      if (r.view->style.contentPanEnabled) {
        scrollDrag_ = {
            DragMode::ContentPan,     r.view, x, y, r.view->computed.scrollX,
            r.view->computed.scrollY, false};
        scrollOwner_ = pointerId;
      }
      return false; // ordinary click press still proceeds too
    case ScrollHit::None:
      return false;
    }
    return false;
  }

  // Call on every pointer-motion event while a button is held. Advances an
  // in-progress scrollbar drag or content pan; a no-op if scrollDrag_ isn't
  // active. Returns true if it changed anything (caller should repaint).
  bool updateScrollDrag(float x, float y,
                        uint32_t pointerId = liteui_pointer::kMousePointerId) {
    if (scrollDrag_.mode == DragMode::None || scrollOwner_ != pointerId)
      return false;
    View &v = *scrollDrag_.target;
    float dx = x - scrollDrag_.startPointerX;
    float dy = y - scrollDrag_.startPointerY;
    if (scrollDrag_.mode == DragMode::ContentPan) {
      if (!scrollDrag_.moved && std::abs(dx) < kDragThreshold &&
          std::abs(dy) < kDragThreshold)
        return false; // still within click tolerance — not a pan yet
      if (!scrollDrag_.moved) {
        scrollDrag_.moved = true;
        // It just became a drag, not a click — cancel any pending onClick
        // so the eventual release doesn't also fire it.
        ptrRouter_.dropClick(MouseButton::Left, pointerId);
      }
      if (v.scrollsX())
        v.computed.scrollX =
            std::clamp(scrollDrag_.startScrollX - dx, 0.0f, v.maxScrollX());
      if (v.scrollsY())
        v.computed.scrollY =
            std::clamp(scrollDrag_.startScrollY - dy, 0.0f, v.maxScrollY());
    } else if (scrollDrag_.mode == DragMode::VThumb) {
      PixRect track = vTrackRect(v), thumb = vThumbRect(v);
      float range = track.h - thumb.h;
      float delta = range > 0 ? (dy / range) * v.maxScrollY() : 0.0f;
      v.computed.scrollY =
          std::clamp(scrollDrag_.startScrollY + delta, 0.0f, v.maxScrollY());
    } else if (scrollDrag_.mode == DragMode::HThumb) {
      PixRect track = hTrackRect(v), thumb = hThumbRect(v);
      float range = track.w - thumb.w;
      float delta = range > 0 ? (dx / range) * v.maxScrollX() : 0.0f;
      v.computed.scrollX =
          std::clamp(scrollDrag_.startScrollX + delta, 0.0f, v.maxScrollX());
    }
    relayout();
    return true;
  }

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
  bool endScrollPress(float x, float y, const PointerEvent *e = nullptr) {
    bool changed = false;
    const uint32_t pid = e ? e->pointerId : liteui_pointer::kMousePointerId;
    const bool owner = scrollDrag_.mode != DragMode::None && scrollOwner_ == pid;
    if (!owner ||
        (scrollDrag_.mode == DragMode::ContentPan && !scrollDrag_.moved))
      changed = e ? ptrRouter_.up(*e) : endPress(x, y);
    if (owner)
      scrollDrag_ = {};
    return changed;
  }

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
  bool applyWheelScroll(float x, float y, float deltaX, float deltaY) {
    if (!hasRoot_)
      return false;
    ScrollPress r = resolveScrollTarget(root_, x, y, ClipRect{});
    if (r.kind == ScrollHit::None || !r.view)
      return false;
    View &v = *r.view;
    if (!v.style.wheelScrollEnabled)
      return false; // pixel scroll disabled for this view; scrollbar
                    // drag/track-click still work normally, and
                    // onWheel handlers still fire via dispatchWheel()
    bool changed = false;
    if (v.scrollsY() && deltaY != 0.0f) {
      float ns = std::clamp(v.computed.scrollY + deltaY, 0.0f, v.maxScrollY());
      changed |= ns != v.computed.scrollY;
      v.computed.scrollY = ns;
    }
    if (v.scrollsX() && deltaX != 0.0f) {
      float ns = std::clamp(v.computed.scrollX + deltaX, 0.0f, v.maxScrollX());
      changed |= ns != v.computed.scrollX;
      v.computed.scrollX = ns;
    }
    if (changed)
      relayout();
    return changed;
  }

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
  bool checkForUpdates(View &v) {
    bool changed = false;

    if (v.keysSource) {
      std::vector<std::string> keys = v.keysSource();
      if (keys != v.computed.resolvedKeys) {
        v.computed.resolvedKeys = keys;
        if (reconcileChildren(v, keys)) {
          v.computed.dirty = true;
          changed = true;
          structureChanged_ = true;
        }
      }
    }

    if (auto *fn = std::get_if<std::function<std::string()>>(&v.text)) {
      std::string next = (*fn)();
      if (next != v.computed.resolvedText) {
        v.computed.resolvedText = std::move(next);
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<Color()>>(&v.textStyle.color)) {
      Color next = (*fn)();
      Color &cur = v.computed.resolvedTextColor;
      if (next.r != cur.r || next.g != cur.g || next.b != cur.b ||
          next.a != cur.a) {
        cur = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<float()>>(&v.textStyle.fontSize)) {
      float next = (*fn)();
      if (next != v.computed.resolvedFontSize) {
        v.computed.resolvedFontSize = next;
        v.computed.dirty = true;
        changed =
            true; // affects text measurement — relayout() picked up by caller
      }
    }
    if (auto *fn =
            std::get_if<std::function<FontWeight()>>(&v.textStyle.fontWeight)) {
      FontWeight next = (*fn)();
      if (next != v.computed.resolvedFontWeight) {
        v.computed.resolvedFontWeight = next;
        v.computed.dirty = true;
        changed =
            true; // affects text measurement — relayout() picked up by caller
      }
    }
    if (auto *fn =
            std::get_if<std::function<FontStyle()>>(&v.textStyle.fontStyle)) {
      FontStyle next = (*fn)();
      if (next != v.computed.resolvedFontStyle) {
        v.computed.resolvedFontStyle = next;
        v.computed.dirty = true;
        changed =
            true; // affects text measurement — relayout() picked up by caller
      }
    }
    if (auto *fn = std::get_if<std::function<Cursor()>>(&v.style.cursor)) {
      Cursor next = (*fn)();
      if (next != v.computed.resolvedCursor) {
        v.computed.resolvedCursor = next;
        // Needs no relayout or repaint: just a cursor refresh, which
        // pollAndRelayout() does when it sees this flag.
        cursorDirty_ = true;
      }
    }
    if (auto *fn = std::get_if<std::function<bool()>>(&v.disabled)) {
      bool next = (*fn)();
      if (next != v.computed.resolvedDisabled) {
        v.computed.resolvedDisabled = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<Size()>>(&v.style.width)) {
      Size next = (*fn)();
      Size &cur = v.computed.resolvedWidth;
      if (next.kind != cur.kind || next.value != cur.value) {
        cur = next;
        v.computed.dirty = true;
        changed = true; // affects layout — relayout() picked up by caller
      }
    }
    if (auto *fn = std::get_if<std::function<Size()>>(&v.style.height)) {
      Size next = (*fn)();
      Size &cur = v.computed.resolvedHeight;
      if (next.kind != cur.kind || next.value != cur.value) {
        cur = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<float()>>(&v.style.borderWidth)) {
      float next = (*fn)();
      if (next != v.computed.resolvedBorderWidth) {
        v.computed.resolvedBorderWidth = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<Color()>>(&v.style.borderColor)) {
      Color next = (*fn)();
      Color &cur = v.computed.resolvedBorderColor;
      if (next.r != cur.r || next.g != cur.g || next.b != cur.b ||
          next.a != cur.a) {
        cur = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<float()>>(&v.style.borderRadius)) {
      float next = (*fn)();
      if (next != v.computed.resolvedBorderRadius) {
        v.computed.resolvedBorderRadius = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<float()>>(&v.style.left)) {
      float next = (*fn)();
      if (next != v.computed.resolvedLeft) {
        v.computed.resolvedLeft = next;
        v.computed.dirty = true;
        changed = true; // affects layout — relayout() picked up by caller
      }
    }
    if (auto *fn = std::get_if<std::function<float()>>(&v.style.top)) {
      float next = (*fn)();
      if (next != v.computed.resolvedTop) {
        v.computed.resolvedTop = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<float()>>(&v.style.right)) {
      float next = (*fn)();
      if (next != v.computed.resolvedRight) {
        v.computed.resolvedRight = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<float()>>(&v.style.bottom)) {
      float next = (*fn)();
      if (next != v.computed.resolvedBottom) {
        v.computed.resolvedBottom = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn =
            std::get_if<std::function<Color()>>(&v.style.backgroundColor)) {
      Color next = (*fn)();
      Color &cur = v.computed.resolvedBackgroundColor;
      if (next.r != cur.r || next.g != cur.g || next.b != cur.b ||
          next.a != cur.a) {
        cur = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<std::optional<Color>()>>(
            &v.style.scrollTrackColor)) {
      std::optional<Color> next = (*fn)();
      if (next != v.computed.resolvedScrollTrackColor) {
        v.computed.resolvedScrollTrackColor = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<std::optional<Color>()>>(
            &v.style.scrollThumbColor)) {
      std::optional<Color> next = (*fn)();
      if (next != v.computed.resolvedScrollThumbColor) {
        v.computed.resolvedScrollThumbColor = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<Display()>>(&v.style.display)) {
      Display next = (*fn)();
      if (next != v.computed.resolvedDisplay) {
        v.computed.resolvedDisplay = next;
        v.computed.dirty = true;
        changed = true; // affects layout — relayout() picked up by caller
      }
    }
    if (auto *fn =
            std::get_if<std::function<Visibility()>>(&v.style.visibility)) {
      Visibility next = (*fn)();
      if (next != v.computed.resolvedVisibility) {
        v.computed.resolvedVisibility = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (auto *fn = std::get_if<std::function<int()>>(&v.style.zIndex)) {
      int next = (*fn)();
      if (next != v.computed.resolvedZIndex) {
        v.computed.resolvedZIndex = next;
        v.computed.dirty = true;
        changed = true; // affects stacking order — repaint picks it up
      }
    }
    if (auto *fn = std::get_if<std::function<EdgeInsets()>>(&v.style.margin)) {
      EdgeInsets next = (*fn)();
      if (next != v.computed.resolvedMargin) {
        v.computed.resolvedMargin = next;
        v.computed.dirty = true;
        changed = true; // affects layout — relayout() picked up by caller
      }
    }
    if (auto *fn = std::get_if<std::function<EdgeInsets()>>(&v.style.padding)) {
      EdgeInsets next = (*fn)();
      if (next != v.computed.resolvedPadding) {
        v.computed.resolvedPadding = next;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (v.canvasPoll)
      v.canvasPoll(); // may report damage; drained just below
    if (v.canvasDamage) {
      // Drain what worker threads reported since the last poll. Merged into
      // the node (not the handle) so it survives until a repaint actually
      // runs, e.g. when the frame is skipped because the buffer is busy.
      const CanvasDamage::Pending p = v.canvasDamage->take();
      if (p.any) {
        v.computed.canvasDamageRect =
            v.computed.canvasDamageRect.united(p.rect);
        v.computed.canvasNeedsRedraw = true;
        v.computed.dirty = true;
        changed = true;
      }
    }
    if (v.wantsFocus && v.wantsFocus()) {
      pendingFocusRequest_ = &v;
      changed = true;
    }
    for (auto &c : v.children)
      changed |= checkForUpdates(c);
    return changed;
  }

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
  static bool reconcileChildren(View &v, const std::vector<std::string> &keys) {
    if (!v.itemBuilder)
      return false;
    std::vector<View> old = std::move(v.children);
    v.children.clear();
    v.children.reserve(keys.size());
    std::vector<bool> reused(old.size(), false);
    bool changed = old.size() != keys.size();

    for (size_t i = 0; i < keys.size(); ++i) {
      size_t match = old.size();
      for (size_t j = 0; j < old.size(); ++j)
        if (!reused[j] && old[j].key == keys[i]) {
          match = j;
          break;
        }
      if (match < old.size()) {
        reused[match] = true;
        if (match != i)
          changed = true; // same node, new position — still needs relayout
        v.children.push_back(std::move(old[match]));
      } else {
        View built = v.itemBuilder(keys[i]);
        built.key = keys[i];
        v.children.push_back(std::move(built));
        changed = true;
      }
    }
    for (size_t j = 0; j < old.size(); ++j)
      if (!reused[j]) {
        old[j].freeTextResources();
        changed = true;
      }
    return changed;
  }

  // Every raw View* we hold points into a children vector that a reconcile
  // may have just reallocated — or at a row that no longer exists. Drop
  // them all rather than risk resolving a dangling one on the next
  // release/motion/key event. focusedView_ is nulled directly rather than
  // via setFocus(nullptr): the old target may already be freed, so firing
  // its onBlur would be a use-after-free. The pointer router is dropped
  // silently for the same reason: no onPointerCancel here.
  void invalidateViewPointers() {
    ptrRouter_.invalidate(); // press and capture targets, silently
    dropDisp_.forget();
    scrollDrag_ = {};
    focusedView_ = nullptr;
  }

  // The one place that polls dynamic sources and applies the result.
  bool pollAndRelayout() {
    if (!hasRoot_)
      return false;
    structureChanged_ = false;
    pendingFocusRequest_ = nullptr;
    cursorDirty_ = false;
    if (!checkForUpdates(root_)) {
      if (cursorDirty_)
        refreshCursor(); // only a dynamic Style::cursor changed
      return false;
    }
    if (structureChanged_)
      invalidateViewPointers();
    if (pendingFocusRequest_)
      setFocus(pendingFocusRequest_);
    relayout();
    refreshCursor(); // the view under a stationary pointer may have changed
    return true;
  }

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

  void setFocus(View *v) {
    if (v == focusedView_)
      return;
    if (focusedView_ && focusedView_->onBlur)
      focusedView_->onBlur();
    focusedView_ = v;
    if (focusedView_ && focusedView_->onFocus)
      focusedView_->onFocus();
  }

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
  void finishDropDispatch() {
    pollAndRelayout();
#if defined(_WIN32)
    if (hwnd_)
      InvalidateRect(hwnd_, nullptr, FALSE);
#else
    redraw();
#endif
  }

#if defined(_WIN32)
  // Registers the window as a drop target. OLE gives enter/over/leave and the
  // right drop effect; it needs OleInitialize (a single-threaded apartment)
  // on this thread. If that is impossible — the host already initialised COM
  // as a multithreaded apartment here — fall back to WM_DROPFILES.
  void setupFileDrop() {
    if (SUCCEEDED(OleInitialize(nullptr))) {
      oleInited_ = true;
      auto *t = new liteui_drop::OleDropTarget(
          makeDropHooks(), [this](POINTL p, float &x, float &y) {
            POINT pt{p.x, p.y};
            ScreenToClient(hwnd_, &pt);
            x = toLogical(static_cast<float>(pt.x));
            y = toLogical(static_cast<float>(pt.y));
          });
      if (SUCCEEDED(RegisterDragDrop(hwnd_, t))) {
        oleDrop_ = t; // RegisterDragDrop holds its own reference too
        return;
      }
      t->Release();
    }
    DragAcceptFiles(hwnd_, TRUE);
    legacyDrop_ = true;
    // An elevated process only receives these messages from a lower-integrity
    // sender (Explorer) once allowed. (This does not help the OLE path.)
    using FilterFn = BOOL(WINAPI *)(HWND, UINT, DWORD, void *);
    if (HMODULE u = GetModuleHandleW(L"user32.dll")) {
      auto *fn = reinterpret_cast<FilterFn>(
          reinterpret_cast<void *>(GetProcAddress(u, "ChangeWindowMessageFilterEx")));
      if (fn)
        for (const UINT m : {static_cast<UINT>(WM_DROPFILES),
                             static_cast<UINT>(WM_COPYDATA), 0x0049u})
          fn(hwnd_, m, 1 /* MSGFLT_ALLOW */, nullptr);
    }
  }
  // Idempotent; runs on WM_DESTROY and again from the destructor.
  void teardownFileDrop() {
    if (hwnd_ && oleDrop_)
      RevokeDragDrop(hwnd_);
    if (oleDrop_) {
      oleDrop_->Release();
      oleDrop_ = nullptr;
    }
    if (hwnd_ && legacyDrop_)
      DragAcceptFiles(hwnd_, FALSE);
    legacyDrop_ = false;
    if (oleInited_) {
      OleUninitialize();
      oleInited_ = false;
    }
  }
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
  bool dispatchKeyDown(KeyEvent e) {
    for (auto &sc : shortcuts_) {
      if (sc.key == e.key && sc.mods == e.mods) {
        if (sc.fn)
          sc.fn();
        pollAndRelayout();
        return true;
      }
    }
    if (focusedView_ && focusedView_->onKeyDown) {
      focusedView_->onKeyDown(e);
      pollAndRelayout();
      return true;
    }
    return false;
  }

  bool dispatchKeyUp(KeyEvent e) {
    if (focusedView_ && focusedView_->onKeyUp) {
      focusedView_->onKeyUp(e);
      pollAndRelayout();
      return true;
    }
    return false;
  }

  bool dispatchTextInput(uint32_t codepoint) {
    if (focusedView_ && focusedView_->onTextInput) {
      focusedView_->onTextInput(codepoint);
      pollAndRelayout();
      return true;
    }
    return false;
  }

  // A PointerEvent for the router from a window-space position. Timestamp is
  // stamped by the router; modifiers come from the backend's key state.
  PointerEvent makePointerEvent(float x, float y,
                                MouseButton btn = MouseButton::None) const {
    PointerEvent e;
    e.windowX = e.x = x;
    e.windowY = e.y = y;
    e.button = btn;
    e.mods = modifiers();
    e.type = PointerType::Mouse;
    return e;
  }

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
  bool feedPointer(const PointerFrame &f) {
    using liteui_pointer::kMousePointerId;
    if (f.id == kMousePointerId)
      return false; // the mouse has its own entry points
    PointerEvent base;
    base.pointerId = f.id;
    base.type = f.type;
    base.isPrimary = f.primary;
    base.windowX = base.x = f.x;
    base.windowY = base.y = f.y;
    base.mods = modifiers();
    base.pressure = f.pressure;
    base.tiltX = f.tiltX;
    base.tiltY = f.tiltY;
    base.twist = f.twist;
    base.eraser = f.eraser;
    base.timeMs = f.timeMs;

    bool changed = false;
    uint8_t &fed = fedButtons_[f.id];

    if (!f.samples.empty()) {
      PointerEvent m = base;
      m.coalesced = f.samples;
      if (updateScrollDrag(f.x, f.y, f.id))
        changed = true;
      if (ptrRouter_.move(m))
        changed = true;
      if (f.type == PointerType::Pen && hasRoot_) { // a pen hovers like a mouse
        bool needPoll = false;
        if (ptrRouter_.hover(m, &needPoll))
          changed = true;
        if (needPoll) {
          pollAndRelayout();
          changed = true;
        }
      }
    }

    for (int i = 0; i < 3; ++i) { // releases first, then presses
      const uint8_t bit = static_cast<uint8_t>(1u << i);
      if (!(fed & bit) || (f.buttons & bit))
        continue;
      fed &= static_cast<uint8_t>(~bit);
      PointerEvent u = base;
      u.button = static_cast<MouseButton>(i);
      u.coalesced = {};
      bool panConsumed = false;
      if (u.button == MouseButton::Left) {
        panConsumed = scrollDrag_.mode == DragMode::ContentPan &&
                      scrollDrag_.moved && scrollOwner_ == f.id;
        if (endScrollPress(f.x, f.y, &u))
          changed = true;
      } else if (ptrRouter_.up(u)) {
        changed = true;
      }
      // A pan swallowed the release (the router never saw an up): end the
      // pointer's press state the way a cancelled press ends.
      if (panConsumed) {
        ptrRouter_.cancelPointer(f.id);
        changed = true;
      }
    }
    for (int i = 0; i < 3; ++i) {
      const uint8_t bit = static_cast<uint8_t>(1u << i);
      if ((fed & bit) || !(f.buttons & bit))
        continue;
      fed |= bit;
      PointerEvent d = base;
      d.button = static_cast<MouseButton>(i);
      d.coalesced = {};
      if (d.button == MouseButton::Left && beginScrollPress(f.x, f.y, f.id)) {
        changed = true; // a scrollbar grab / track click owns this press
        continue;
      }
      ptrRouter_.down(d);
      changed = true;
    }
    if (f.type == PointerType::Touch && fed == 0)
      fedButtons_.erase(f.id); // a finger's record ends when it lifts
    return changed;
  }

  // The system took pointer `id` away (compositor gesture, lost capture):
  // onPointerCancel, and the pointer is forgotten.
  bool cancelPointerInput(uint32_t id) {
    ptrRouter_.cancelPointer(id);
    if (scrollDrag_.mode != DragMode::None && scrollOwner_ == id)
      scrollDrag_ = {};
    fedButtons_.erase(id);
    return true;
  }

  // A pen left the tablet's range: cancels a press still in flight, drops its
  // state, and un-hovers (the mouse's hover, if it's in the window, is
  // restored by refreshMouseHover()).
  bool penLeftRange(uint32_t id) {
    auto it = fedButtons_.find(id);
    if (it != fedButtons_.end() && it->second != 0)
      cancelPointerInput(id);
    ptrRouter_.forget(id);
    fedButtons_.erase(id);
    bool changed = false;
    if (hasRoot_) {
      bool needPoll = false;
      changed = refreshMouseHover(&needPoll);
      if (needPoll) {
        pollAndRelayout();
        changed = true;
      }
    }
    return changed;
  }

  // A backend's 32-bit millisecond event time (it wraps every ~49 days) as
  // the 64-bit monotonic milliseconds PointerEvent::timeMs uses. Assumes the
  // backend's clock is the same one the steady clock reads (true for
  // compositors and for Windows' tick count modulo 2^32); if it isn't, times
  // are still monotonic and correctly spaced, just on an arbitrary epoch.
  static uint64_t widenMs32(uint32_t t) {
    const uint64_t now = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
    uint64_t cand = (now & ~0xFFFFFFFFull) | t;
    if (cand > now + (1ull << 31))
      cand -= (1ull << 32);
    else if (cand + (1ull << 31) < now)
      cand += (1ull << 32);
    return cand;
  }

  // Wheel / trackpad scroll at (x, y); dx/dy in pixels (+dy = scroll down,
  // +dx = right — each backend converts to that). Runs onWheel (bubbling),
  // then, unless a handler called stopPropagation(), the built-in overflow
  // scrolling. Returns true if anything changed (caller should repaint).
  bool dispatchWheel(float x, float y, float dx, float dy,
                     bool precise = false) {
    WheelEvent e;
    e.windowX = e.x = x;
    e.windowY = e.y = y;
    e.dx = dx;
    e.dy = dy;
    e.precise = precise;
    e.mods = modifiers();
    bool changed = ptrRouter_.wheel(e);
    if (!e.propagationStopped() && applyWheelScroll(x, y, dx, dy))
      changed = true;
    return changed;
  }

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
  static UINT dpiForWindow(HWND h) {
    using Fn = UINT(WINAPI *)(HWND);
    static Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void *>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    if (fn && h) {
      UINT d = fn(h);
      if (d)
        return d;
    }
    HDC dc = GetDC(nullptr); // system DPI (primary monitor once DPI-aware)
    int d = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc)
      ReleaseDC(nullptr, dc);
    return d > 0 ? static_cast<UINT>(d) : 96u;
  }

  // Opts the process into per-monitor-v2 awareness so Windows stops
  // bitmap-stretching the window. Must run before the first window exists.
  // A manifest or an earlier call that already fixed the awareness makes
  // this fail harmlessly. Define LITEUI_NO_DPI_AWARENESS to manage it
  // yourself (manifest, or SetProcessDpiAwarenessContext in main()).
  static void enablePerMonitorDpiAwareness() {
#if !defined(LITEUI_NO_DPI_AWARENESS)
    using Fn = BOOL(WINAPI *)(HANDLE);
    static Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void *>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"),
                       "SetProcessDpiAwarenessContext")));
    if (fn) // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
      fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));
#endif
  }

  // Re-derives everything physical after scale_ changed (WM_DPICHANGED).
  // Canvas textures are sized in device pixels, so they are dropped here and
  // rebuilt (and repainted) on demand by the next paint.
  void applyScale() {
    applyDpi();
    if (hasRoot_)
      root_.freeTextResources();
    if (scaleChanged_)
      scaleChanged_(); // the app re-derives its scale-dependent state
    RECT rc;
    if (hwnd_ && GetClientRect(hwnd_, &rc)) {
      const int pw = std::max<LONG>(1, rc.right - rc.left);
      const int ph = std::max<LONG>(1, rc.bottom - rc.top);
      width_ = static_cast<int>(std::ceil(pw / scale_));
      height_ = static_cast<int>(std::ceil(ph / scale_));
      resizeBackBuffer(static_cast<UINT>(pw), static_cast<UINT>(ph));
      if (deviceLost_)
        releaseDeviceResources(); // rebuilt by the next WM_PAINT
    }
    relayout();
    pollAndRelayout();
  }

  void applyDpi() {
    if (renderTarget_)
      renderTarget_->SetDpi(dpi(), dpi());
    if (canvasDc_)
      canvasDc_->SetDpi(dpi(), dpi());
  }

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
  HRESULT createBackBufferTarget() {
    IDXGISurface *surface = nullptr;
    HRESULT hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface));
    if (FAILED(hr))
      return hr;
    // The swap chain is in device pixels; the bitmap's dpi (96 * scale_)
    // makes one Direct2D unit one LOGICAL unit, so layout coordinates are
    // used as-is and land on the physical-resolution buffer.
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        dpi(), dpi());
    hr = renderTarget_->CreateBitmapFromDxgiSurface(surface, &props,
                                                    &backBuffer_);
    surface->Release();
    if (SUCCEEDED(hr)) {
      renderTarget_->SetTarget(backBuffer_);
      renderTarget_->SetDpi(dpi(), dpi()); // SetTarget may adopt the bitmap's
    }
    return hr;
  }

  HRESULT createDeviceResources() {
    // BGRA support is required for Direct2D interop. Try the GPU first,
    // fall back to WARP (Microsoft's software rasterizer) so the library
    // still runs on a machine without a usable GPU/driver.
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0,
                                        D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = E_FAIL;
    const D3D_DRIVER_TYPE types[] = {D3D_DRIVER_TYPE_HARDWARE,
                                     D3D_DRIVER_TYPE_WARP};
    for (D3D_DRIVER_TYPE type : types) {
      hr = D3D11CreateDevice(nullptr, type, nullptr,
                             D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                             ARRAYSIZE(levels), D3D11_SDK_VERSION,
                             &d3dDevice_, nullptr, nullptr);
      if (SUCCEEDED(hr))
        break;
    }
    if (FAILED(hr))
      return hr;

    IDXGIDevice *dxgiDevice = nullptr;
    IDXGIAdapter *adapter = nullptr;
    IDXGIFactory2 *dxgiFactory = nullptr;
    hr = d3dDevice_->QueryInterface(IID_PPV_ARGS(&dxgiDevice));
    if (SUCCEEDED(hr))
      hr = d2dFactory_->CreateDevice(dxgiDevice, &d2dDevice_);
    if (SUCCEEDED(hr))
      hr = d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
                                           &renderTarget_);
    if (SUCCEEDED(hr))
      hr = d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
                                           &canvasDc_);
    if (SUCCEEDED(hr))
      hr = dxgiDevice->GetAdapter(&adapter);
    if (SUCCEEDED(hr))
      hr = adapter->GetParent(IID_PPV_ARGS(&dxgiFactory));
    if (SUCCEEDED(hr)) {
      RECT rc;
      GetClientRect(hwnd_, &rc);
      DXGI_SWAP_CHAIN_DESC1 desc = {};
      desc.Width = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
      desc.Height = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));
      desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      desc.SampleDesc.Count = 1;
      desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      desc.BufferCount = 2;
      desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
      desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      desc.Scaling = DXGI_SCALING_STRETCH;
      hr = dxgiFactory->CreateSwapChainForHwnd(d3dDevice_, hwnd_, &desc,
                                               nullptr, nullptr, &swapChain_);
      if (SUCCEEDED(hr))
        dxgiFactory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
    }
    releaseCom(dxgiFactory);
    releaseCom(adapter);
    releaseCom(dxgiDevice);
    if (FAILED(hr))
      return hr;
    applyDpi();
    return createBackBufferTarget();
  }

  // Drops every device-dependent object, including each Canvas node's GPU
  // texture (the tree is walked via freeTextResources; canvases rebuild and
  // repaint themselves on demand because their texture pointer is null).
  // Also the destructor's teardown path. Safe to call repeatedly.
  void releaseDeviceResources() {
    d2dTextures_.clear(); // bitmaps die with the device; rebuilt on demand
    if (hasRoot_)
      root_.freeTextResources();
    if (renderTarget_)
      renderTarget_->SetTarget(nullptr);
    if (canvasDc_)
      canvasDc_->SetTarget(nullptr);
    releaseCom(backBuffer_);
    releaseCom(canvasDc_);
    releaseCom(renderTarget_);
    releaseCom(swapChain_);
    releaseCom(d2dDevice_);
    releaseCom(d3dDevice_);
    deviceLost_ = false;
  }

  // Lazily (re)creates the whole device stack against hwnd_'s current
  // client size. A no-op once it exists; WM_SIZE resizes the swap chain
  // instead of tearing anything down, so this only really runs at startup
  // and after a device loss.
  void ensureRenderTarget() {
    if (renderTarget_)
      return;
    if (FAILED(createDeviceResources())) {
      releaseDeviceResources();
      throw std::runtime_error("Direct3D 11 / Direct2D device creation failed");
    }
  }

  // Swap-chain buffers can only be resized once nothing references them,
  // so drop the Direct2D wrapper first and re-wrap afterwards.
  void resizeBackBuffer(UINT w, UINT h) {
    if (!swapChain_ || !renderTarget_)
      return;
    renderTarget_->SetTarget(nullptr);
    releaseCom(backBuffer_);
    HRESULT hr = swapChain_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
    if (SUCCEEDED(hr))
      hr = createBackBufferTarget();
    if (FAILED(hr))
      deviceLost_ = true;
  }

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
                   Color c) {
    ID2D1SolidColorBrush *brush = nullptr;
    rt->CreateSolidColorBrush(toD2DColor(c), &brush);
    if (brush) {
      rt->FillRectangle(D2D1::RectF(snapPx(x), snapPx(y), snapPx(x + w),
                                    snapPx(y + h)),
                        brush);
      brush->Release();
    }
  }

  // The Win32 window procedure: Windows calls this for every message sent to
  // hwnd.
  // Win32 resource for a Style::cursor value. Windows has no stock "grab"
  // cursors or zoom cursors: Grab/Grabbing use the hand / four-way arrow, and
  // ZoomIn/ZoomOut fall back to the crosshair.
  static LPCTSTR cursorResource(Cursor c) {
    switch (c) {
    case Cursor::Pointer:
    case Cursor::Grab:
      return IDC_HAND;
    case Cursor::Text:
      return IDC_IBEAM;
    case Cursor::Crosshair:
    case Cursor::ZoomIn:
    case Cursor::ZoomOut:
      return IDC_CROSS;
    case Cursor::Move:
    case Cursor::Grabbing:
      return IDC_SIZEALL;
    case Cursor::NotAllowed:
      return IDC_NO;
    case Cursor::Wait:
      return IDC_WAIT;
    case Cursor::Progress:
      return IDC_APPSTARTING;
    case Cursor::Help:
      return IDC_HELP;
    case Cursor::ResizeEW:
      return IDC_SIZEWE;
    case Cursor::ResizeNS:
      return IDC_SIZENS;
    case Cursor::ResizeNESW:
      return IDC_SIZENESW;
    case Cursor::ResizeNWSE:
      return IDC_SIZENWSE;
    default:
      return IDC_ARROW;
    }
  }

  // The cursor to show with the pointer at client (x, y); null hides it.
  HCURSOR cursorHandleAt(float x, float y) {
    Cursor c = ptrRouter_.cursorAt(x, y);
    return c == Cursor::None ? nullptr : LoadCursor(nullptr, cursorResource(c));
  }

  // Applies the right cursor right now, without waiting for the next mouse
  // message — after a press/release/cancel changes capture, or a relayout
  // puts a different view under a stationary pointer. WM_SETCURSOR covers
  // ordinary motion.
  void refreshCursor() {
    if (!hwnd_)
      return;
    POINT pt;
    if (!GetCursorPos(&pt))
      return;
    const bool captured = GetCapture() == hwnd_;
    if (!captured && WindowFromPoint(pt) != hwnd_)
      return;
    ScreenToClient(hwnd_, &pt);
    RECT rc;
    GetClientRect(hwnd_, &rc);
    if (!captured && !PtInRect(&rc, pt))
      return; // over the titlebar/border: leave it to Windows
    SetCursor(cursorHandleAt(toLogical(static_cast<float>(pt.x)),
                             toLogical(static_cast<float>(pt.y))));
  }

  // ---- Pen and touch (WM_POINTER*, Windows 8+) ---------------------------------
  // Pen and finger input arrives as WM_POINTERDOWN/UPDATE/UP. We handle those
  // two pointer types ourselves and return 0, which also stops Windows from
  // promoting them to fake mouse messages; mouse and touchpad pointers are
  // passed to DefWindowProc, which promotes them to the WM_MOUSE* messages the
  // rest of this file already handles.

  // Hover of the mouse (so a pen leaving range doesn't leave a stale hover):
  // re-derive it from where the mouse is, or un-hover everything if it isn't
  // over the client area.
  bool refreshMouseHover(bool *needPoll) {
    float x = -1e6f, y = -1e6f;
    POINT pt;
    RECT rc;
    if (hwnd_ && GetCursorPos(&pt) && ScreenToClient(hwnd_, &pt) &&
        GetClientRect(hwnd_, &rc) && PtInRect(&rc, pt)) {
      x = toLogical(static_cast<float>(pt.x));
      y = toLogical(static_cast<float>(pt.y));
    }
    return updateHoverAt(x, y, needPoll);
  }

  // Returns true if the message was a pen or finger and has been handled.
  bool handleWinPointer(UINT msg, WPARAM wp) {
    if (!hwnd_)
      return false;
    const UINT32 wid = GET_POINTERID_WPARAM(wp);
    POINTER_INPUT_TYPE type;
    if (!GetPointerType(wid, &type) || (type != PT_PEN && type != PT_TOUCH))
      return false;

    auto clientPos = [this](const POINTER_INFO &pi, float &x, float &y) {
      POINT p = pi.ptPixelLocation; // device pixels, screen space
      ScreenToClient(hwnd_, &p);
      x = toLogical(static_cast<float>(p.x));
      y = toLogical(static_cast<float>(p.y));
    };
    PointerFrame f;
    std::vector<PointerSample> samples;

    if (type == PT_PEN) {
      POINTER_PEN_INFO pen;
      if (!GetPointerPenInfo(wid, &pen))
        return false;
      f.id = kPenIdBase + wid;
      f.type = PointerType::Pen;
      // One PointerSample from a POINTER_PEN_INFO.
      auto sampleOf = [&](const POINTER_PEN_INFO &pi) {
        PointerSample sm;
        clientPos(pi.pointerInfo, sm.x, sm.y);
        const bool contact = (pi.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT) != 0;
        sm.pressure = (pi.penMask & PEN_MASK_PRESSURE)
                          ? static_cast<float>(pi.pressure) / 1024.0f // 0..1024
                          : (contact ? 0.5f : 0.0f);
        if (pi.penMask & PEN_MASK_TILT_X)
          sm.tiltX = static_cast<float>(pi.tiltX); // degrees, -90..90
        if (pi.penMask & PEN_MASK_TILT_Y)
          sm.tiltY = static_cast<float>(pi.tiltY);
        if (pi.penMask & PEN_MASK_ROTATION)
          sm.twist = static_cast<float>(pi.rotation); // degrees, 0..359
        sm.timeMs = pi.pointerInfo.dwTime ? widenMs32(pi.pointerInfo.dwTime) : 0;
        return sm;
      };
      // Every sample since the last message, oldest first (the history call
      // returns newest first and includes the current one).
      if (msg == WM_POINTERUPDATE) {
        UINT32 count = 0;
        if (GetPointerPenInfoHistory(wid, &count, nullptr) && count > 1) {
          std::vector<POINTER_PEN_INFO> hist(count);
          if (GetPointerPenInfoHistory(wid, &count, hist.data()))
            for (UINT32 i = count; i-- > 0;)
              samples.push_back(sampleOf(hist[i]));
        }
        if (samples.empty())
          samples.push_back(sampleOf(pen));
      }
      const PointerSample cur = sampleOf(pen);
      f.x = cur.x;
      f.y = cur.y;
      f.pressure = cur.pressure;
      f.tiltX = cur.tiltX;
      f.tiltY = cur.tiltY;
      f.twist = cur.twist;
      f.timeMs = cur.timeMs;
      f.eraser = (pen.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED)) != 0;
      // msg == WM_POINTERUP has no INCONTACT, so the tip comes off here.
      if (pen.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT)
        f.buttons |= buttonBit(MouseButton::Left);
      if (pen.penFlags & PEN_FLAG_BARREL)
        f.buttons |= buttonBit(MouseButton::Right);
    } else {
      POINTER_TOUCH_INFO touch;
      if (!GetPointerTouchInfo(wid, &touch))
        return false;
      f.id = kTouchIdBase + wid;
      f.type = PointerType::Touch;
      f.primary = (touch.pointerInfo.pointerFlags & POINTER_FLAG_PRIMARY) != 0;
      auto sampleOf = [&](const POINTER_TOUCH_INFO &ti) {
        PointerSample sm;
        clientPos(ti.pointerInfo, sm.x, sm.y);
        sm.pressure = (ti.touchMask & TOUCH_MASK_PRESSURE)
                          ? static_cast<float>(ti.pressure) / 1024.0f
                          : 0.5f;
        sm.timeMs = ti.pointerInfo.dwTime ? widenMs32(ti.pointerInfo.dwTime) : 0;
        return sm;
      };
      // No stray move on the down or up itself; those carry the position.
      if (msg == WM_POINTERUPDATE) {
        UINT32 count = 0;
        if (GetPointerTouchInfoHistory(wid, &count, nullptr) && count > 1) {
          std::vector<POINTER_TOUCH_INFO> hist(count);
          if (GetPointerTouchInfoHistory(wid, &count, hist.data()))
            for (UINT32 i = count; i-- > 0;)
              samples.push_back(sampleOf(hist[i]));
        }
        if (samples.empty())
          samples.push_back(sampleOf(touch));
      }
      const PointerSample cur = sampleOf(touch);
      f.x = cur.x;
      f.y = cur.y;
      f.pressure = cur.pressure;
      f.timeMs = cur.timeMs;
      if (touch.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT)
        f.buttons |= buttonBit(MouseButton::Left);
    }
    f.samples = samples;
    if (feedPointer(f))
      InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
  }

  // A pen left range (WM_POINTERLEAVE) or any pointer lost its capture
  // (WM_POINTERCAPTURECHANGED). Both ids are tried because the pointer type
  // can no longer be queried at this point.
  void winPointerGone(UINT msg, UINT32 wid) {
    bool changed = false;
    const uint32_t penId = kPenIdBase + wid, touchId = kTouchIdBase + wid;
    if (msg == WM_POINTERLEAVE) {
      if (ptrRouter_.knows(penId))
        changed = penLeftRange(penId);
    } else {
      if (ptrRouter_.knows(touchId))
        changed |= cancelPointerInput(touchId);
      if (ptrRouter_.knows(penId))
        changed |= cancelPointerInput(penId);
    }
    if (changed && hwnd_)
      InvalidateRect(hwnd_, nullptr, FALSE);
  }

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // Will hold the LiteUI instance associated with this hwnd, if any.
    LiteUIImpl *self = nullptr;

    // WM_NCCREATE arrives before any other message and carries the creation
    // parameters.
    if (msg == WM_NCCREATE) {
      // WM_NCCREATE is the very first message a window receives, sent
      // during CreateWindowExW itself, before the window is usable.
      // Reinterpret the message's lParam as the CREATESTRUCTW Windows built for
      // us.
      auto cs = reinterpret_cast<CREATESTRUCTW *>(lp);
      // Recover the `this` pointer we passed as the lpParam argument to
      // CreateWindowExW.
      self = static_cast<LiteUIImpl *>(cs->lpCreateParams);
      // Stash that pointer in the window's user-data slot so future messages
      // can retrieve it.
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    // For every other message, the pointer was already stored by the
    // WM_NCCREATE branch above.
    else {
      // Fetch the previously stored `this` pointer back out of the window's
      // user-data slot.
      self = reinterpret_cast<LiteUIImpl *>(
          GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    // Dispatch on the specific message type.
    switch (msg) {
    // Repaint request: paint everything into the off-screen back buffer,
    // then blit it to the screen in a single BitBlt — see memDC_'s comment
    // for why (this is the actual flicker fix).
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(hwnd, &ps);
      bool recreate = false;
      if (self) {
        self->ensureRenderTarget();
        self->renderTarget_->BeginDraw();
        self->renderTarget_->Clear(toD2DColor(self->windowBg_));
        self->paintRoot(self->renderTarget_);
        HRESULT hr = self->renderTarget_->EndDraw();
        // Hand the finished frame to the display (vsync'd). Skipped when
        // drawing already failed or a canvas reported device loss.
        if (SUCCEEDED(hr) && !self->deviceLost_)
          hr = self->swapChain_->Present(1, 0);
        // The GPU/driver went away (reset, removal, TDR): drop every device
        // object — canvas textures included — and rebuild on the next
        // paint, which we request below once EndPaint has run.
        if (self->deviceLost_ || hr == D2DERR_RECREATE_TARGET ||
            hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
          self->releaseDeviceResources();
          recreate = true;
        }
      }
      EndPaint(hwnd, &ps);
      if (recreate)
        InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    // Tells Windows we're handling the background ourselves (see
    // WM_PAINT), so it should skip its own default erase-to-brush pass —
    // that default erase is what caused a visible white/gray flash right
    // before every repaint.
    case WM_ERASEBKGND:
      return 1;

      // Left mouse button pressed: first give scrollbars/scrollable content a
      // chance to claim the press (beginScrollPress) — a thumb grab or track
      // click consumes it entirely; a press over plain scrollable content
      // arms a possible pan but still falls through to the ordinary
      // beginPress() below, since a small movement should still resolve as a
      // click (see updateScrollDrag/endScrollPress). Capture the mouse so we
      // still get the matching WM_MOUSEMOVE/WM_LBUTTONUP even if the cursor
      // leaves the window before the button is released.
    case WM_LBUTTONDOWN: {
      if (self) {
        self->moveRequested_ =
            false; // only honor a request made during THIS press
        float x = self->mouseX(lp);
        float y = self->mouseY(lp);
        if (!self->beginScrollPress(x, y))
          self->beginPress(x, y);

        if (self->moveRequested_) {
          self->moveRequested_ = false;
          // Hand the mouse to
          // Windows' own move loop, WITHOUT calling SetCapture first. The
          // cursor position goes in lParam so the drag starts exactly where
          // the user pressed. This call blocks until the button is released.
          POINT pt;
          GetCursorPos(&pt);
          SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION,
                       MAKELPARAM(pt.x, pt.y));

          // The OS loop swallowed the release, so drop our pending press
          // instead of leaving it dangling.
          self->cancelPress(MouseButton::Left);
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }

        SetCapture(hwnd);
        if (self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      return 0;
    }

    case WM_POINTERDOWN:
    case WM_POINTERUPDATE:
    case WM_POINTERUP: {
      if (self && self->handleWinPointer(msg, wp))
        return 0; // pen/finger handled here: no mouse promotion
      return DefWindowProcW(hwnd, msg, wp, lp); // mouse/touchpad: promote
    }
    case WM_POINTERLEAVE:
    case WM_POINTERCAPTURECHANGED: {
      if (self)
        self->winPointerGone(msg, GET_POINTERID_WPARAM(wp));
      return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // Windows asks for the cursor on every mouse move. Inside the client area
    // we answer from Style::cursor; elsewhere (borders, titlebar) the default
    // handling picks the resize/arrow cursor.
    case WM_SETCURSOR: {
      if (self && LOWORD(lp) == HTCLIENT) {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        SetCursor(self->cursorHandleAt(
            self->toLogical(static_cast<float>(pt.x)),
            self->toLogical(static_cast<float>(pt.y))));
        return TRUE;
      }
      return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // Pointer moved with a button held: advances an in-progress scrollbar
    // drag or content pan. No-op (returns false) if neither is active, so
    // this costs nothing on ordinary hover.
    case WM_MOUSEMOVE: {
      if (self) {
        float x = self->mouseX(lp);
        float y = self->mouseY(lp);
        bool changed = self->updateScrollDrag(x, y);
        if (self->dispatchPointerMove(x, y))
          changed = true;
        bool needPoll = false;
        if (self->hasRoot_ && self->updateHoverAt(x, y, &needPoll))
          changed = true;
        if (needPoll) {
          self->pollAndRelayout(); // a hover handler changed app state
          changed = true;
        }
        if (changed && self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      return 0;
    }

    // Left mouse button released: resolve the pending press against
    // whatever's under the cursor now, firing onClick only if it matches
    // the original press target (endScrollPress handles the scroll-drag
    // side of this and defers to endPress() when a pan never actually
    // moved, i.e. it was really just a click).
    case WM_LBUTTONUP: {
      if (self) {
        float x = self->mouseX(lp);
        float y = self->mouseY(lp);
        if (self->endScrollPress(x, y) && self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      ReleaseCapture();
      return 0;
    }

    // Middle/right buttons don't interact with scrollbars — that's a
    // left-drag convention — so these go straight through the ordinary
    // press/click path.
    case WM_MBUTTONDOWN: {
      if (self) {
        float x = self->mouseX(lp);
        float y = self->mouseY(lp);
        self->beginPress(x, y, MouseButton::Middle);
        SetCapture(hwnd);
        if (self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      return 0;
    }

    case WM_MBUTTONUP: {
      if (self) {
        float x = self->mouseX(lp);
        float y = self->mouseY(lp);
        if (self->endPress(x, y, MouseButton::Middle) && self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      ReleaseCapture();
      return 0;
    }

    case WM_RBUTTONDOWN: {
      if (self) {
        float x = self->mouseX(lp);
        float y = self->mouseY(lp);
        self->beginPress(x, y, MouseButton::Right);
        SetCapture(hwnd);
        if (self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      return 0;
    }

    case WM_RBUTTONUP: {
      if (self) {
        float x = self->mouseX(lp);
        float y = self->mouseY(lp);
        if (self->endPress(x, y, MouseButton::Right) && self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      ReleaseCapture();
      return 0;
    }

    // Vertical mouse-wheel rotation. WM_MOUSEWHEEL's cursor coordinates are
    // in *screen* space (unlike every other mouse message here, which are
    // client-space) — ScreenToClient converts before hit-testing. One
    // notch (WHEEL_DELTA = 120) scrolls a fixed 40px step; larger/precision
    // wheels report multiples/fractions of that.
    case WM_MOUSEWHEEL: {
      if (self) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        float notches =
            static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
        // Wheel-up (positive notches) should scroll content up, i.e.
        // decrease scrollY — hence the negation. A delta that isn't a whole
        // number of notches comes from a precision touchpad/wheel.
        bool precise = std::fmod(std::abs(notches), 1.0f) != 0.0f;
        bool changed = self->dispatchWheel(
            self->toLogical(static_cast<float>(pt.x)),
            self->toLogical(static_cast<float>(pt.y)), 0.0f,
                                           -notches * 40.0f, precise);
        if (changed && self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      return 0;
    }

    // Horizontal mouse-wheel rotation (tilt-wheel or shift+wheel on most
    // drivers). Same coordinate/notch handling as WM_MOUSEWHEEL, but
    // positive notches scroll right, so no negation here.
    case WM_MOUSEHWHEEL: {
      if (self) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        float notches =
            static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
        bool precise = std::fmod(std::abs(notches), 1.0f) != 0.0f;
        if (self->dispatchWheel(self->toLogical(static_cast<float>(pt.x)),
                                self->toLogical(static_cast<float>(pt.y)),
                                notches * 40.0f,
                                0.0f, precise) &&
            self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      return 0;
    }

    // Capture was taken away from us mid-press (e.g. alt-tab, a system
    // dialog popping up) — the click/drag can't complete normally, so drop
    // both the pending click and any in-progress scroll drag rather than
    // let a later, unrelated event resolve them.
    case WM_CAPTURECHANGED:
      if (self) {
        self->cancelAllPresses(); // onPointerCancel
        self->scrollDrag_ = {};
      }
      return 0;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
      if (self) {
        KeyEvent e{vkToKey(wp), currentModifiers()};
        if (self->dispatchKeyDown(e) && self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      // Fall through to DefWindowProcW so system accelerators (Alt+F4
      // etc.) still work; we're not fully intercepting the message.
      return DefWindowProcW(hwnd, msg, wp, lp);
    }

    case WM_KEYUP:
    case WM_SYSKEYUP: {
      if (self) {
        KeyEvent e{vkToKey(wp), currentModifiers()};
        if (self->dispatchKeyUp(e) && self->hwnd_)
          InvalidateRect(self->hwnd_, nullptr, FALSE);
      }
      return 0;
    }

    // WM_CHAR gives already-composed text as UTF-16 code units — handle
    // surrogate pairs since anything outside the BMP (emoji, etc.) arrives
    // as a high/low surrogate pair across two messages.
    case WM_CHAR: {
      if (self) {
        uint32_t cu = static_cast<uint32_t>(wp);
        static uint32_t pendingHighSurrogate = 0;
        if (cu >= 0xD800 && cu <= 0xDBFF) {
          pendingHighSurrogate = cu;
        } else if (cu >= 0xDC00 && cu <= 0xDFFF && pendingHighSurrogate) {
          uint32_t cp =
              0x10000 + ((pendingHighSurrogate - 0xD800) << 10) + (cu - 0xDC00);
          pendingHighSurrogate = 0;
          if (self->dispatchTextInput(cp) && self->hwnd_)
            InvalidateRect(self->hwnd_, nullptr, FALSE);
        } else if (cu >= 0x20 || cu == '\t') { // skip raw control chars
          pendingHighSurrogate = 0;
          if (self->dispatchTextInput(cu) && self->hwnd_)
            InvalidateRect(self->hwnd_, nullptr, FALSE);
        }
      }
      return 0;
    }

    // Window lost OS-level focus entirely (alt-tab, clicking another app)
    // — blur our own focused view so a background window doesn't keep
    // silently eating keystrokes meant for something else.
    case WM_KILLFOCUS:
      if (self) {
        self->setFocus(nullptr);
      }
      return 0;

      // Frameless window: the whole window rectangle is client area, so the
      // WS_THICKFRAME border contributes no visible (or non-client) pixels.
    case WM_NCCALCSIZE:
      if (self && self->hideTitlebar_ && wp)
        return 0;
      break;

      // Frameless window: report the outer kResizeBorder pixels as resize
      // handles (Windows then runs the sizing loop and shows the cursor);
      // everything else is client, so the app's own top bar gets normal
      // pointer events and starts moves via requestMove().
    case WM_NCHITTEST: {
      if (self && self->hideTitlebar_ && !IsZoomed(hwnd)) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT wr;
        GetWindowRect(hwnd, &wr);
        const int b = self->toPhysical(kResizeBorder);
        const bool l = pt.x < wr.left + b, r = pt.x >= wr.right - b;
        const bool t = pt.y < wr.top + b, bt = pt.y >= wr.bottom - b;
        if (t && l) return HTTOPLEFT;
        if (t && r) return HTTOPRIGHT;
        if (bt && l) return HTBOTTOMLEFT;
        if (bt && r) return HTBOTTOMRIGHT;
        if (l) return HTLEFT;
        if (r) return HTRIGHT;
        if (t) return HTTOP;
        if (bt) return HTBOTTOM;
      }
      return DefWindowProcW(hwnd, msg, wp, lp);
    }

      // Keeps a frameless window from covering the taskbar when maximized.
    case WM_GETMINMAXINFO: {
      if (self && self->hideTitlebar_) {
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
          auto *mmi = reinterpret_cast<MINMAXINFO *>(lp);
          mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
          mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
          mmi->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
          mmi->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
          return 0;
        }
      }
      break; // fall out to DefWindowProcW
    }

      // Window was resized (including maximize/restore/snap): update our
      // stored dimensions and re-run layout against the new size. GDI needs
      // no buffer reallocation (it paints straight into the window's DC), so
      // this is just relayout + repaint.
    case WM_SIZE: {
      if (wp == SIZE_MINIMIZED)
        return 0;
      if (self) {
        // lp is the client size in DEVICE pixels. width_/height_ are logical;
        // round up so layout always covers the whole client area.
        const int pw = LOWORD(lp), ph = HIWORD(lp);
        self->width_ = static_cast<int>(std::ceil(pw / self->scale_));
        self->height_ = static_cast<int>(std::ceil(ph / self->scale_));
        if (self->swapChain_) {
          self->resizeBackBuffer(static_cast<UINT>(std::max(1, pw)),
                                 static_cast<UINT>(std::max(1, ph)));
          if (self->deviceLost_)
            self->releaseDeviceResources(); // rebuilt by the next WM_PAINT
        }
        self->relayout();
        self->pollAndRelayout();
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }
    case kWakeMsg: {
      if (self) {
        // Clear the flag BEFORE running the handler: a wake() issued while
        // the handler runs must post a fresh message, not be swallowed.
        self->wakePending_.store(false);
        if (self->wakeHandler_)
          self->wakeHandler_();
        self->requestRepaint();
      }
      return 0;
    }
    case WM_TIMER: {
      if (self) {
        auto it = self->timers_.find(wp);
        if (it != self->timers_.end()) {
          it->second();
          self->requestRepaint();
        }
      }
      return 0;
    }
    // The window moved to a monitor with a different DPI, or the user changed
    // the display scale. HIWORD(wp) is the new DPI, lp the suggested window
    // rect (same logical size, new physical size). scale_ is updated BEFORE
    // SetWindowPos so the WM_SIZE it triggers already sees the new scale.
    case WM_DPICHANGED: {
      if (self) {
        const RECT *r = reinterpret_cast<const RECT *>(lp);
        self->scale_ = static_cast<float>(HIWORD(wp)) / 96.0f;
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left,
                     r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        self->applyScale();
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }
    case WM_CLOSE:
      if (self)
        self->handleCloseRequested();
      return 0;
    // Files dropped on the window — only arrives when the OLE drop target
    // could not be registered (see setupFileDrop); DragAcceptFiles is the
    // fallback, with no hover feedback.
    case WM_DROPFILES: {
      HDROP drop = reinterpret_cast<HDROP>(wp);
      if (self) {
        POINT pt{};
        DragQueryPoint(drop, &pt); // client coordinates, physical pixels
        std::vector<std::string> paths;
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
          const UINT len = DragQueryFileW(drop, i, nullptr, 0);
          std::wstring w(len, L'\0');
          if (len && DragQueryFileW(drop, i, w.data(), len + 1) == len)
            paths.push_back(liteui_drop::utf16ToUtf8(
                reinterpret_cast<const char16_t *>(w.data()), w.size()));
        }
        DragFinish(drop);
        if (!paths.empty())
          self->dropDisp_.drop(self->toLogical(static_cast<float>(pt.x)),
                               self->toLogical(static_cast<float>(pt.y)),
                               std::move(paths), {});
      } else {
        DragFinish(drop);
      }
      return 0;
    }
    // When the window is being destroyed...
    case WM_DESTROY:
      if (self)
        self->teardownFileDrop();
      // ...tell Windows to post a WM_QUIT message, which ends the GetMessage
      // loop in run().
      PostQuitMessage(0);
      // Indicate this message was fully handled.
      return 0;
    }
    // Any message not explicitly handled above falls through to Windows'
    // default behavior.
    return DefWindowProcW(hwnd, msg, wp, lp);
  }

  // Draws the layout tree (if any). Border-radius is handled natively by
  // D2D1_ROUNDED_RECT — no manual pixel math needed on this platform,
  // same as the old RoundRect approach, just anti-aliased for free.
  void paintRoot(ID2D1RenderTarget *rt) {
    if (hasRoot_) {
      paintView(rt, root_, ClipRect{});
      std::vector<AbsoluteEntry> absolutes;
      collectAbsolutes(root_, absolutes);
      sortAbsolutes(absolutes);
      for (const auto &e : absolutes)
        paintView(rt, *e.view, e.clip);
    }
  }

  // Draws v's vertical/horizontal scrollbar (whichever are currently
  // showing) using flat fills — same classic fixed track+thumb styling as
  // before, unclipped by the content clip beyond whatever `clip` already
  // restricts (a scrollbar always sits fully within its own view's box,
  // which is itself already visible or this function wouldn't have been
  // reached).
  void paintScrollbars(ID2D1RenderTarget *rt, const View &v) {
    // Auto-hide: painted only while hovered, or while this exact view's
    // thumb is mid-drag (so a fast drag that briefly outruns the pointer
    // doesn't make the bar vanish out from under it).
    if (v.style.scrollbarAutoHide && !v.computed.isHovered &&
        !((scrollDrag_.mode == DragMode::VThumb ||
           scrollDrag_.mode == DragMode::HThumb) &&
          scrollDrag_.target == &v))
      return;
    // Per-view override falls back to the window-wide default independently
    // for track and thumb (see Style::scrollTrackColor/scrollThumbColor).
    Color track = resolveDynamic(v.style.scrollTrackColor,
                                 v.computed.resolvedScrollTrackColor)
                      .value_or(scrollTrack_);
    Color thumb = resolveDynamic(v.style.scrollThumbColor,
                                 v.computed.resolvedScrollThumbColor)
                      .value_or(scrollThumb_);
    auto box = [&](const PixRect &r, Color c) {
      d2dFillRect(rt, r.x, r.y, r.w, r.h, c);
    };
    if (wantVBar(v)) {
      box(vTrackRect(v), track);
      box(vThumbRect(v), thumb);
    }
    if (wantHBar(v)) {
      box(hTrackRect(v), track);
      box(hThumbRect(v), thumb);
    }
    if (wantVBar(v) && wantHBar(v))
      d2dFillRect(rt, v.computed.x + v.computed.w - kScrollbarThickness,
                  v.computed.y + v.computed.h - kScrollbarThickness,
                  kScrollbarThickness, kScrollbarThickness, track);
  }

  // Rebuilds v.computed.textLayout if it's missing or was built for a
  // different final width — a resize/relayout can change how the text
  // wraps even with no string/style change. `v` is const here (called
  // from paintView), which is exactly why the cache fields are mutable.
  static void ensureTextLayout(const View &v) {
    const std::string &text = resolveDynamic(v.text, v.computed.resolvedText);
    float fontSize =
        resolveDynamic(v.textStyle.fontSize, v.computed.resolvedFontSize);
    FontWeight fontWeight =
        resolveDynamic(v.textStyle.fontWeight, v.computed.resolvedFontWeight);
    FontStyle fontStyleVal =
        resolveDynamic(v.textStyle.fontStyle, v.computed.resolvedFontStyle);
    if (v.computed.textLayout &&
        v.computed.textLayoutBuiltForWidth == v.computed.w &&
        v.computed.textLayoutBuiltForText == text &&
        v.computed.textLayoutBuiltForFontSize == fontSize &&
        v.computed.textLayoutBuiltForFontWeight == fontWeight &&
        v.computed.textLayoutBuiltForFontStyle == fontStyleVal)
      return;
    if (v.computed.textLayout) {
      v.computed.textLayout->Release();
      v.computed.textLayout = nullptr;
    }
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float innerW = std::max(0.0f, v.computed.w - pad.left - pad.right);
    float innerH = std::max(0.0f, v.computed.h - pad.top - pad.bottom);
    v.computed.textLayout = liteui_text::makeLayout(
        text, v.textStyle, fontSize, fontWeight, fontStyleVal, innerW, innerH);
    v.computed.textLayoutBuiltForWidth = v.computed.w;
    v.computed.textLayoutBuiltForText = text;
    v.computed.textLayoutBuiltForFontSize = fontSize;
    v.computed.textLayoutBuiltForFontWeight = fontWeight;
    v.computed.textLayoutBuiltForFontStyle = fontStyleVal;
  }

  void paintText(ID2D1RenderTarget *rt, const View &v) {
    ensureTextLayout(v);
    ID2D1SolidColorBrush *brush = nullptr;
    rt->CreateSolidColorBrush(
        toD2DColor(
            resolveDynamic(v.textStyle.color, v.computed.resolvedTextColor)),
        &brush);
    if (brush) {
      const EdgeInsets &pad =
          resolveDynamic(v.style.padding, v.computed.resolvedPadding);
      float x = v.computed.x + pad.left;
      float y = v.computed.y + pad.top;
      rt->DrawTextLayout(D2D1::Point2F(x, y), v.computed.textLayout, brush,
                         D2D1_DRAW_TEXT_OPTIONS_CLIP);
      brush->Release();
    }
  }

  // (Re)builds v.computed.canvasBitmap — a GPU render-target texture sized
  // to v's inner (padding-excluded) content box, living on the same
  // Direct3D 11 device as the window — whenever that size has changed
  // since it was last built, then v.onPaint is (re)invoked into it
  // whenever the size changed OR damage was reported through Canvas::damage
  // (canvasNeedsRedraw starts true, so this always happens at least once). A plain repaint with neither condition
  // true is a no-op: the previous frame's texture is simply reused.
  void ensureCanvasTarget(const View &v) {
    if (!canvasDc_)
      return;
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float innerW = std::max(1.0f, v.computed.w - pad.left - pad.right);
    float innerH = std::max(1.0f, v.computed.h - pad.top - pad.bottom);
    bool resized = !v.computed.canvasBitmap ||
                   v.computed.canvasBuiltForWidth != innerW ||
                   v.computed.canvasBuiltForHeight != innerH;
    if (resized) {
      releaseCom(v.computed.canvasBitmap);
      releaseCom(v.computed.canvasStaging); // sized for the old texture
      // cachedImageBitmap is deliberately kept: it is a device resource,
      // not tied to the old texture, so a resize can reuse it.
      // The texture is allocated in DEVICE pixels (logical size * scale_) at
      // 96 * scale_ dpi, so onPaint keeps drawing in logical units but every
      // texel maps 1:1 onto a screen pixel. CanvasContext::devicePixelRatio()
      // / pixelWidth() / pixelHeight() expose this; getImageData/putImageData
      // work on the raw device pixels.
      D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
          D2D1_BITMAP_OPTIONS_TARGET,
          D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                            D2D1_ALPHA_MODE_PREMULTIPLIED),
          dpi(), dpi());
      canvasDc_->CreateBitmap(
          D2D1::SizeU(static_cast<UINT32>(std::max(
                          1, static_cast<int>(
                                 std::ceil(innerW * scale_ - 0.001f)))),
                      static_cast<UINT32>(std::max(
                          1, static_cast<int>(
                                 std::ceil(innerH * scale_ - 0.001f))))),
          nullptr, 0, &props, &v.computed.canvasBitmap);
      v.computed.canvasBuiltForWidth = innerW;
      v.computed.canvasBuiltForHeight = innerH;
      v.computed.canvasNeedsRedraw = true;
      v.computed.canvasFullRepaint = true; // new storage: nothing to keep
    }
    if (!v.computed.canvasBitmap)
      return;
    if (v.computed.canvasNeedsRedraw && v.onPaint) {
      // Repaint only the damaged box (see liteui_canvas_damage::plan); a
      // full request (first paint, resize, device loss) repaints everything.
      const D2D1_SIZE_U bmpPx = v.computed.canvasBitmap->GetPixelSize();
      const auto plan = liteui_canvas_damage::plan(
          v.computed.canvasFullRepaint, v.computed.canvasDamageRect, scale_,
          static_cast<int>(bmpPx.width), static_cast<int>(bmpPx.height));
      if (!plan.nothing) {
        canvasDc_->SetTarget(v.computed.canvasBitmap);
        canvasDc_->SetDpi(dpi(), dpi());
        canvasDc_->BeginDraw();
        canvasDc_->SetTransform(D2D1::Matrix3x2F::Identity());
        bool pushedClip = false;
        if (plan.full) {
          canvasDc_->Clear(D2D1::ColorF(0, 0, 0, 0));
        } else {
          // The box is in whole device pixels; DIPs are device / scale_. An
          // aliased clip keeps every later draw (and a stray putImageData)
          // inside it, and a COPY-blend fill of transparent black clears just
          // that box (the same primitive clearRect uses).
          const float k = 1.0f / scale_;
          const D2D1_RECT_F box =
              D2D1::RectF(plan.dev.x0 * k, plan.dev.y0 * k, plan.dev.x1 * k,
                          plan.dev.y1 * k);
          canvasDc_->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
          pushedClip = true;
          ID2D1SolidColorBrush *clearBrush = nullptr;
          canvasDc_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0),
                                           &clearBrush);
          if (clearBrush) {
            canvasDc_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
            canvasDc_->FillRectangle(box, clearBrush);
            canvasDc_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
            clearBrush->Release();
          }
        }
        {
          // Scoped so ~CanvasContextImpl (which pops any clip layers onPaint
          // left open) runs BEFORE the clip pop and EndDraw().
          CanvasContextImpl ctx(canvasDc_, v.computed.canvasBitmap, innerW,
                                innerH, &v.computed);
          static_cast<CanvasContext &>(ctx).setDamageState(plan.logical,
                                                           plan.full);
          ctx.setTextureCache(&d2dTextures_);
          v.onPaint(ctx);
        }
        if (pushedClip)
          canvasDc_->PopAxisAlignedClip();
        HRESULT hr = canvasDc_->EndDraw();
        canvasDc_->SetTarget(nullptr);
        if (hr == D2DERR_RECREATE_TARGET)
          deviceLost_ = true; // WM_PAINT tears the device down after this frame
      }
      v.computed.canvasNeedsRedraw = false;
      v.computed.canvasFullRepaint = false;
      v.computed.canvasDamageRect = DirtyRect{};
    }
  }

  // Draws v's canvas texture into the window's render target at v's final
  // on-screen position (inset by padding, same convention as paintText's
  // x/y). Both contexts share one Direct2D device, so this is a GPU-to-GPU
  // textured quad: no pixel is copied or uploaded.
  void paintCanvas(ID2D1RenderTarget *rt, const View &v) {
    ensureCanvasTarget(v);
    ID2D1Bitmap1 *bmp = v.computed.canvasBitmap;
    if (!bmp)
      return;
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float x = v.computed.x + pad.left;
    float y = v.computed.y + pad.top;
    // Snap the destination to whole device pixels so the texture is blitted
    // 1:1 (no bilinear blur) even at fractional scales like 125% / 150%.
    D2D1_SIZE_U px = bmp->GetPixelSize();
    const float l = std::round(x * scale_) / scale_;
    const float t = std::round(y * scale_) / scale_;
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->DrawBitmap(bmp, D2D1::RectF(l, t, l + px.width / scale_,
                                    t + px.height / scale_));
  }

  // `clip` is the accumulated visible region from scrollable ancestors.
  // Direct2D's clip stack is push/pop rather than GDI's set-and-restore,
  // but since this function is itself called recursively (one call frame
  // per View), pushing on entry and popping on exit naturally nests
  // correctly with the call tree — no need to save/restore a previous
  // clip handle the way SelectClipRgn did.
  void paintView(ID2D1RenderTarget *rt, const View &v, ClipRect clip) {
    if (resolveDynamic(v.style.visibility, v.computed.resolvedVisibility) ==
        Visibility::Hidden)
      return; // space already reserved by layout; just don't draw it

    const Style &s = v.style;
    float x = v.computed.x, y = v.computed.y, w = v.computed.w,
          h = v.computed.h;

    bool clipped = clip.x0 != -std::numeric_limits<float>::infinity() ||
                   clip.y0 != -std::numeric_limits<float>::infinity() ||
                   clip.x1 != std::numeric_limits<float>::infinity() ||
                   clip.y1 != std::numeric_limits<float>::infinity();
    if (clipped)
      rt->PushAxisAlignedClip(D2D1::RectF(clip.x0, clip.y0, clip.x1, clip.y1),
                              D2D1_ANTIALIAS_MODE_ALIASED);

    // Text leaves never paint their own background/border — Text::style is
    // layout-only (see the struct's comment); a solid backgroundColor here
    // would otherwise paint an opaque box under the glyphs on every text
    // node, since Style::backgroundColor defaults to opaque white rather
    // than "none" (Color has no alpha channel to express transparent).
    if (v.isText) {
      paintText(rt, v);
      if (clipped)
        rt->PopAxisAlignedClip();
      return;
    }

    float borderRadius =
        resolveDynamic(s.borderRadius, v.computed.resolvedBorderRadius);
    // Box edges on whole device pixels: no soft edges at 125%/150%, and two
    // boxes sharing a logical edge share the same device edge.
    D2D1_ROUNDED_RECT rr = {
        D2D1::RectF(snapPx(x), snapPx(y), snapPx(x + w), snapPx(y + h)),
        borderRadius, borderRadius};
    Color bg = (v.computed.isHovered && s.hoverColor)
                   ? *s.hoverColor
                   : resolveDynamic(s.backgroundColor,
                                    v.computed.resolvedBackgroundColor);
    ID2D1SolidColorBrush *bgBrush = nullptr;
    rt->CreateSolidColorBrush(toD2DColor(bg), &bgBrush);
    if (bgBrush) {
      rt->FillRoundedRectangle(rr, bgBrush);
      bgBrush->Release();
    }
    float borderWidth =
        resolveDynamic(s.borderWidth, v.computed.resolvedBorderWidth);
    if (borderWidth > 0) {
      ID2D1SolidColorBrush *borderBrush = nullptr;
      rt->CreateSolidColorBrush(
          toD2DColor(
              resolveDynamic(s.borderColor, v.computed.resolvedBorderColor)),
          &borderBrush);
      if (borderBrush) {
        // Whole device pixels wide (at least one), so the stroke doesn't
        // alternate between 1 and 2 pixels with position.
        const float crispBorder =
            std::max(1.0f, std::round(borderWidth * scale_)) / scale_;
        rt->DrawRoundedRectangle(rr, borderBrush, crispBorder);
        borderBrush->Release();
      }
    }

    // A canvas node paints its own Style background/border like any
    // other box (above), then has its cached onPaint bitmap blitted on
    // top — unlike a text leaf, which skips background/border entirely.
    // Canvas nodes aren't expected to have children, so control falls
    // through to the (harmless, normally no-op) children loop below.
    if (v.isCanvas)
      paintCanvas(rt, v);

    ClipRect childClip = (v.scrollsX() || v.scrollsY())
                             ? clip.intersect(v.computed.x, v.computed.y,
                                              v.computed.w, v.computed.h)
                             : clip;
    for (const auto &child : v.children)
      if (child.style.position != Position::Absolute &&
          resolveDynamic(child.style.display, child.computed.resolvedDisplay) !=
              Display::None)
        paintView(rt, child, childClip);

    // Scrollbars are drawn after children, still under v's own (ancestor,
    // not child-narrowed) clip — we haven't popped it yet, so this is
    // still exactly `clip`, matching the old GDI re-selection semantics.
    // Scrollbars sit in the gutter layout already reserved outside the
    // children's placement area, so drawing them after children never
    // overlaps content, and keeps them on top the way an overlay
    // scrollbar should be.
    if (v.scrollsX() || v.scrollsY())
      paintScrollbars(rt, v);

    if (clipped)
      rt->PopAxisAlignedClip();
  }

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

  OutputInfo *findOutput(wl_output *o) {
    for (auto &i : outputs_)
      if (i.output == o)
        return &i;
    return nullptr;
  }

  void chooseScale() {
    float s = 1.0f;
    bool frac = false;
    const char *forced = std::getenv("LITEUI_SCALE");
    const float forcedValue = forced ? static_cast<float>(std::atof(forced)) : 0.0f;
    if (forcedValue >= 1.0f) {
      if (viewport_) {
        s = forcedValue;
        frac = true;
      } else {
        s = std::round(forcedValue);
      }
    } else if (fracScale_ && viewport_ && fracPreferred_ > 0) {
      s = static_cast<float>(fracPreferred_) / 120.0f;
      frac = true;
    } else if (surfacePreferredScale_ > 0) {
      s = static_cast<float>(surfacePreferredScale_);
    } else {
      int entered = 0, any = 1;
      for (const auto &o : outputs_) {
        any = std::max(any, o.scale);
        if (o.entered)
          entered = std::max(entered, o.scale);
      }
      // Until the surface has entered an output, the largest output scale is
      // the best guess (corrected by the enter event).
      s = static_cast<float>(entered > 0 ? entered : any);
    }
    setScale(s, frac);
  }

  void setScale(float s, bool frac) {
    if (s < 1.0f)
      s = 1.0f;
    if (s == scale_ && frac == fractionalActive_)
      return;
    const bool scaleChanged = s != scale_;
    scale_ = s;
    fractionalActive_ = frac;
    bufferScale_ = frac ? 1 : std::max(1, static_cast<int>(std::lround(s)));
    applyScaleGeometry();
    if (scaleChanged) {
      freeScaleDependentResources();
      reloadCursorTheme();
      if (scaleChanged_) {
        scaleChanged_(); // the app re-derives its scale-dependent state
        relayout();
      }
    }
    if (eglReady_)
      redraw();
  }

  // Tells the compositor how our buffer relates to the surface, and resizes
  // the EGL buffer to match. Buffer-scale and viewport state is double
  // buffered: it takes effect with the next frame's swap.
  void applyScaleGeometry() {
    if (surface_) {
      if (fractionalActive_ && viewport_) {
        wl_surface_set_buffer_scale(surface_, 1);
        wp_viewport_set_destination(viewport_, std::max(1, width_),
                                    std::max(1, height_));
      } else {
        wl_surface_set_buffer_scale(surface_, bufferScale_);
        if (viewport_)
          wp_viewport_set_destination(viewport_, -1, -1); // unset
      }
    }
    if (eglWindow_)
      wl_egl_window_resize(eglWindow_, bufferW(), bufferH(), 0, 0);
  }

  // Glyph and Canvas textures are rasterized at the current scale, so a
  // scale change drops them; the next paint rebuilds them.
  void freeScaleDependentResources() {
    if (!eglReady_)
      return;
    makeContextCurrent();
    if (hasRoot_)
      root_.freeTextResources();
  }

  // Cursor images come from an XCursor theme loaded at a pixel size; on a
  // HiDPI output load it at base size * ceil(scale) and tag the cursor
  // surfaces with that integer buffer scale.
  void reloadCursorTheme() {
    const int cs = std::max(1, static_cast<int>(std::ceil(scale_)));
    if (cs == cursorScale_ || !shm_)
      return;
    cursorScale_ = cs;
    if (cursorTheme_) {
      wl_cursor_theme_destroy(cursorTheme_);
      cursorTheme_ = nullptr;
    }
    cursorTheme_ = wl_cursor_theme_load(nullptr, 24 * cs, shm_);
    currentCursorName_.clear(); // force the next refresh to re-attach
    if (cursorTheme_)
      refreshCursor();
  }

  static void fracPreferredScale(void *data, wp_fractional_scale_v1 *,
                                 uint32_t scale120) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->fracPreferred_ = scale120;
    self->chooseScale();
  }
  static constexpr wp_fractional_scale_v1_listener fracListener = {
      fracPreferredScale};

  static void surfaceEnter(void *data, wl_surface *, wl_output *o) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (auto *i = self->findOutput(o))
      i->entered = true;
    self->chooseScale();
  }
  static void surfaceLeave(void *data, wl_surface *, wl_output *o) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (auto *i = self->findOutput(o))
      i->entered = false;
    self->chooseScale();
  }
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

  static GLuint compileShader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      char log[512];
      glGetShaderInfoLog(s, sizeof(log), nullptr, log);
      fprintf(stderr, "shader compile error: %s\n", log);
      throw std::runtime_error("GLSL shader compile failed");
    }
    return s;
  }
  static GLuint linkProgram(const char *vs, const char *fs) {
    GLuint v = compileShader(GL_VERTEX_SHADER, vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
      char log[512];
      glGetProgramInfoLog(p, sizeof(log), nullptr, log);
      fprintf(stderr, "program link error: %s\n", log);
      throw std::runtime_error("GLSL program link failed");
    }
    return p;
  }

  // xdg_wm_base ping handler: the compositor periodically checks we're alive.
  static void wmBasePing(void *, xdg_wm_base *base, uint32_t serial) {
    // Echo the serial straight back so the compositor knows we're responsive.
    xdg_wm_base_pong(base, serial);
  }
  // Listener struct binding the ping callback above to xdg_wm_base's single
  // event.
  static constexpr xdg_wm_base_listener wmBaseListener = {wmBasePing};

// Called when the compositor wants us to (re)configure our xdg_surface.
  static void surfaceConfigure(void *data, xdg_surface *xs, uint32_t serial) {
    // Recover the LiteUI instance this callback belongs to.
    auto *self = static_cast<LiteUIImpl *>(data);
    // Acknowledge the configure event with its serial, as the protocol
    // requires.
    xdg_surface_ack_configure(xs, serial);
    // Remember that we're now allowed to attach a buffer.
    self->configured_ = true;
    // If the compositor suggested a size different from what we have, resize
    // (reallocate the buffer + relayout) to match. Otherwise, on the very
    // first configure, no buffer exists yet, so create and attach one now.
    if (self->pendingWidth_ > 0 && self->pendingHeight_ > 0 &&
        (self->pendingWidth_ != self->width_ ||
         self->pendingHeight_ != self->height_)) {
      self->resize(self->pendingWidth_, self->pendingHeight_);
    }
    if (!self->eglReady_)
      self->initEgl();
  }
  // Listener struct binding surfaceConfigure to xdg_surface's single event.
  static constexpr xdg_surface_listener surfListener = {surfaceConfigure};

  // Called when the compositor suggests a new size/state for the toplevel.
  static void toplevelConfigure(void *data, xdg_toplevel *, int32_t width,
                                int32_t height, wl_array *states) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (width > 0 && height > 0) {
      self->pendingWidth_ = width;
      self->pendingHeight_ = height;
    }
    bool max = false;
    auto *s = static_cast<uint32_t *>(states->data);
    for (size_t i = 0; i < states->size / sizeof(uint32_t); ++i)
      if (s[i] == XDG_TOPLEVEL_STATE_MAXIMIZED)
        max = true;
    self->maximized_ = max;
  }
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
  static void seatCapabilities(void *data, wl_seat *seat, uint32_t caps) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !self->pointer_) {
      self->pointer_ = wl_seat_get_pointer(seat);
      wl_pointer_add_listener(self->pointer_, &pointerListener, self);
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !self->keyboard_) {
      self->keyboard_ = wl_seat_get_keyboard(seat);
      wl_keyboard_add_listener(self->keyboard_, &keyboardListener, self);
    }
    if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !self->touch_) {
      self->touch_ = wl_seat_get_touch(seat);
      wl_touch_add_listener(self->touch_, &touchListener, self);
    }
  }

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
  bool flushTouch(TouchPoint &p) {
    if (p.pending.empty() || p.isNew)
      return false; // a finger that hasn't gone down yet has nothing to move
    PointerFrame f;
    f.id = p.id;
    f.type = PointerType::Touch;
    f.primary = p.primary;
    f.x = p.x;
    f.y = p.y;
    f.buttons = buttonBit(MouseButton::Left);
    f.pressure = 0.5f;
    f.timeMs = p.pending.back().timeMs;
    f.samples = p.pending;
    bool changed = feedPointer(f);
    p.pending.clear();
    return changed;
  }

  // Sends a pen's parked motion together with its current button state.
  bool flushTool(TabletTool &t) {
    if (!t.havePosition || (!t.inProximity && t.desired == 0 && t.pending.empty()))
      return false;
    PointerFrame f;
    f.id = t.id;
    f.type = PointerType::Pen;
    f.x = t.x;
    f.y = t.y;
    f.buttons = t.desired;
    f.pressure = t.pressure;
    f.tiltX = t.tiltX;
    f.tiltY = t.tiltY;
    f.twist = t.twist;
    f.eraser = t.eraser;
    f.timeMs = t.pending.empty() ? t.lastMs : t.pending.back().timeMs;
    f.samples = t.pending;
    bool changed = feedPointer(f);
    t.pending.clear();
    return changed;
  }

  // Applies everything parked. Returns whether anything changed.
  bool flushPenTouchPending() {
    penTouchPending_ = false;
    bool changed = false;
    for (auto &t : tabletTools_)
      if (!t->pending.empty())
        changed |= flushTool(*t);
    for (auto &p : touchPoints_)
      changed |= flushTouch(p);
    return changed;
  }
  // The event loop's once-per-iteration flush (see run()).
  void flushPendingPen() {
    if (penTouchPending_ && flushPenTouchPending())
      redraw();
  }

  // -- wl_touch --
  static void touchDown(void *data, wl_touch *, uint32_t serial, uint32_t time,
                        wl_surface *, int32_t wlId, wl_fixed_t sx,
                        wl_fixed_t sy) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->wlClip_.noteSerial(serial);
    TouchPoint p;
    p.wlId = wlId;
    p.id = self->nextTouchId_++;
    p.primary = true;
    for (const auto &o : self->touchPoints_)
      if (!o.lifted)
        p.primary = false;
    p.x = static_cast<float>(wl_fixed_to_double(sx));
    p.y = static_cast<float>(wl_fixed_to_double(sy));
    p.timeMs = widenMs32(time);
    self->touchPoints_.push_back(std::move(p));
  }
  static void touchUp(void *data, wl_touch *, uint32_t, uint32_t time,
                      int32_t wlId) {
    auto *self = static_cast<LiteUIImpl *>(data);
    for (auto &p : self->touchPoints_)
      if (p.wlId == wlId && !p.lifted) {
        p.lifted = true;
        p.timeMs = widenMs32(time);
      }
  }
  static void touchMotion(void *data, wl_touch *, uint32_t time, int32_t wlId,
                          wl_fixed_t sx, wl_fixed_t sy) {
    auto *self = static_cast<LiteUIImpl *>(data);
    for (auto &p : self->touchPoints_)
      if (p.wlId == wlId && !p.lifted) {
        p.x = static_cast<float>(wl_fixed_to_double(sx));
        p.y = static_cast<float>(wl_fixed_to_double(sy));
        p.timeMs = widenMs32(time);
        p.pending.push_back({p.x, p.y, 0.5f, 0, 0, 0, p.timeMs});
      }
  }
  static void touchFrame(void *data, wl_touch *) {
    static_cast<LiteUIImpl *>(data)->processTouchFrame();
  }
  // The compositor took the touches over (e.g. a system gesture): every
  // contact is cancelled, and no up will follow.
  static void touchCancel(void *data, wl_touch *) {
    auto *self = static_cast<LiteUIImpl *>(data);
    for (auto &p : self->touchPoints_)
      self->cancelPointerInput(p.id);
    self->touchPoints_.clear();
    if (self->eglReady_)
      self->redraw();
  }
  static constexpr wl_touch_listener touchListener = {
      touchDown, touchUp, touchMotion, touchFrame, touchCancel};

  void processTouchFrame() {
    bool transition = false;
    for (const auto &p : touchPoints_)
      if (p.isNew || p.lifted)
        transition = true;
    if (!transition) { // motion only: park it for the loop's flush
      for (const auto &p : touchPoints_)
        if (!p.pending.empty())
          penTouchPending_ = true;
      return;
    }
    bool changed = flushPenTouchPending(); // older motion first, in order
    for (size_t i = 0; i < touchPoints_.size();) {
      TouchPoint &p = touchPoints_[i];
      PointerFrame f;
      f.id = p.id;
      f.type = PointerType::Touch;
      f.primary = p.primary;
      f.x = p.x;
      f.y = p.y;
      f.pressure = 0.5f;
      f.timeMs = p.timeMs;
      if (p.isNew) {
        p.isNew = false;
        p.pending.clear(); // a press at the latest position; no stray move
        f.buttons = buttonBit(MouseButton::Left);
        changed |= feedPointer(f);
      }
      if (p.lifted) {
        f.buttons = 0;
        changed |= feedPointer(f);
        touchPoints_.erase(touchPoints_.begin() + static_cast<long>(i));
        continue;
      }
      ++i;
    }
    if (changed && eglReady_)
      redraw();
  }

  // -- zwp_tablet_v2 --
  // Shows an arrow for a tool entering range: the compositor leaves a tablet
  // tool's cursor to the client.
  void setToolCursor(TabletTool &t) {
    if (!cursorTheme_ || !compositor_)
      return;
    if (!toolCursorSurface_)
      toolCursorSurface_ = wl_compositor_create_surface(compositor_);
    wl_cursor *c = wl_cursor_theme_get_cursor(cursorTheme_, "left_ptr");
    if (!c)
      c = wl_cursor_theme_get_cursor(cursorTheme_, "default");
    if (!c || c->image_count == 0 || !toolCursorSurface_) {
      zwp_tablet_tool_v2_set_cursor(t.tool, t.proxSerial, nullptr, 0, 0);
      return;
    }
    wl_cursor_image *image = c->images[0];
    wl_buffer *buf = wl_cursor_image_get_buffer(image);
    if (!buf)
      return;
    wl_surface_set_buffer_scale(toolCursorSurface_, cursorScale_);
    wl_surface_attach(toolCursorSurface_, buf, 0, 0);
    wl_surface_damage_buffer(toolCursorSurface_, 0, 0, image->width,
                             image->height);
    wl_surface_commit(toolCursorSurface_);
    zwp_tablet_tool_v2_set_cursor(t.tool, t.proxSerial, toolCursorSurface_,
                                  image->hotspot_x / cursorScale_,
                                  image->hotspot_y / cursorScale_);
  }

  void processToolFrame(TabletTool &t, uint64_t ms) {
    if (t.proxIn)
      setToolCursor(t);
    t.lastMs = ms;
    if (t.dirty && t.havePosition)
      t.pending.push_back({t.x, t.y, t.pressure, t.tiltX, t.tiltY, t.twist, ms});

    uint8_t desired = 0;
    if (t.inProximity && !t.proxOut) {
      if (t.contact)
        desired |= buttonBit(MouseButton::Left); // tip (or eraser end)
      if (t.stylus1)
        desired |= buttonBit(MouseButton::Right); // barrel button
      if (t.stylus2)
        desired |= buttonBit(MouseButton::Middle);
    }
    const bool buttonsChanged = desired != t.desired;
    t.desired = desired;
    const bool leaving = t.proxOut;
    t.dirty = t.proxIn = t.proxOut = false;
    if (leaving)
      t.inProximity = false;

    if (!buttonsChanged && !leaving) { // motion only: park it
      if (!t.pending.empty())
        penTouchPending_ = true;
      return;
    }
    bool changed = flushPenTouchPending(); // older motion first, in order
    changed |= flushTool(t);               // then this frame's transitions
    if (leaving)
      changed |= penLeftRange(t.id);
    if (changed && eglReady_)
      redraw();
  }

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
  static void toolRemoved(void *data, zwp_tablet_tool_v2 *tool) {
    TabletTool *t = toolOf(data);
    LiteUIImpl *self = t->owner;
    const bool changed = self->penLeftRange(t->id);
    zwp_tablet_tool_v2_destroy(tool);
    std::erase_if(self->tabletTools_,
                  [t](const auto &p) { return p.get() == t; });
    if (changed && self->eglReady_)
      self->redraw();
  }
  static void toolProximityIn(void *data, zwp_tablet_tool_v2 *, uint32_t serial,
                              zwp_tablet_v2 *, wl_surface *) {
    TabletTool *t = toolOf(data);
    t->proxIn = true;
    t->inProximity = true;
    t->proxSerial = serial;
  }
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
                         wl_fixed_t y) {
    TabletTool *t = toolOf(data);
    t->x = static_cast<float>(wl_fixed_to_double(x));
    t->y = static_cast<float>(wl_fixed_to_double(y));
    t->havePosition = t->dirty = true;
  }
  static void toolPressure(void *data, zwp_tablet_tool_v2 *, uint32_t p) {
    TabletTool *t = toolOf(data);
    t->pressure = static_cast<float>(p) / 65535.0f; // protocol range 0..65535
    t->dirty = true;
  }
  static void toolTilt(void *data, zwp_tablet_tool_v2 *, wl_fixed_t tx,
                       wl_fixed_t ty) {
    TabletTool *t = toolOf(data);
    t->tiltX = static_cast<float>(wl_fixed_to_double(tx)); // degrees, -90..90
    t->tiltY = static_cast<float>(wl_fixed_to_double(ty));
    t->dirty = true;
  }
  static void toolRotation(void *data, zwp_tablet_tool_v2 *, wl_fixed_t deg) {
    TabletTool *t = toolOf(data);
    t->twist = static_cast<float>(wl_fixed_to_double(deg));
    t->dirty = true;
  }
  static void toolButton(void *data, zwp_tablet_tool_v2 *, uint32_t,
                         uint32_t button, uint32_t state) {
    TabletTool *t = toolOf(data);
    const bool pressed = state == ZWP_TABLET_TOOL_V2_BUTTON_STATE_PRESSED;
    if (button == 0x14b) // BTN_STYLUS  (linux/input-event-codes.h)
      t->stylus1 = pressed;
    else if (button == 0x14c) // BTN_STYLUS2
      t->stylus2 = pressed;
  }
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
                                  zwp_tablet_tool_v2 *tool) {
    auto *self = static_cast<LiteUIImpl *>(data);
    auto t = std::make_unique<TabletTool>();
    t->owner = self;
    t->tool = tool;
    t->id = self->nextPenId_++;
    zwp_tablet_tool_v2_add_listener(tool, &toolListener, t.get());
    self->tabletTools_.push_back(std::move(t));
  }
  static void tabletSeatPadAdded(void *, zwp_tablet_seat_v2 *,
                                 zwp_tablet_pad_v2 *) {}
  static constexpr zwp_tablet_seat_v2_listener tabletSeatListener = {
      tabletSeatTabletAdded, tabletSeatToolAdded, tabletSeatPadAdded};

  // The tablet protocol hangs off the seat, and the registry may announce
  // the manager and the seat in either order.
  void maybeCreateTabletSeat() {
    if (tabletSeat_ || !tabletManager_ || !seat_)
      return;
    tabletSeat_ = zwp_tablet_manager_v2_get_tablet_seat(tabletManager_, seat_);
    zwp_tablet_seat_v2_add_listener(tabletSeat_, &tabletSeatListener, this);
  }

  // Called when the pointer enters this surface.
  static void pointerEnter(void *data, wl_pointer *, uint32_t serial,
                           wl_surface *, wl_fixed_t sx, wl_fixed_t sy) {
    // Recover the owning LiteUI.
    auto *self = static_cast<LiteUIImpl *>(data);
    // Convert Wayland's fixed-point x coordinate to a double and store it.
    self->pointer_x_ = wl_fixed_to_double(sx);
    // Same for the y coordinate.
    self->pointer_y_ = wl_fixed_to_double(sy);

    // wl_pointer_set_cursor requires the serial of an enter event, and it
    // isn't resent on plain motion, so remember it for later calls.
    self->pointerEnterSerial_ = serial;
    // Force the next setCursor() call to actually apply, since re-entering
    // (e.g. after a resize/move) may land us back on the same cursor name
    // the compositor's default already reset to something else.
    self->currentCursorName_.clear();
    self->pointerInside_ = true;
    self->refreshCursor();
  }
  // Called when the pointer leaves this surface. Reset the cached cursor
  // name so re-entering always re-applies one, rather than skipping the
  // very next setCursor() as a no-op change.
  static void pointerLeave(void *data, wl_pointer *, uint32_t, wl_surface *) {
    static_cast<LiteUIImpl *>(data)->flushPendingMotion();
    static_cast<LiteUIImpl *>(data)->currentCursorName_.clear();
    static_cast<LiteUIImpl *>(data)->pointerInside_ = false;
    // Drop any half-accumulated scroll frame so it can't leak into the next
    // window/gesture.
    auto *self = static_cast<LiteUIImpl *>(data);
    self->axis_[0] = {};
    self->axis_[1] = {};
    self->axisSource_ = liteui_wheel::Source::Unknown;
    self->axisPending_ = false;
  }
  // Called on every pointer movement while over this surface.
  // Called on every pointer movement while over this surface.
  static void pointerMotion(void *data, wl_pointer *, uint32_t, wl_fixed_t sx,
                            wl_fixed_t sy) {
    // Recover the owning LiteUI.
    auto *self = static_cast<LiteUIImpl *>(data);
    // Only remember where the pointer is now. A compositor can deliver
    // several motion events per frame (and a high-polling-rate mouse many
    // more); doing the drag/hover/redraw work for each one made a slow
    // onPointerMove handler (e.g. a photo editor's slider recompute) run many
    // times per frame, with vsync-blocked redraws in between. The work is
    // done once per loop iteration by flushPendingMotion() instead, always
    // with the newest position.
    self->pointer_x_ = wl_fixed_to_double(sx);
    self->pointer_y_ = wl_fixed_to_double(sy);
    self->motionPending_ = true;
  }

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
  void flushPendingMotion() {
    if (!motionPending_)
      return;
    motionPending_ = false;

    const float x = static_cast<float>(pointer_x_);
    const float y = static_cast<float>(pointer_y_);

    // Advance any in-progress scrollbar drag / content pan (see
    // beginScrollPress/handlePress). A no-op, and cheap, when nothing's
    // being dragged.
    bool changed = updateScrollDrag(x, y);
    if (dispatchPointerMove(x, y))
      changed = true;
    bool needPoll = false;
    if (hasRoot_ && updateHoverAt(x, y, &needPoll))
      changed = true;

    if (needPoll) {
      pollAndRelayout(); // a hover handler changed app state
      changed = true;
    }

    if (changed)
      redraw();

    // Re-derive the cursor (window-edge resize handle, else Style::cursor of
    // what's under the pointer) so the user sees it before they even click.
    refreshCursor();
  }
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
                          wl_fixed_t value) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (axis > 1)
      return;
    liteui_wheel::Axis &a = self->axis_[axis];
    a.value += wl_fixed_to_double(value);
    a.hasValue = true;
    self->axisPending_ = true;
#ifdef WL_POINTER_FRAME_SINCE_VERSION
    if (self->pointer_ &&
        wl_pointer_get_version(self->pointer_) >= WL_POINTER_FRAME_SINCE_VERSION)
      return; // v5+: wait for frame()
#endif
    self->flushAxisFrame(); // v1-4: no frame event will ever arrive
  }
#ifdef WL_POINTER_FRAME_SINCE_VERSION
  // End of one logical group of pointer events: dispatch what we collected.
  static void pointerFrame(void *data, wl_pointer *) {
    static_cast<LiteUIImpl *>(data)->flushAxisFrame();
  }
  // What physically produced this scroll (wheel / finger / continuous /
  // wheel tilt). Sent before the axis events of the frame it belongs to.
  static void pointerAxisSource(void *data, wl_pointer *, uint32_t source) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (source == WL_POINTER_AXIS_SOURCE_WHEEL ||
        source == WL_POINTER_AXIS_SOURCE_WHEEL_TILT)
      self->axisSource_ = liteui_wheel::Source::Wheel;
    else if (source == WL_POINTER_AXIS_SOURCE_FINGER ||
             source == WL_POINTER_AXIS_SOURCE_CONTINUOUS)
      self->axisSource_ = liteui_wheel::Source::Finger;
    else
      self->axisSource_ = liteui_wheel::Source::Unknown;
    self->axisPending_ = true;
  }
  // The user lifted their fingers (kinetic scrolling would begin here).
  // We don't implement kinetic scrolling, so there's nothing to do; the
  // zero-delta frame that follows is ignored by flushAxisFrame().
  static void pointerAxisStop(void *, wl_pointer *, uint32_t, uint32_t) {}
  // Whole wheel notches (v5-v7). Superseded by axis_value120 in v8.
  static void pointerAxisDiscrete(void *data, wl_pointer *, uint32_t axis,
                                  int32_t discrete) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (axis > 1)
      return;
    self->axis_[axis].discrete += discrete;
    self->axis_[axis].hasDiscrete = true;
    self->axisPending_ = true;
  }
#endif
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
  // High-resolution wheel steps: 120 == one full notch, smaller values are
  // fractions of one (free-spinning / hi-res wheels).
  static void pointerAxisValue120(void *data, wl_pointer *, uint32_t axis,
                                  int32_t v120) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (axis > 1)
      return;
    self->axis_[axis].v120 += v120;
    self->axis_[axis].hasV120 = true;
    self->axisPending_ = true;
  }
#endif
#ifdef WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION
  // v9 (we bind at most v8, so never sent): natural-scrolling hint.
  static void pointerAxisRelDir(void *, wl_pointer *, uint32_t, uint32_t) {}
#endif

  // Turns the accumulated axis state into one WheelEvent and resets it. The
  // math (wheel notches -> 40px, touchpad pixels pass through, `precise`)
  // is liteui_wheel::normalize().
  void flushAxisFrame() {
    if (!axisPending_)
      return;
    axisPending_ = false;

    const liteui_wheel::Result r =
        liteui_wheel::normalize(axisSource_, axis_[0], axis_[1]);
    axis_[0] = {};
    axis_[1] = {};
    axisSource_ = liteui_wheel::Source::Unknown;
    if (r.empty())
      return; // e.g. an axis_stop-only frame

    flushPendingMotion(); // hit-test against the up-to-date position
    bool changed = dispatchWheel(static_cast<float>(pointer_x_),
                                 static_cast<float>(pointer_y_), r.dx, r.dy,
                                 r.precise);
    if (changed)
      redraw();
  }
  // Called on every pointer button press/release.
  static void pointerButton(void *data, wl_pointer *, uint32_t serial, uint32_t,
                            uint32_t button, uint32_t state) {
    // Recover the owning LiteUI.
    auto *self = static_cast<LiteUIImpl *>(data);
    if (state == WL_POINTER_BUTTON_STATE_PRESSED)
      self->wlClip_.noteSerial(serial); // any press can authorise a copy
    // Bring any drag up to the final pointer position first, so a release
    // that arrives in the same batch as the last few motion events ends the
    // drag where the user actually let go.
    self->flushPendingMotion();
    MouseButton btn;
    if (button == BTN_LEFT_CODE)
      btn = MouseButton::Left;
    else if (button == BTN_MIDDLE_CODE)
      btn = MouseButton::Middle;
    else if (button == BTN_RIGHT_CODE)
      btn = MouseButton::Right;
    else
      return; // some other device button we don't handle
    if (state == WL_POINTER_BUTTON_STATE_PRESSED)
      // Route the press to the custom titlebar hit-testing logic, passing
      // the event serial (needed for interactive resize/move grabs).
      self->handlePress(serial, btn);
    else if (state == WL_POINTER_BUTTON_STATE_RELEASED)
      self->handleRelease(btn);
  }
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
                             int32_t fd, uint32_t size) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
      close(fd);
      return;
    }
    char *map =
        static_cast<char *>(mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0));
    close(fd);
    if (map == MAP_FAILED)
      return;
    if (!self->xkbContext_)
      self->xkbContext_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (self->xkbKeymap_)
      xkb_keymap_unref(self->xkbKeymap_);
    self->xkbKeymap_ = xkb_keymap_new_from_string(self->xkbContext_, map,
                                                  XKB_KEYMAP_FORMAT_TEXT_V1,
                                                  XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map, size);
    if (self->xkbState_)
      xkb_state_unref(self->xkbState_);
    self->xkbState_ =
        self->xkbKeymap_ ? xkb_state_new(self->xkbKeymap_) : nullptr;
  }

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
  static void keyboardLeave(void *data, wl_keyboard *, uint32_t, wl_surface *) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->wlClip_.setFocused(false);
    self->setFocus(nullptr);
    self->repeatKeycode_ = 0;
  }

  static void keyboardKey(void *data, wl_keyboard *, uint32_t serial, uint32_t,
                          uint32_t key, uint32_t state) {
    auto *self = static_cast<LiteUIImpl *>(data);
    // A key press (e.g. Ctrl+C) is what authorises a clipboard write.
    if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
      self->wlClip_.noteSerial(serial);
    if (!self->xkbState_)
      return;
    // Wayland keycodes are evdev-based, offset by 8 from the X11/xkb
    // numbering xkbcommon expects.
    xkb_keycode_t xkbCode = key + 8;
    xkb_keysym_t sym = xkb_state_key_get_one_sym(self->xkbState_, xkbCode);
    KeyEvent e{xkbKeysymToKey(sym), self->modState_};
    bool changed = false;
    if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
      changed = self->dispatchKeyDown(e);
      uint32_t cp = xkb_state_key_get_utf32(self->xkbState_, xkbCode);
      if ((cp >= 0x20 || cp == '\t') && !self->modState_.alt)
        changed |= self->dispatchTextInput(cp);
      // Arm repeat for this key if the compositor wants repeat and this
      // key actually produces repeatable input (xkb flags this).
      if (self->repeatRateHz_ > 0 &&
          xkb_keymap_key_repeats(self->xkbKeymap_, xkbCode)) {
        self->repeatKeycode_ = key;
        self->armRepeatTimer(self->repeatDelayMs_);
      }
    } else {
      changed = self->dispatchKeyUp(e);
      if (self->repeatKeycode_ == key)
        self->repeatKeycode_ = 0;
    }
    if (changed)
      self->redraw();
  }

  static void keyboardModifiers(void *data, wl_keyboard *, uint32_t,
                                uint32_t modsDepressed, uint32_t modsLatched,
                                uint32_t modsLocked, uint32_t group) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (!self->xkbState_)
      return;
    xkb_state_update_mask(self->xkbState_, modsDepressed, modsLatched,
                          modsLocked, 0, 0, group);
    KeyModifiers m;
    m.shift = xkb_state_mod_name_is_active(self->xkbState_, XKB_MOD_NAME_SHIFT,
                                           XKB_STATE_MODS_EFFECTIVE) > 0;
    m.ctrl = xkb_state_mod_name_is_active(self->xkbState_, XKB_MOD_NAME_CTRL,
                                          XKB_STATE_MODS_EFFECTIVE) > 0;
    m.alt = xkb_state_mod_name_is_active(self->xkbState_, XKB_MOD_NAME_ALT,
                                         XKB_STATE_MODS_EFFECTIVE) > 0;
    m.super = xkb_state_mod_name_is_active(self->xkbState_, XKB_MOD_NAME_LOGO,
                                           XKB_STATE_MODS_EFFECTIVE) > 0;
    self->modState_ = m;
  }

  static void keyboardRepeatInfo(void *data, wl_keyboard *, int32_t rate,
                                 int32_t delay) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->repeatRateHz_ = rate;
    self->repeatDelayMs_ = delay;
  }

  static constexpr wl_keyboard_listener keyboardListener = {
      keyboardKeymap, keyboardEnter,     keyboardLeave,
      keyboardKey,    keyboardModifiers, keyboardRepeatInfo};

  void armRepeatTimer(int delayMs) {
    if (repeatTimerFd_ < 0)
      repeatTimerFd_ = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK);
    if (repeatTimerFd_ < 0)
      return;
    itimerspec spec{};
    spec.it_value.tv_sec = delayMs / 1000;
    spec.it_value.tv_nsec = (delayMs % 1000) * 1000000L;
    if (repeatRateHz_ > 0) {
      spec.it_interval.tv_sec = 0;
      spec.it_interval.tv_nsec = 1000000000L / repeatRateHz_;
    }
    timerfd_settime(repeatTimerFd_, 0, &spec, nullptr);
  }

  void fireRepeatIfDue() {
    if (repeatTimerFd_ < 0 || repeatKeycode_ == 0 || !xkbState_)
      return;
    uint64_t expirations;
    if (read(repeatTimerFd_, &expirations, sizeof(expirations)) <= 0)
      return; // not due yet (EAGAIN) or error
    xkb_keycode_t xkbCode = repeatKeycode_ + 8;
    xkb_keysym_t sym = xkb_state_key_get_one_sym(xkbState_, xkbCode);
    KeyEvent e{xkbKeysymToKey(sym), modState_};
    bool changed = dispatchKeyDown(e);
    uint32_t cp = xkb_state_key_get_utf32(xkbState_, xkbCode);
    if ((cp >= 0x20 || cp == '\t') && !modState_.alt)
      changed |= dispatchTextInput(cp);
    if (changed)
      redraw();
  }

  // Called once per global object the compositor advertises via the registry.
  static void registryGlobal(void *data, wl_registry *registry, uint32_t name,
                             const char *interface, uint32_t version) {
    // Recover the owning LiteUI.
    auto *self = static_cast<LiteUIImpl *>(data);
    // If this global is the compositor interface...
    if (strcmp(interface, wl_compositor_interface.name) == 0) {
      // ...bind to it at version 4 and store the resulting proxy.
      // Version 6 adds wl_surface.preferred_buffer_scale (integer HiDPI hint).
#ifdef WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION
      const uint32_t compositorVersion = std::min<uint32_t>(version, 6);
#else
      const uint32_t compositorVersion = std::min<uint32_t>(version, 4);
#endif
      self->compositor_ = static_cast<wl_compositor *>(wl_registry_bind(
          registry, name, &wl_compositor_interface, compositorVersion));
    }
    // If instead this global is the xdg_wm_base (window-shell) interface...
    else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
      // ...bind to it at version 1...
      self->wm_base_ = static_cast<xdg_wm_base *>(
          wl_registry_bind(registry, name, &xdg_wm_base_interface, 1));
      // ...and register the ping/pong listener on it immediately.
      xdg_wm_base_add_listener(self->wm_base_, &wmBaseListener, self);
    }
    // If instead this global is the shared-memory interface...
    else if (strcmp(interface, wl_shm_interface.name) == 0) {
      // ...bind to it so we can later allocate pixel buffers.
      self->shm_ = static_cast<wl_shm *>(
          wl_registry_bind(registry, name, &wl_shm_interface, 1));
    }
    // If instead this global is the seat (input devices) interface...
    else if (strcmp(interface, wl_seat_interface.name) == 0) {
      // ...bind to it. The version decides which input events the
      // compositor may send us:
      //   v4: wl_keyboard.repeat_info (without it key repeat never starts)
      //   v5: wl_pointer.frame / axis_source / axis_stop / axis_discrete
      //   v8: wl_pointer.axis_value120 (high-resolution wheel steps)
      // Bind as high as the headers we compiled against understand, capped
      // by what the compositor offers.
#if defined(WL_POINTER_AXIS_VALUE120_SINCE_VERSION)
      const uint32_t seatVersion = std::min<uint32_t>(version, 8);
#elif defined(WL_POINTER_FRAME_SINCE_VERSION)
      const uint32_t seatVersion = std::min<uint32_t>(version, 5);
#else
      const uint32_t seatVersion = std::min<uint32_t>(version, 4);
#endif
      self->seat_ = static_cast<wl_seat *>(
          wl_registry_bind(registry, name, &wl_seat_interface, seatVersion));
      // ...and register the capabilities/name listener so we learn about the
      // pointer.
      wl_seat_add_listener(self->seat_, &seatListener, self);
      self->maybeCreateTabletSeat();
      self->wlClip_.setSeat(self->seat_);
    }
    // If instead this global is the data-device manager (the clipboard)...
    else if (strcmp(interface, wl_data_device_manager_interface.name) == 0) {
      self->wlClip_.bindManager(registry, name, version);
    }
    // If instead this global is the tablet manager (pens)...
    else if (strcmp(interface, zwp_tablet_manager_v2_interface.name) == 0) {
      self->tabletManager_ = static_cast<zwp_tablet_manager_v2 *>(
          wl_registry_bind(registry, name, &zwp_tablet_manager_v2_interface, 1));
      self->maybeCreateTabletSeat();
    }
    // HiDPI: an output (its integer scale), the viewporter, and the
    // fractional-scale manager.
    else if (strcmp(interface, wl_output_interface.name) == 0) {
      auto *o = static_cast<wl_output *>(wl_registry_bind(
          registry, name, &wl_output_interface, std::min<uint32_t>(version, 2)));
      self->outputs_.push_back({o, 1, false});
      wl_output_add_listener(o, &outputListener, self);
    } else if (strcmp(interface, wp_viewporter_interface.name) == 0) {
      self->viewporter_ = static_cast<wp_viewporter *>(
          wl_registry_bind(registry, name, &wp_viewporter_interface, 1));
    } else if (strcmp(interface, wp_fractional_scale_manager_v1_interface.name) ==
               0) {
      self->fracMgr_ = static_cast<wp_fractional_scale_manager_v1 *>(
          wl_registry_bind(registry, name,
                           &wp_fractional_scale_manager_v1_interface, 1));
    }
    // If instead this global is the decoration-manager interface...
    else if (strcmp(interface, zxdg_decoration_manager_v1_interface.name) ==
             0) {
      // ...bind to it so we can later request client-side (or server-side)
      // decorations.
      self->decoration_manager_ =
          static_cast<zxdg_decoration_manager_v1 *>(wl_registry_bind(
              registry, name, &zxdg_decoration_manager_v1_interface, 1));
    }
  }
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
  uint32_t resizeEdgeAt(double px, double py) const {
    bool left = px < kResizeMargin;
    bool right = px >= width_ - kResizeMargin;
    bool top = py < kResizeMargin;
    bool bottom = py >= height_ - kResizeMargin;
    if (top && left)
      return XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT;
    if (top && right)
      return XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT;
    if (bottom && left)
      return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT;
    if (bottom && right)
      return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;
    if (left)
      return XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
    if (right)
      return XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
    if (top)
      return XDG_TOPLEVEL_RESIZE_EDGE_TOP;
    if (bottom)
      return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
    return XDG_TOPLEVEL_RESIZE_EDGE_NONE;
  }

  // Standard XCursor names for each edge/corner; "left_ptr" is the ordinary
  // arrow shown everywhere else.
  static const char *cursorNameForEdge(uint32_t edge) {
    switch (edge) {
    case XDG_TOPLEVEL_RESIZE_EDGE_TOP:
      return "top_side";
    case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM:
      return "bottom_side";
    case XDG_TOPLEVEL_RESIZE_EDGE_LEFT:
      return "left_side";
    case XDG_TOPLEVEL_RESIZE_EDGE_RIGHT:
      return "right_side";
    case XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT:
      return "top_left_corner";
    case XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT:
      return "top_right_corner";
    case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT:
      return "bottom_left_corner";
    case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT:
      return "bottom_right_corner";
    default:
      return "left_ptr";
    }
  }

  // XCursor names for a Style::cursor value: the CSS-style name most
  // current themes ship, then the classic X11 name older themes use.
  struct CursorNames {
    const char *primary;
    const char *alt;
  };
  static CursorNames xcursorNames(Cursor c) {
    switch (c) {
    case Cursor::None:
      return {"none", nullptr}; // special-cased in setCursor: hides it
    case Cursor::Pointer:
      return {"pointer", "hand2"};
    case Cursor::Text:
      return {"text", "xterm"};
    case Cursor::Crosshair:
      return {"crosshair", "cross"};
    case Cursor::Move:
      return {"move", "fleur"};
    case Cursor::Grab:
      return {"grab", "openhand"};
    case Cursor::Grabbing:
      return {"grabbing", "closedhand"};
    case Cursor::NotAllowed:
      return {"not-allowed", "crossed_circle"};
    case Cursor::Wait:
      return {"wait", "watch"};
    case Cursor::Progress:
      return {"progress", "left_ptr_watch"};
    case Cursor::Help:
      return {"help", "question_arrow"};
    case Cursor::ResizeEW:
      return {"ew-resize", "sb_h_double_arrow"};
    case Cursor::ResizeNS:
      return {"ns-resize", "sb_v_double_arrow"};
    case Cursor::ResizeNESW:
      return {"nesw-resize", "fd_double_arrow"};
    case Cursor::ResizeNWSE:
      return {"nwse-resize", "bd_double_arrow"};
    case Cursor::ZoomIn:
      return {"zoom-in", "zoom_in"};
    case Cursor::ZoomOut:
      return {"zoom-out", "zoom_out"};
    case Cursor::Inherit:
    case Cursor::Default:
    default:
      return {"left_ptr", "default"};
    }
  }

  // Shows the cursor for wherever the pointer is: a window-edge resize
  // handle wins, otherwise the Style::cursor of what's under it (or of the
  // view holding capture). Cheap enough to call often: setCursor() does
  // nothing when the cursor is already showing.
  void refreshCursor() {
    if (!cursorTheme_ || !pointer_)
      return;
    uint32_t edge = resizeEdgeAt(pointer_x_, pointer_y_);
    if (edge != XDG_TOPLEVEL_RESIZE_EDGE_NONE) {
      setCursor(cursorNameForEdge(edge));
      return;
    }
    CursorNames n = xcursorNames(ptrRouter_.cursorAt(
        static_cast<float>(pointer_x_), static_cast<float>(pointer_y_)));
    setCursor(n.primary, n.alt);
  }

  // Swaps the pointer's visible cursor to the named XCursor image (trying
  // `alt` if the theme lacks `name`), skipping the work entirely if it's
  // already showing (motion events fire far more often than the cursor
  // actually needs to change). "none" hides the cursor.
  void setCursor(const char *name, const char *alt = nullptr) {
    if (!cursorTheme_ || !pointer_ || currentCursorName_ == name)
      return;
    if (std::strcmp(name, "none") == 0) {
      currentCursorName_ = name;
      wl_pointer_set_cursor(pointer_, pointerEnterSerial_, nullptr, 0, 0);
      return;
    }
    wl_cursor *cursor = wl_cursor_theme_get_cursor(cursorTheme_, name);
    if (!cursor && alt)
      cursor = wl_cursor_theme_get_cursor(cursorTheme_, alt);
    if (!cursor)
      cursor = wl_cursor_theme_get_cursor(cursorTheme_, "left_ptr");
    if (!cursor)
      cursor = wl_cursor_theme_get_cursor(cursorTheme_, "default");
    if (!cursor || cursor->image_count == 0)
      return;
    wl_cursor_image *image = cursor->images[0];
    wl_buffer *cbuf = wl_cursor_image_get_buffer(image);
    if (!cbuf)
      return;
    currentCursorName_ = name;
    // The theme was loaded at 24 * cursorScale_ px: tag the surface with that
    // integer scale and give the hotspot in surface-local (logical) units.
    wl_surface_set_buffer_scale(cursorSurface_, cursorScale_);
    wl_surface_attach(cursorSurface_, cbuf, 0, 0);
    wl_surface_damage_buffer(cursorSurface_, 0, 0, image->width, image->height);
    wl_surface_commit(cursorSurface_);
    wl_pointer_set_cursor(pointer_, pointerEnterSerial_, cursorSurface_,
                          image->hotspot_x / cursorScale_,
                          image->hotspot_y / cursorScale_);
  }

  // Handles a compositor-driven resize: tears down the old shm buffers,
  // updates width_/height_, re-runs layout against the new size, and
  // allocates+attaches fresh buffers at the new dimensions. Buffers can't
  // be resized in place — wl_shm buffers are fixed-size — so this is a full
  // destroy/recreate rather than a realloc.
  void resize(int newWidth, int newHeight) {
    width_ = newWidth;
    height_ = newHeight;
    applyScaleGeometry(); // buffer = logical size * scale_, mapped to width_ x height_
    relayout();

    pollAndRelayout();
    if (eglReady_)
      redraw();
  }

  // Creates the EGL context/surface for this window's wl_surface and
  // compiles the two shader programs. Called once, from surfaceConfigure(),
  // the first time the compositor hands us a configure event — mirroring
  // when attachBuffer() used to run.
  // ---- GL context lifecycle ----------------------------------------------
  // Creates the OpenGL ES 3.0 context for eglConfig_.
  void createEglContext() {
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    eglContext_ =
        eglCreateContext(eglDisplay_, eglConfig_, EGL_NO_CONTEXT, ctxAttribs);
    if (eglContext_ == EGL_NO_CONTEXT)
      throw std::runtime_error(
          "eglCreateContext failed: liteui needs an OpenGL ES 3.0 capable "
          "EGL driver");
  }

  // Binds the context to the window surface and checks what we really got.
  void makeContextCurrent() {
    if (!eglMakeCurrent(eglDisplay_, eglSurface_, eglSurface_, eglContext_))
      throw std::runtime_error("eglMakeCurrent failed");
    // Belt and braces: some drivers hand back a lower-version context than
    // asked for. Fail here with a clear message rather than later with a
    // missing-entry-point crash inside the Canvas renderer.
    GLint glMajor = 0, glMinor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &glMajor);
    glGetIntegerv(GL_MINOR_VERSION, &glMinor);
    if (glMajor < 3) {
      const char *ver = reinterpret_cast<const char *>(glGetString(GL_VERSION));
      fprintf(stderr, "liteui: got GL \"%s\", need OpenGL ES 3.0+\n",
              ver ? ver : "?");
      throw std::runtime_error("OpenGL ES 3.0 context unavailable");
    }
    eglSwapInterval(eglDisplay_,
                    1); // vsync — avoids tearing during scroll drags
  }

  // Every GL object the window renderer owns: programs, shared buffers and
  // fixed pipeline state. Run once at startup and again after the context
  // is recreated.
  void createGlResources() {
    rectProgram_ = linkProgram(kRectVS, kRectFS);
    rectAPos_ = glGetAttribLocation(rectProgram_, "a_pos");
    rectUPos_ = glGetUniformLocation(rectProgram_, "u_rectPos");
    rectUSize_ = glGetUniformLocation(rectProgram_, "u_rectSize");
    rectUScreen_ = glGetUniformLocation(rectProgram_, "u_screen");
    rectURadius_ = glGetUniformLocation(rectProgram_, "u_radius");
    rectUColor_ = glGetUniformLocation(rectProgram_, "u_color");

    flatProgram_ = linkProgram(kFlatVS, kFlatFS);
    flatAPos_ = glGetAttribLocation(flatProgram_, "a_pos");
    flatUScreen_ = glGetUniformLocation(flatProgram_, "u_screen");
    flatUColor_ = glGetUniformLocation(flatProgram_, "u_color");

    texProgram_ = linkProgram(kTexVS, kTexFS);
    texAPos_ = glGetAttribLocation(texProgram_, "a_pos");
    texUPos_ = glGetUniformLocation(texProgram_, "u_pos");
    texUSize_ = glGetUniformLocation(texProgram_, "u_size");
    texUScreen_ = glGetUniformLocation(texProgram_, "u_screen");
    texUTex_ = glGetUniformLocation(texProgram_, "u_tex");
    texUColor_ = glGetUniformLocation(texProgram_, "u_color");

    canvasProgram_ = linkProgram(kTexVS, kCanvasRgbaFS);
    canvasAPos_ = glGetAttribLocation(canvasProgram_, "a_pos");
    canvasUPos_ = glGetUniformLocation(canvasProgram_, "u_pos");
    canvasUSize_ = glGetUniformLocation(canvasProgram_, "u_size");
    canvasUScreen_ = glGetUniformLocation(canvasProgram_, "u_screen");
    canvasUTex_ = glGetUniformLocation(canvasProgram_, "u_tex");

    static const float kUnitQuad[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glGenBuffers(1, &quadVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kUnitQuad), kUnitQuad, GL_STATIC_DRAW);
    glGenBuffers(1, &flatVbo_); // contents supplied per-draw in drawLine()

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST); // ClipRect maps straight onto glScissor
    if (!canvasGl_.init())
      throw std::runtime_error("liteui: GL canvas renderer failed to start");
  }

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
  static void Computed_forget(const View::Computed &c) {
    c.textTexture = 0;
    c.canvasTexture = 0;
    c.canvasFbo = 0;
    c.canvasMsaaFbo = 0;
    c.canvasMsaaColorRb = 0;
    c.canvasDsRb = 0;
    c.cachedImageTexture = 0;
    c.cachedImageMips = false;
    c.cachedImagePixels = nullptr; // the cached upload is gone
    c.canvasNeedsRedraw = true;    // contents were GPU-only: repaint them
    c.canvasFullRepaint = true;    // ... all of them
    c.canvasBuiltForWidth = c.canvasBuiltForHeight = -1.0f;
  }

  // Called when eglSwapBuffers reports EGL_CONTEXT_LOST (GPU reset, driver
  // restart, suspend/resume on some stacks). The window surface survives; the
  // context and everything created in it does not. Builds a fresh context,
  // recreates the window's GL objects, and repaints. Gives up after three
  // consecutive losses so a dead GPU can't spin forever; the window then
  // simply stops updating.
  void recoverFromContextLoss() {
    if (recoveringContext_)
      return;
    if (++contextLossStreak_ > 3) {
      fprintf(stderr, "liteui: GL context keeps getting lost; giving up\n");
      eglReady_ = false;
      return;
    }
    recoveringContext_ = true;
    fprintf(stderr, "liteui: GL context lost, recreating it\n");
    eglReady_ = false;
    eglMakeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (eglContext_ != EGL_NO_CONTEXT) {
      eglDestroyContext(eglDisplay_, eglContext_);
      eglContext_ = EGL_NO_CONTEXT;
    }
    if (hasRoot_)
      forgetGlHandles(root_);
    rectProgram_ = flatProgram_ = texProgram_ = canvasProgram_ = 0;
    quadVbo_ = flatVbo_ = 0;
    canvasGl_.abandon();
    try {
      createEglContext();
      makeContextCurrent();
      createGlResources();
      eglReady_ = true;
    } catch (const std::exception &e) {
      fprintf(stderr, "liteui: could not recover from GL context loss: %s\n",
              e.what());
    }
    recoveringContext_ = false;
    if (eglReady_)
      redraw(); // repaint immediately with the new context
  }

  void initEgl() {
    // eglGetDisplay() can't reliably tell "this pointer is a wl_display*"
    // apart from other native display types on multi-platform Mesa
    // builds — on some setups it silently falls back to the generic
    // "device" platform, which tries to open a DRM fd (fails with -1)
    // and then falls further back to a broken software/zink path. Asking
    // for EGL_PLATFORM_WAYLAND_KHR explicitly removes the guesswork.
    PFNEGLGETPLATFORMDISPLAYEXTPROC eglGetPlatformDisplayEXT =
        reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (eglGetPlatformDisplayEXT) {
      eglDisplay_ =
          eglGetPlatformDisplayEXT(EGL_PLATFORM_WAYLAND_EXT, display_, nullptr);
    } else {
      eglDisplay_ =
          eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(display_));
    }
    if (eglDisplay_ == EGL_NO_DISPLAY)
      throw std::runtime_error("eglGetDisplay failed");
    EGLint major, minor;
    if (!eglInitialize(eglDisplay_, &major, &minor))
      throw std::runtime_error("eglInitialize failed");
    eglBindAPI(EGL_OPENGL_ES_API);

    // The Canvas backend needs OpenGL ES 3.0 (VAOs, multisampled
    // renderbuffers, glBlitFramebuffer, PBO readback, R8 textures). EGL 1.5
    // names the bit EGL_OPENGL_ES3_BIT; older headers only have the KHR
    // spelling, which has the same value.
#ifndef EGL_OPENGL_ES3_BIT
#define EGL_OPENGL_ES3_BIT 0x00000040
#endif

    const EGLint cfgAttribs[] = {EGL_SURFACE_TYPE,
                                 EGL_WINDOW_BIT,
                                 EGL_RENDERABLE_TYPE,
                                 EGL_OPENGL_ES3_BIT,
                                 EGL_RED_SIZE,
                                 8,
                                 EGL_GREEN_SIZE,
                                 8,
                                 EGL_BLUE_SIZE,
                                 8,
                                 EGL_ALPHA_SIZE,
                                 0,
                                 EGL_NONE};
    EGLint numConfigs = 0;
    if (!eglChooseConfig(eglDisplay_, cfgAttribs, &eglConfig_, 1,
                         &numConfigs) ||
        numConfigs < 1)
      throw std::runtime_error("eglChooseConfig failed");

    createEglContext();

    eglWindow_ = wl_egl_window_create(surface_, bufferW(), bufferH());
    if (!eglWindow_)
      throw std::runtime_error("wl_egl_window_create failed");
    applyScaleGeometry();

    eglSurface_ = eglCreateWindowSurface(
        eglDisplay_, eglConfig_,
        reinterpret_cast<EGLNativeWindowType>(eglWindow_), nullptr);
    if (eglSurface_ == EGL_NO_SURFACE)
      throw std::runtime_error("eglCreateWindowSurface failed");

    makeContextCurrent();

    // Tell the compositor this whole surface is opaque, so it can skip
    // blending against the desktop entirely rather than relying solely on
    // the alpha-less EGL config above. INT32_MAX as the region size is the
    // standard "cover the whole surface regardless of actual dimensions"
    // idiom — Wayland clips it to the surface's real bounds internally.
    wl_region *opaque = wl_compositor_create_region(compositor_);
    wl_region_add(opaque, 0, 0, INT32_MAX, INT32_MAX);
    wl_surface_set_opaque_region(surface_, opaque);
    wl_region_destroy(opaque);

    createGlResources();

    eglReady_ = true;
    redraw();
  }

  // Restricts subsequent draws to `clip`, intersected with the window
  // bounds. GL's scissor origin is bottom-left, so the y range is flipped
  // relative to ClipRect's top-left/y-down convention.
  void applyScissor(const ClipRect &clip) {
    float x0 = std::max(clip.x0, 0.0f), y0 = std::max(clip.y0, 0.0f);
    float x1 = std::min(clip.x1, static_cast<float>(width_));
    float y1 = std::min(clip.y1, static_cast<float>(height_));
    if (x1 < x0)
      x1 = x0;
    if (y1 < y0)
      y1 = y0;
    // Scissor is in device pixels: scale, expanding outwards to whole pixels
    // so a fractional edge never clips a partially covered pixel away.
    const int bw = bufferW(), bh = bufferH();
    const int px0 = std::clamp(static_cast<int>(std::floor(x0 * scale_)), 0, bw);
    const int px1 = std::clamp(static_cast<int>(std::ceil(x1 * scale_)), px0, bw);
    const int py0 = std::clamp(static_cast<int>(std::floor(y0 * scale_)), 0, bh);
    const int py1 = std::clamp(static_cast<int>(std::ceil(y1 * scale_)), py0, bh);
    glScissor(px0, bh - py1, px1 - px0, py1 - py0);
  }

  // Draws one filled, optionally rounded-corner rectangle. radius <= 0
  // renders a plain rect (same shader — the SDF collapses correctly).
  void drawRectGL(float x, float y, float w, float h, float radius, Color c,
                  const ClipRect &clip) {
    if (w <= 0 || h <= 0)
      return;
    // Snap the edges (not the origin and size separately) to whole device
    // pixels: crisp at fractional scales, and boxes that share a logical
    // edge share the same device edge, so no seams. A rect that would
    // collapse to nothing keeps at least one device pixel.
    {
      const float x1 = snapPx(x + w), y1 = snapPx(y + h);
      x = snapPx(x);
      y = snapPx(y);
      w = std::max(x1 - x, 1.0f / scale_);
      h = std::max(y1 - y, 1.0f / scale_);
    }
    applyScissor(clip);
    glUseProgram(rectProgram_);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glEnableVertexAttribArray(rectAPos_);
    glVertexAttribPointer(rectAPos_, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glUniform2f(rectUPos_, x, y);
    glUniform2f(rectUSize_, w, h);
    glUniform2f(rectUScreen_, static_cast<float>(width_),
                static_cast<float>(height_));
    glUniform1f(rectURadius_, std::max(0.0f, radius));
    glUniform4f(rectUColor_, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f,
                c.a / 255.0f);

    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

  // Thick line as an oriented quad — needed (rather than a bbox rect) since
  // Used by drawLine() for diagonal strokes.
  void drawLineGL(float x0, float y0, float x1, float y1, Color c,
                  float thickness = 2.0f) {
    float dx = x1 - x0, dy = y1 - y0;
    float len = std::sqrt(dx * dx + dy * dy);
    float nx = len > 0.0001f ? -dy / len : 1.0f;
    float ny = len > 0.0001f ? dx / len : 0.0f;
    float hw = thickness / 2.0f;
    const float verts[8] = {x0 + nx * hw, y0 + ny * hw, x0 - nx * hw,
                            y0 - ny * hw, x1 + nx * hw, y1 + ny * hw,
                            x1 - nx * hw, y1 - ny * hw};
    applyScissor(ClipRect{}); // lines are never clipped
    glUseProgram(flatProgram_);
    glBindBuffer(GL_ARRAY_BUFFER, flatVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(flatAPos_);
    glVertexAttribPointer(flatAPos_, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glUniform2f(flatUScreen_, static_cast<float>(width_),
                static_cast<float>(height_));
    glUniform4f(flatUColor_, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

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
                       uint8_t g, uint8_t b, const ClipRect &clip) {
    radius = std::max(0, std::min({radius, w / 2, h / 2}));
    drawRectGL(static_cast<float>(x0), static_cast<float>(y0),
               static_cast<float>(w), static_cast<float>(h),
               static_cast<float>(radius), {r, g, b}, clip);
  }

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
  void ensureTextTexture(const View &v) {
    const std::string &text = resolveDynamic(v.text, v.computed.resolvedText);
    float fontSize =
        resolveDynamic(v.textStyle.fontSize, v.computed.resolvedFontSize);
    FontWeight fontWeight =
        resolveDynamic(v.textStyle.fontWeight, v.computed.resolvedFontWeight);
    FontStyle fontStyleVal =
        resolveDynamic(v.textStyle.fontStyle, v.computed.resolvedFontStyle);
    if (v.computed.textTexture &&
        v.computed.textTextureBuiltForWidth == v.computed.w &&
        v.computed.textTextureBuiltForText == text &&
        v.computed.textTextureBuiltForFontSize == fontSize &&
        v.computed.textTextureBuiltForFontWeight == fontWeight &&
        v.computed.textTextureBuiltForFontStyle == fontStyleVal)
      return;
    if (v.computed.textTexture) {
      glDeleteTextures(1, &v.computed.textTexture);
      v.computed.textTexture = 0;
    }
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    int innerW =
        std::max(1, static_cast<int>(v.computed.w - pad.left - pad.right));
    int innerH =
        std::max(1, static_cast<int>(v.computed.h - pad.top - pad.bottom));

    // Rasterize at device resolution: the surface is pw x ph pixels but
    // carries a device scale, so the layout below still works in logical
    // units (innerW wide) and Pango renders/hints for the real pixel grid.
    const int pw = deviceDim(innerW), ph = deviceDim(innerH);
    cairo_surface_t *surf =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    cairo_surface_set_device_scale(surf, scale_, scale_);
    cairo_t *cr = cairo_create(surf);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_source_rgba(
        cr, 1, 1, 1,
        1); // color is applied later via u_color; only alpha matters
    PangoLayout *layout =
        liteui_text::makeLayout(text, v.textStyle, fontSize, fontWeight,
                                fontStyleVal, static_cast<float>(innerW), cr);
    pango_cairo_update_layout(cr, layout);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
    cairo_surface_flush(surf);

    unsigned char *data = cairo_image_surface_get_data(surf);
    int stride = cairo_image_surface_get_stride(surf);

    // GLES2 core has neither GL_UNPACK_ROW_LENGTH (GLES3+/desktop only)
    // nor a guaranteed GL_BGRA_EXT, so uploading cairo's native ARGB32
    // buffer directly isn't portable here. The fragment shader (kTexFS)
    // only ever reads this texture's alpha channel anyway — color comes
    // from u_color — so there's no need to upload color data at all:
    // extract just the alpha byte of each pixel into a tightly packed
    // buffer and upload that as a single-channel GL_ALPHA texture.
    // Cairo's ARGB32 stores alpha in the high byte of each native-endian
    // 32-bit pixel, which on the little-endian platforms this file
    // targets is byte offset 3.
    std::vector<unsigned char> alpha(static_cast<size_t>(pw) * ph);
    for (int row = 0; row < ph; ++row) {
      const unsigned char *src = data + row * stride;
      unsigned char *dst = alpha.data() + row * pw;
      for (int col = 0; col < pw; ++col)
        dst[col] = src[col * 4 + 3];
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // Our `alpha` buffer is tightly packed at 1 byte/pixel with no row
    // padding, but GL's default GL_UNPACK_ALIGNMENT is 4 — it would
    // otherwise assume each row starts on a 4-byte boundary and skip
    // "padding" bytes that don't actually exist, shearing the image
    // into diagonal noise whenever innerW isn't a multiple of 4 (which
    // is almost always, for arbitrary text widths).
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, pw, ph, 0, GL_ALPHA,
                 GL_UNSIGNED_BYTE, alpha.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT,
                  4); // restore GL's default for other uploads

    cairo_destroy(cr);
    cairo_surface_destroy(surf);

    v.computed.textTexture = tex;
    v.computed.textTexW = pw; // device pixels
    v.computed.textTexH = ph;
    v.computed.textTextureBuiltForWidth = v.computed.w;
    v.computed.textTextureBuiltForText = text;
    v.computed.textTextureBuiltForFontSize = fontSize;
    v.computed.textTextureBuiltForFontWeight = fontWeight;
    v.computed.textTextureBuiltForFontStyle = fontStyleVal;
  }

  void drawTextTexture(const View &v, const ClipRect &clip) {
    ensureTextTexture(v);
    if (!v.computed.textTexture)
      return;
    applyScissor(clip);
    glUseProgram(texProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, v.computed.textTexture);
    glUniform1i(texUTex_, 0);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glEnableVertexAttribArray(texAPos_);
    glVertexAttribPointer(texAPos_, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float x = snapPx(v.computed.x + pad.left);
    float y = snapPx(v.computed.y + pad.top);
    glUniform2f(texUPos_, x, y);
    // The texture is in device pixels; draw it at its logical size.
    glUniform2f(texUSize_, static_cast<float>(v.computed.textTexW) / scale_,
                static_cast<float>(v.computed.textTexH) / scale_);
    glUniform2f(texUScreen_, static_cast<float>(width_),
                static_cast<float>(height_));
    const Color &c =
        resolveDynamic(v.textStyle.color, v.computed.resolvedTextColor);
    glUniform4f(texUColor_, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f,
                c.a / 255.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

  // (Re)builds v's GPU target — an RGBA8 texture + FBO(s) sized to v's inner
  // (padding-excluded) content box — whenever that size changed, then
  // re-invokes v.onPaint into it whenever the size changed OR damage was
  // reported through Canvas::damage (canvasNeedsRedraw starts true, so this
  // always happens at least once). A plain repaint with
  // neither condition true reuses the texture untouched: no CPU work, no
  // upload. Drawing happens between canvasGl_.begin()/end(), which save and
  // restore the window renderer's GL state around it.
  void ensureCanvasTargetGl(const View &v) {
    if (!canvasGl_.ready())
      return;
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    float innerW = std::max(1.0f, v.computed.w - pad.left - pad.right);
    float innerH = std::max(1.0f, v.computed.h - pad.top - pad.bottom);
    int iw = std::max(1, static_cast<int>(innerW));
    int ih = std::max(1, static_cast<int>(innerH));
    const int pw = deviceDimF(innerW), ph = deviceDimF(innerH); // device px
    bool resized = !v.computed.canvasTexture ||
                   v.computed.canvasBuiltForWidth != innerW ||
                   v.computed.canvasBuiltForHeight != innerH;
    if (resized) {
      if (!liteui_canvas_gl::Renderer::buildTarget(v.computed, pw, ph)) {
        fprintf(stderr, "liteui: could not create a %dx%d canvas target\n", pw,
                ph);
        return; // texture stays 0: nothing is drawn for this node
      }
      v.computed.canvasBuiltForWidth = innerW;
      v.computed.canvasBuiltForHeight = innerH;
      v.computed.canvasNeedsRedraw = true;
      v.computed.canvasFullRepaint = true; // new storage: nothing to keep
    }
    if (!v.computed.canvasTexture)
      return;
    if (v.computed.canvasNeedsRedraw && v.onPaint) {
      // Repaint only the damaged box (see liteui_canvas_damage::plan); a
      // full request (first paint, resize, device loss) repaints everything.
      const auto plan = liteui_canvas_damage::plan(
          v.computed.canvasFullRepaint, v.computed.canvasDamageRect, scale_, pw,
          ph);
      if (!plan.nothing) {
        canvasGl_.begin(v.computed, pw, ph, plan.full ? nullptr : &plan.dev);
        {
          // The target is pw x ph device pixels; the context draws in
          // logical units (iw x ih) with a base transform of scale_.
          CanvasContextImpl ctx(canvasGl_, scale_ == 1.0f ? static_cast<float>(iw) : innerW,
                                scale_ == 1.0f ? static_cast<float>(ih) : innerH,
                                &v.computed, scale_);
          static_cast<CanvasContext &>(ctx).setDamageState(plan.logical,
                                                           plan.full);
          v.onPaint(ctx);
        }
        canvasGl_.end(v.computed);
      }
      v.computed.canvasNeedsRedraw = false;
      v.computed.canvasFullRepaint = false;
      v.computed.canvasDamageRect = DirtyRect{};
    }
  }

  void drawCanvasTexture(const View &v, const ClipRect &clip) {
    ensureCanvasTargetGl(v);
    if (!v.computed.canvasTexture)
      return;
    applyScissor(clip);
    glUseProgram(canvasProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, v.computed.canvasTexture);
    glUniform1i(canvasUTex_, 0);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glEnableVertexAttribArray(canvasAPos_);
    glVertexAttribPointer(canvasAPos_, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    const EdgeInsets &pad =
        resolveDynamic(v.style.padding, v.computed.resolvedPadding);
    // Blit 1:1: device-pixel-aligned position, size = texture pixels / scale_.
    float x = snapPx(v.computed.x + pad.left);
    float y = snapPx(v.computed.y + pad.top);
    glUniform2f(canvasUPos_, x, y);
    glUniform2f(canvasUSize_, deviceDimF(v.computed.canvasBuiltForWidth) / scale_,
                deviceDimF(v.computed.canvasBuiltForHeight) / scale_);
    glUniform2f(canvasUScreen_, static_cast<float>(width_),
                static_cast<float>(height_));

    // The texture is premultiplied now, so blend with ONE instead of
    // SRC_ALPHA, then restore the blend mode the rest of the renderer uses.
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  }

  // showing) as flat filled rectangles — classic fixed track+thumb
  // styling, matching the Windows/GDI renderer's look. `clip` is v's own
  // ancestor-level clip (not narrowed by v's own children), so a
  // scrollbar correctly disappears if v itself has scrolled out of some
  // outer ancestor's viewport, same reasoning as the GDI version.
  void renderScrollbars(const View &v, const ClipRect &clip) {
    // Auto-hide: painted only while hovered, or while this exact view's
    // thumb is mid-drag (so a fast drag that briefly outruns the pointer
    // doesn't make the bar vanish out from under it).
    if (v.style.scrollbarAutoHide && !v.computed.isHovered &&
        !((scrollDrag_.mode == DragMode::VThumb ||
           scrollDrag_.mode == DragMode::HThumb) &&
          scrollDrag_.target == &v))
      return;
    // Per-view override falls back to the window-wide default independently
    // for track and thumb (see Style::scrollTrackColor/scrollThumbColor).
    Color track = resolveDynamic(v.style.scrollTrackColor,
                                 v.computed.resolvedScrollTrackColor)
                      .value_or(scrollTrack_);
    Color thumb = resolveDynamic(v.style.scrollThumbColor,
                                 v.computed.resolvedScrollThumbColor)
                      .value_or(scrollThumb_);
    auto box = [&](const PixRect &r, Color c) {
      drawRectGL(r.x, r.y, r.w, r.h, 0.0f, c, clip);
    };
    if (wantVBar(v)) {
      box(vTrackRect(v), track);
      box(vThumbRect(v), thumb);
    }
    if (wantHBar(v)) {
      box(hTrackRect(v), track);
      box(hThumbRect(v), thumb);
    }
    if (wantVBar(v) && wantHBar(v))
      drawRectGL(v.computed.x + v.computed.w - kScrollbarThickness,
                 v.computed.y + v.computed.h - kScrollbarThickness,
                 kScrollbarThickness, kScrollbarThickness, 0.0f, track, clip);
  }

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
  void renderView(const View &v, ClipRect clip) {
    if (resolveDynamic(v.style.visibility, v.computed.resolvedVisibility) ==
        Visibility::Hidden)
      return; // space already reserved by layout; just don't draw it
    // Same reasoning as paintView (Windows): a text leaf's Style is
    // layout-only, so it must never paint its own opaque background —
    // otherwise white text (or any text) can end up invisible against
    // its own node's default-white box, as happened here.
    if (v.isText) {
      drawTextTexture(v, clip);
      return;
    }
    const Style &s = v.style;
    int x = static_cast<int>(v.computed.x), y = static_cast<int>(v.computed.y);
    int w = static_cast<int>(v.computed.w), h = static_cast<int>(v.computed.h);
    int radius = static_cast<int>(
        resolveDynamic(s.borderRadius, v.computed.resolvedBorderRadius));
    Color bg = (v.computed.isHovered && s.hoverColor)
                   ? *s.hoverColor
                   : resolveDynamic(s.backgroundColor,
                                    v.computed.resolvedBackgroundColor);
    radius = std::max(0, std::min({radius, w / 2, h / 2}));
    float borderWidthVal =
        resolveDynamic(s.borderWidth, v.computed.resolvedBorderWidth);
    if (borderWidthVal > 0) {
      Color bc = resolveDynamic(s.borderColor, v.computed.resolvedBorderColor);
      int bw = static_cast<int>(borderWidthVal);
      drawRectGL(x, y, w, h, radius, bc, clip);
      drawRectGL(x + bw, y + bw, std::max(0, w - 2 * bw),
                 std::max(0, h - 2 * bw), std::max(0, radius - bw), bg, clip);
    } else if (bg.a > 0) {
      drawRectGL(x, y, w, h, radius, bg, clip);
    }
    // A canvas node paints its own Style background/border like any
    // other box (above), then has its cached onPaint texture drawn on
    // top — unlike a text leaf, which skips background/border entirely.
    // Canvas nodes aren't expected to have children, so control falls
    // through to the (harmless, normally no-op) children loop below.
    if (v.isCanvas)
      drawCanvasTexture(v, clip);

    ClipRect childClip = (v.scrollsX() || v.scrollsY())
                             ? clip.intersect(v.computed.x, v.computed.y,
                                              v.computed.w, v.computed.h)
                             : clip;
    for (const auto &child : v.children)
      if (child.style.position != Position::Absolute &&
          resolveDynamic(child.style.display, child.computed.resolvedDisplay) !=
              Display::None)
        renderView(child, childClip);
    // Scrollbars sit in the gutter layout already reserved outside the
    // children's placement area, so drawing them after children never
    // overlaps content, and keeps them visually on top.
    if (v.scrollsX() || v.scrollsY())
      renderScrollbars(v, clip);
  }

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
  void redraw() {
    if (!eglReady_)
      return;
    // Viewport in device pixels; every shader's u_screen stays in logical
    // units, so all drawing code keeps using logical coordinates.
    glViewport(0, 0, bufferW(), bufferH());
    applyScissor(ClipRect{});
    glClearColor(windowBg_.r / 255.0f, windowBg_.g / 255.0f,
                 windowBg_.b / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (hasRoot_) {
      renderView(root_, ClipRect{});
      std::vector<AbsoluteEntry> absolutes;
      collectAbsolutes(root_, absolutes);
      std::stable_sort(absolutes.begin(), absolutes.end(),
                       [](const AbsoluteEntry &a, const AbsoluteEntry &b) {
                         int za =
                             resolveDynamic(a.view->style.zIndex,
                                            a.view->computed.resolvedZIndex);
                         int zb =
                             resolveDynamic(b.view->style.zIndex,
                                            b.view->computed.resolvedZIndex);
                         if (za != zb)
                           return za < zb;
                         return a.order < b.order;
                       });
      for (const auto &e : absolutes)
        renderView(*e.view, e.clip);
    }
    if (eglSwapBuffers(eglDisplay_, eglSurface_))
      contextLossStreak_ = 0;
    else if (eglGetError() == EGL_CONTEXT_LOST)
      recoverFromContextLoss();
  }

  // Hit-tests a press against the resize edges, then hands it to scrollbars /
  // widgets. Resize grabs act immediately on press; widget clicks wait for a
  // matching release (see beginPress/endPress). There is no built-in
  // titlebar: apps move/close/minimize/maximize via requestMove() etc. from
  // their own top bar, which is why lastPressSerial_ is recorded here.
  void handlePress(uint32_t serial, MouseButton btn = MouseButton::Left) {
    lastPressSerial_ = serial;
    // Resize grabs are a left-button-only convention — a middle/right click
    // on the resize strip just falls through to whatever's below it.
    if (btn == MouseButton::Left) {
      uint32_t edge = resizeEdgeAt(pointer_x_, pointer_y_);
      if (edge != XDG_TOPLEVEL_RESIZE_EDGE_NONE) {
        if (seat_)
          xdg_toplevel_resize(toplevel_, seat_, serial, edge);
        return;
      }
    }

    // Scrollbars/scrollable content get first chance to claim the press
    // (beginScrollPress) — a thumb grab or track click consumes it entirely;
    // anything else becomes the ordinary pending-click press, resolved later
    // in handleRelease(). Only the left button interacts with scrollbars.
    float x = static_cast<float>(pointer_x_), y = static_cast<float>(pointer_y_);
    if (btn != MouseButton::Left || !beginScrollPress(x, y))
      beginPress(x, y, btn);
    redraw();
  }

  // Resolves a pending widget click (or in-progress scroll drag) on button
  // release. Resize grabs don't need this — they already acted on press.
  void handleRelease(MouseButton btn = MouseButton::Left) {
    bool changed = (btn == MouseButton::Left)
                       ? endScrollPress(static_cast<float>(pointer_x_),
                                        static_cast<float>(pointer_y_))
                       : endPress(static_cast<float>(pointer_x_),
                                  static_cast<float>(pointer_y_), btn);
    if (changed)
      redraw();
    // Whatever the release didn't resolve — a content pan (which never
    // reaches endPress) swallowed it — can't complete: deliver
    // onPointerCancel. A no-op after
    // a normal release, which has already cleared everything.
    cancelPress(btn);
    if (btn == MouseButton::Left)
      scrollDrag_ = {}; // scroll-drag tracking only ever exists for Left
  }

// Ends the Windows/Linux member block.
#endif
};

// Out-of-line constructor definition; inline because this is a single-header
// library.
inline LiteUIImpl::LiteUIImpl(const std::string &title, int w, int h,
                              bool hideTitlebar)
    : width_(w > 0 ? w : 800), height_(h > 0 ? h : 600) {
  startMaximized_ = (w <= 0 || h <= 0);
  hideTitlebar_ = hideTitlebar;
  activeInstance_ = this;
  ptrRouter_.poll = [this] { return pollAndRelayout(); };
  ptrRouter_.focus = [this](View *v) { setFocus(v); };
// Windows-specific construction path.
#if defined(_WIN32)
  // Handle to the current executable module, needed to register a window class.
  HINSTANCE hInst = GetModuleHandleW(nullptr);
  // Name used to identify our window class to Windows.
  const wchar_t *className = L"LiteUIClass";

  // Descriptor for the window class we're about to register.
  WNDCLASSW wc = {};
  // Point the class at our static message-handling function.
  wc.lpfnWndProc = WndProc;
  // Associate the class with this module.
  wc.hInstance = hInst;
  // Give the class the name declared above.
  wc.lpszClassName = className;
  // Use the standard arrow cursor while hovering the window.
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  // Use the default window background brush/color.
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
  // Register the class with the OS so CreateWindowExW can use it.
  RegisterClassW(&wc);

  // Per-monitor DPI awareness must be in place before the first window is
  // created. Until the window exists, the system DPI is the best guess for
  // its scale; it is corrected right after creation if the window landed on
  // a monitor with a different one.
  enablePerMonitorDpiAwareness();
  scale_ = static_cast<float>(dpiForWindow(nullptr)) / 96.0f;
  const int requestedW = width_, requestedH = height_; // logical

  // Convert the UTF-8 title into the wide string Win32 expects.
  std::wstring wtitle = toWide(title);

  DWORD style = WS_OVERLAPPEDWINDOW;
  int posX = CW_USEDEFAULT, posY = CW_USEDEFAULT;
  if (hideTitlebar_) {
    // WS_POPUP = no caption, no border. SYSMENU/MINIMIZEBOX keep the
    // taskbar button's right-click menu and click-to-minimize working.
    // WS_THICKFRAME is what lets Windows size the window at all; the frame
    // itself is removed again in WM_NCCALCSIZE and replaced by our own
    // edge hit-testing in WM_NCHITTEST.
    style = WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX |
            WS_MAXIMIZEBOX;
    // CW_USEDEFAULT only means "let Windows pick" for overlapped windows,
    // so center the window in the work area ourselves.
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    posX = wa.left + ((wa.right - wa.left) - toPhysical(requestedW)) / 2;
    posY = wa.top + ((wa.bottom - wa.top) - toPhysical(requestedH)) / 2;
  }
  hwnd_ = CreateWindowExW(0, className, wtitle.c_str(), style, posX, posY,
                          toPhysical(requestedW), toPhysical(requestedH),
                          nullptr, nullptr, hInst, this);
  // If creation failed, surface it as an exception rather than continuing with
  // a null handle.
  if (!hwnd_) {
    throw std::runtime_error("CreateWindowExW failed");
  }
  setupFileDrop();
  {
    // The window may have opened on a monitor whose DPI differs from the
    // system DPI used above: adopt its real scale and resize to match.
    const float actual = static_cast<float>(dpiForWindow(hwnd_)) / 96.0f;
    if (actual != scale_) {
      scale_ = actual;
      RECT wr{};
      GetWindowRect(hwnd_, &wr);
      SetWindowPos(hwnd_, nullptr, wr.left, wr.top, toPhysical(requestedW),
                   toPhysical(requestedH), SWP_NOZORDER | SWP_NOACTIVATE);
    }
  }

  // One factory per LiteUI instance is simplest here; a real app with many
  // windows would normally share a single process-wide factory instead.
  if (FAILED(
          D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_)))
    throw std::runtime_error("D2D1CreateFactory failed");
  ensureRenderTarget();

  // Make the window visible. If no explicit size was given, start it
  // maximized (title bar/borders intact, user can un-maximize/drag/resize
  // normally) instead of the platform default show. WM_SIZE fires as a
  // result and updates width_/height_ + relayout automatically via the
  // existing handler.
  ShowWindow(hwnd_, startMaximized_ ? SW_SHOWMAXIMIZED : SW_SHOWDEFAULT);
  // Force an initial paint of the window.
  UpdateWindow(hwnd_);

// Linux/Wayland-specific construction path.
#else
  // Connect to the compositor via the default Wayland socket.
  display_ = wl_display_connect(nullptr);
  wlClip_.attach(display_);
  wlClip_.setDropHooks(makeDropHooks());
  // Fail loudly if no compositor is reachable.
  if (!display_)
    throw std::runtime_error("Failed to connect to Wayland display");

  // Ask the display for its registry, the object through which globals are
  // advertised.
  wl_registry *registry = wl_display_get_registry(display_);
  // Register our global-announcement callbacks on it.
  wl_registry_add_listener(registry, &registryListener, this);
  // Round-trip blocks until the server has answered every request sent
  // so far — the only way to get bind() results synchronously, since
  // globals normally arrive as async events.
  // Block until the compositor has processed everything so far, guaranteeing
  // all globals are bound by now.
  wl_display_roundtrip(display_);
  // wl_output scale events arrive only after the output has been bound, i.e.
  // one roundtrip later: take it now so the very first buffer already has the
  // right HiDPI scale.
  if (!outputs_.empty())
    wl_display_roundtrip(display_);

  // Make sure the globals this window absolutely needs were actually
  // advertised.
  if (!compositor_ || !wm_base_ || !shm_)
    throw std::runtime_error("Missing required Wayland globals");

  // Load a cursor theme so resize/arrow cursors can be shown over CSD
  // window edges — nothing does this automatically the way server-side
  // decorations would. nullptr picks the user's configured/default theme;
  // 24 is a conventional base cursor size in pixels. Non-fatal if it fails:
  // we just silently keep whatever cursor the compositor already set.
  // (An output's scale event may already have loaded it at the HiDPI size.)
  if (!cursorTheme_)
    cursorTheme_ = wl_cursor_theme_load(nullptr, 24 * cursorScale_, shm_);
  if (cursorTheme_)
    cursorSurface_ = wl_compositor_create_surface(compositor_);

  // Create the raw drawable surface from the compositor.
  surface_ = wl_compositor_create_surface(compositor_);
  // HiDPI: learn which outputs the surface is on (and, on compositor v6,
  // its preferred integer scale), and attach a viewport + fractional-scale
  // object when the compositor offers them. All of it is optional.
  wl_surface_add_listener(surface_, &surfaceListener, this);
  if (viewporter_)
    viewport_ = wp_viewporter_get_viewport(viewporter_, surface_);
  if (viewport_ && fracMgr_) {
    fracScale_ =
        wp_fractional_scale_manager_v1_get_fractional_scale(fracMgr_, surface_);
    wp_fractional_scale_v1_add_listener(fracScale_, &fracListener, this);
  }
  chooseScale(); // best guess now; refined by the events above
  // Wrap that surface as an xdg_surface so it can become a desktop window.
  xdg_surf_ = xdg_wm_base_get_xdg_surface(wm_base_, surface_);
  // Register the configure/ack handler on the xdg_surface.
  xdg_surface_add_listener(xdg_surf_, &surfListener, this);

  // Promote the xdg_surface to a toplevel (a normal, movable/resizable
  // top-level window).
  toplevel_ = xdg_surface_get_toplevel(xdg_surf_);
  // Register the configure/close handlers on the toplevel.
  xdg_toplevel_add_listener(toplevel_, &toplevelListener, this);
  // Set the window's title as shown in taskbars/window switchers.
  xdg_toplevel_set_title(toplevel_, title.c_str());

  // If no explicit size was given, ask the compositor to start us
  // maximized (unlike fullscreen, the window stays an ordinary toplevel).
  // The compositor's first configure event reports the real work-area
  // size via toplevelConfigure -> pendingWidth_/pendingHeight_, which
  // surfaceConfigure() then applies via resize().
  if (startMaximized_) {
    xdg_toplevel_set_maximized(toplevel_);
    maximized_ = true; // keep our own tracking flag in sync, so
                       // requestMaximize() correctly un-maximizes next
  }

  // Commit the surface state now, which triggers the compositor's first
  // configure event.
  wl_surface_commit(surface_); // triggers the first configure event
// Ends the Windows/Linux construction branch.
#endif
}

// Out-of-line destructor definition.
inline LiteUIImpl::~LiteUIImpl() {
  if (activeInstance_ == this)
    activeInstance_ = nullptr;
  if (hasRoot_)
    root_.freeTextResources(); // must run before releasing d2dFactory_ / before
                               // eglMakeCurrent(NO_CONTEXT) below

// Windows-specific teardown path.
#if defined(_WIN32)
  // Release the Direct3D 11 / Direct2D device stack — order matters: the
  // contexts, swap chain and devices must go before the factory that
  // created them.
  releaseDeviceResources();
  if (d2dFactory_)
    d2dFactory_->Release();
  teardownFileDrop();
  // Destroy the native window if it was successfully created.
  if (hwnd_)
    DestroyWindow(hwnd_);
// Linux/Wayland-specific teardown path.
#else
  if (eglDisplay_ != EGL_NO_DISPLAY) {
    canvasGl_.destroy(); // needs the context still current
    eglMakeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (rectProgram_)
      glDeleteProgram(rectProgram_);
    if (flatProgram_)
      glDeleteProgram(flatProgram_);
    if (texProgram_)
      glDeleteProgram(texProgram_);
    if (canvasProgram_)
      glDeleteProgram(canvasProgram_);
    if (quadVbo_)
      glDeleteBuffers(1, &quadVbo_);
    if (flatVbo_)
      glDeleteBuffers(1, &flatVbo_);
    if (eglSurface_ != EGL_NO_SURFACE)
      eglDestroySurface(eglDisplay_, eglSurface_);
    if (eglContext_ != EGL_NO_CONTEXT)
      eglDestroyContext(eglDisplay_, eglContext_);
    eglTerminate(eglDisplay_);
  }
  if (eglWindow_)
    wl_egl_window_destroy(eglWindow_);
  // HiDPI objects (the viewport must go before the surface it extends).
  if (fracScale_)
    wp_fractional_scale_v1_destroy(fracScale_);
  if (fracMgr_)
    wp_fractional_scale_manager_v1_destroy(fracMgr_);
  if (viewport_)
    wp_viewport_destroy(viewport_);
  if (viewporter_)
    wp_viewporter_destroy(viewporter_);
  for (auto &o : outputs_)
    wl_output_destroy(o.output);
  outputs_.clear();
  // Pens and touch.
  for (auto &t : tabletTools_)
    if (t->tool)
      zwp_tablet_tool_v2_destroy(t->tool);
  tabletTools_.clear();
  if (tabletSeat_)
    zwp_tablet_seat_v2_destroy(tabletSeat_);
  if (tabletManager_)
    zwp_tablet_manager_v2_destroy(tabletManager_);
  if (touch_)
    wl_touch_destroy(touch_);
  if (toolCursorSurface_)
    wl_surface_destroy(toolCursorSurface_);
  // Destroy the cursor surface and theme if they were created.
  if (cursorSurface_)
    wl_surface_destroy(cursorSurface_);
  if (cursorTheme_)
    wl_cursor_theme_destroy(cursorTheme_);
  // Destroy the decoration-mode object if one was requested.
  if (toplevel_decoration_)
    zxdg_toplevel_decoration_v1_destroy(toplevel_decoration_);
  if (keyboard_) {
    // release (v3+) also frees the compositor-side object; destroy only
    // frees our proxy.
#ifdef WL_KEYBOARD_RELEASE_SINCE_VERSION
    if (wl_keyboard_get_version(keyboard_) >= WL_KEYBOARD_RELEASE_SINCE_VERSION)
      wl_keyboard_release(keyboard_);
    else
#endif
      wl_keyboard_destroy(keyboard_);
  }
  if (xkbState_)
    xkb_state_unref(xkbState_);
  if (xkbKeymap_)
    xkb_keymap_unref(xkbKeymap_);
  if (xkbContext_)
    xkb_context_unref(xkbContext_);
  if (repeatTimerFd_ >= 0)
    close(repeatTimerFd_);
  if (wakeFd_ >= 0)
    close(wakeFd_);
  // Release the pointer device if one was obtained.
  if (pointer_) {
#ifdef WL_POINTER_RELEASE_SINCE_VERSION
    if (wl_pointer_get_version(pointer_) >= WL_POINTER_RELEASE_SINCE_VERSION)
      wl_pointer_release(pointer_);
    else
#endif
      wl_pointer_destroy(pointer_);
  }
  // The data device hangs off the seat: destroy it first.
  wlClip_.shutdown();
  // Release the seat object if one was bound.
  if (seat_) {
#ifdef WL_SEAT_RELEASE_SINCE_VERSION
    if (wl_seat_get_version(seat_) >= WL_SEAT_RELEASE_SINCE_VERSION)
      wl_seat_release(seat_);
    else
#endif
      wl_seat_destroy(seat_);
  }
  // Destroy the toplevel object if one was created.
  if (toplevel_)
    xdg_toplevel_destroy(toplevel_);
  // Destroy the xdg_surface wrapper if one was created.
  if (xdg_surf_)
    xdg_surface_destroy(xdg_surf_);
  // Destroy the raw surface if one was created.
  if (surface_)
    wl_surface_destroy(surface_);
  // Disconnect from the compositor if a connection was established.
  if (display_)
    wl_display_disconnect(display_);
// Ends the Windows/Linux teardown branch.
#endif
}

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

View View::toView(Image img) {
  auto state = std::make_shared<ImageState>();

  // A dynamic source is polled every dispatch cycle (see
  // canvasPoll below); a fixed value or path/memoryData is
  // resolved exactly once, right here, matching the old one-shot-decode
  // behavior.
  std::function<std::shared_ptr<CanvasImage>()> sourceFn;
  std::function<std::shared_ptr<ImageBuffer>()> hdrFn;
  std::string err;
  std::shared_ptr<ImageBuffer> hdrFixed;
  if (auto *hf = std::get_if<std::function<std::shared_ptr<ImageBuffer>()>>(
          &img.hdrSource))
    hdrFn = *hf;
  else if (auto *hp = std::get_if<std::shared_ptr<ImageBuffer>>(&img.hdrSource))
    hdrFixed = *hp;

  // High-precision source: resolved to an RGBA8 display copy; the rest of
  // this function (sizing, fit, paint, bitmap cache) is unchanged.
  const bool hdrMode = static_cast<bool>(hdrFn) || hdrFixed;
  std::function<DisplaySettings()> settingsFn;
  if (auto *sf =
          std::get_if<std::function<DisplaySettings()>>(&img.displaySettings))
    settingsFn = *sf;
  if (hdrMode) {
    state->hdr = hdrFn ? hdrFn() : hdrFixed;
    if (settingsFn)
      state->settings = settingsFn();
    else if (auto *fs = std::get_if<DisplaySettings>(&img.displaySettings))
      state->settings = *fs;
    if (state->hdr) {
      if (auto disp = liteui_image::toCanvasImage(*state->hdr, state->settings))
        state->pixels = std::make_shared<CanvasImage>(std::move(*disp));
      else
        err = "liteui: could not convert the high-precision image for display";
    }
  } else if (auto *fn =
                 std::get_if<std::function<std::shared_ptr<CanvasImage>()>>(
                     &img.source)) {
    sourceFn = *fn;
    state->pixels = sourceFn ? sourceFn() : nullptr;
  } else if (auto *fixed =
                 std::get_if<std::shared_ptr<CanvasImage>>(&img.source);
             fixed && *fixed) {
    state->pixels = *fixed;
  } else if (!img.path.empty()) {
    if (auto decoded = liteui_image::decodeFile(img.path, &err))
      state->pixels = std::make_shared<CanvasImage>(std::move(*decoded));
  } else if (!img.memoryData.empty()) {
    if (auto decoded = liteui_image::decodeMemory(img.memoryData.data(),
                                                  img.memoryData.size(), &err))
      state->pixels = std::make_shared<CanvasImage>(std::move(*decoded));
  }

  auto onLoad = img.onLoad;
  auto onError = img.onError;
  if (state->pixels && onLoad)
    onLoad(state->pixels->width, state->pixels->height);
  else if (!state->pixels && onError)
    onError(err.empty() ? "liteui: no image source given" : err);

  View v;
  v.style = std::move(img.style);
  v.isCanvas = true;

  // Fit-size defaulting: for a STATIC source this is a one-time pixel
  // size, same as before. For a DYNAMIC source, install a
  // std::function<Size()> instead — checkForUpdates() already knows how
  // to re-poll a dynamic style.width/height on every View (see its
  // generic per-field handling), so swapping to a differently-sized
  // image reflows automatically with no new machinery.
  bool widthIsFit = std::get_if<Size>(&v.style.width) &&
                    std::get<Size>(v.style.width).kind == Size::Kind::Fit;
  bool heightIsFit = std::get_if<Size>(&v.style.height) &&
                     std::get<Size>(v.style.height).kind == Size::Kind::Fit;
  if (sourceFn || hdrFn) {
    if (widthIsFit)
      v.style.width = std::function<Size()>([state] {
        return state->pixels
                   ? Size::pixel(static_cast<float>(state->pixels->width))
                   : Size::fit();
      });
    if (heightIsFit)
      v.style.height = std::function<Size()>([state] {
        return state->pixels
                   ? Size::pixel(static_cast<float>(state->pixels->height))
                   : Size::fit();
      });
  } else if (state->pixels) {
    if (widthIsFit)
      v.style.width = Size::pixel(static_cast<float>(state->pixels->width));
    if (heightIsFit)
      v.style.height = Size::pixel(static_cast<float>(state->pixels->height));
  }

  ObjectFit fit = img.fit;
  const ImageSampling sampling = img.sampling;
  Color bg = img.backgroundColor;

  // Polled every dispatch cycle exactly like TextInput's blink timer
  // (see toView(TextInput)) — re-invokes sourceFn, and if it handed back
  // a different shared_ptr than last time, swaps it in, re-fires
  // onLoad/onError, and marks this canvas dirty. A no-op (one call, one
  // pointer compare) for a static source, since sourceFn is empty there.
  v.canvasDamage = state->damage;
  v.canvasPoll = [state, sourceFn, hdrFn, hdrMode, settingsFn, onLoad,
                  onError] {
    if (hdrMode && (hdrFn || settingsFn)) {
      std::shared_ptr<ImageBuffer> next = hdrFn ? hdrFn() : state->hdr;
      const DisplaySettings cur = settingsFn ? settingsFn() : state->settings;
      const bool bufferChanged = next != state->hdr;
      if (bufferChanged || !(cur == state->settings)) {
        state->hdr = next;
        state->settings = cur;
        std::shared_ptr<CanvasImage> disp;
        if (next)
          if (auto d = liteui_image::toCanvasImage(*next, cur))
            disp = std::make_shared<CanvasImage>(std::move(*d));
        // The new copy is allocated while the old one is still alive; the
        // old one is parked until the next paint (see ImageState::retired).
        if (state->pixels)
          state->retired.push_back(std::move(state->pixels));
        state->pixels = std::move(disp);
        state->markDirty();
        if (state->pixels && onLoad && bufferChanged)
          onLoad(state->pixels->width, state->pixels->height);
        else if (!state->pixels && onError)
          onError(next ? "liteui: could not convert the high-precision image "
                         "for display"
                       : "liteui: dynamic image source returned null");
      }
    }
    if (sourceFn) {
      std::shared_ptr<CanvasImage> next = sourceFn();
      if (next != state->pixels) {
        state->pixels = next;
        state->markDirty();
        if (state->pixels && onLoad)
          onLoad(state->pixels->width, state->pixels->height);
        else if (!state->pixels && onError)
          onError("liteui: dynamic image source returned null");
      }
    }
  };

  v.onPaint = [state, fit, bg, sampling](CanvasContext &ctx) {
    if (bg.a > 0) {
      ctx.setFillColor(bg);
      ctx.fillRect(0, 0, ctx.width(), ctx.height());
    }
    if (!state->pixels)
      return;
    const CanvasImage &im = *state->pixels;
    if (im.width <= 0 || im.height <= 0)
      return;
    float cw = ctx.width(), ch = ctx.height();
    float iw = static_cast<float>(im.width), ih = static_cast<float>(im.height);
    float dw = cw, dh = ch, dx = 0, dy = 0;
    switch (fit) {
    case ObjectFit::Fill:
      break;
    case ObjectFit::None:
      dw = iw;
      dh = ih;
      dx = (cw - dw) / 2.0f;
      dy = (ch - dh) / 2.0f;
      break;
    case ObjectFit::Contain:
    case ObjectFit::ScaleDown: {
      float scale = std::min(cw / iw, ch / ih);
      if (fit == ObjectFit::ScaleDown)
        scale = std::min(scale, 1.0f);
      dw = iw * scale;
      dh = ih * scale;
      dx = (cw - dw) / 2.0f;
      dy = (ch - dh) / 2.0f;
      break;
    }
    case ObjectFit::Cover: {
      float scale = std::max(cw / iw, ch / ih);
      dw = iw * scale;
      dh = ih * scale;
      dx = (cw - dw) / 2.0f;
      dy = (ch - dh) / 2.0f;
      break;
    }
    }
    ctx.save();
    ctx.setImageSampling(sampling);
    ctx.drawImage(im, dx, dy, dw, dh);
    ctx.restore();
    state->retired.clear(); // the backend cache now refers to `im`
  };

  return v;
}

View View::toView(Svg s) {
  std::string err;
  auto doc = std::make_shared<std::optional<liteui_svg::Document>>();
  *doc = s.path.empty() ? liteui_svg::parseString(s.source)
                        : liteui_svg::parseFile(s.path, &err);

  if (doc->has_value() && s.onLoad)
    s.onLoad();
  else if (!doc->has_value() && s.onError)
    s.onError(err.empty() ? "liteui: no SVG source given or failed to parse"
                          : err);

  View v;
  v.style = std::move(s.style);
  v.isCanvas = true;

  if (doc->has_value()) {
    if (std::get_if<Size>(&v.style.width) &&
        std::get<Size>(v.style.width).kind == Size::Kind::Fit)
      v.style.width = Size::pixel((*doc)->width);
    if (std::get_if<Size>(&v.style.height) &&
        std::get<Size>(v.style.height).kind == Size::Kind::Fit)
      v.style.height = Size::pixel((*doc)->height);
  }

  ObjectFit fit = s.fit;
  Color bg = s.backgroundColor;

  v.onPaint = [doc, fit, bg](CanvasContext &ctx) {
    if (bg.a > 0) {
      ctx.setFillColor(bg);
      ctx.fillRect(0, 0, ctx.width(), ctx.height());
    }
    if (!doc->has_value())
      return;
    const liteui_svg::Document &d = **doc;
    if (d.width <= 0 || d.height <= 0)
      return;
    float cw = ctx.width(), ch = ctx.height();
    float sx = cw / d.width, sy = ch / d.height, dx = 0, dy = 0;
    switch (fit) {
    case ObjectFit::Fill:
      break;
    case ObjectFit::None:
      sx = sy = 1.0f;
      dx = (cw - d.width) / 2.0f;
      dy = (ch - d.height) / 2.0f;
      break;
    case ObjectFit::Contain:
    case ObjectFit::ScaleDown: {
      float scale = std::min(sx, sy);
      if (fit == ObjectFit::ScaleDown)
        scale = std::min(scale, 1.0f);
      sx = sy = scale;
      dx = (cw - d.width * scale) / 2.0f;
      dy = (ch - d.height * scale) / 2.0f;
      break;
    }
    case ObjectFit::Cover: {
      float scale = std::max(sx, sy);
      sx = sy = scale;
      dx = (cw - d.width * scale) / 2.0f;
      dy = (ch - d.height * scale) / 2.0f;
      break;
    }
    }
    ctx.save();
    ctx.translate(dx, dy);
    ctx.scale(sx, sy);
    for (const auto &shape : d.shapes) {
      ctx.save();
      ctx.transformBy(shape.transform.a, shape.transform.b, shape.transform.c,
                      shape.transform.d, shape.transform.e, shape.transform.f);
      ctx.beginPath();
      for (const auto &op : shape.ops) {
        switch (op.kind) {
        case liteui_svg::PathOp::Kind::Move:
          ctx.moveTo(op.x, op.y);
          break;
        case liteui_svg::PathOp::Kind::Line:
          ctx.lineTo(op.x, op.y);
          break;
        case liteui_svg::PathOp::Kind::Cubic:
          ctx.bezierCurveTo(op.c1x, op.c1y, op.c2x, op.c2y, op.x, op.y);
          break;
        case liteui_svg::PathOp::Kind::Quad:
          ctx.quadraticCurveTo(op.qx, op.qy, op.x, op.y);
          break;
        case liteui_svg::PathOp::Kind::Close:
          ctx.closePath();
          break;
        }
      }
      if (shape.hasFill) {
        ctx.setFillColor(shape.fill);
        ctx.fill(shape.evenOdd ? FillRule::EvenOdd : FillRule::NonZero);
      }
      if (shape.hasStroke) {
        ctx.setStrokeColor(shape.stroke);
        ctx.setLineWidth(shape.strokeWidth);
        ctx.setLineCap(shape.lineCap == 1   ? LineCap::Round
                       : shape.lineCap == 2 ? LineCap::Square
                                            : LineCap::Butt);
        ctx.setLineJoin(shape.lineJoin == 1   ? LineJoin::Round
                        : shape.lineJoin == 2 ? LineJoin::Bevel
                                              : LineJoin::Miter);
        ctx.setMiterLimit(shape.miterLimit);
        ctx.setLineDash(shape.dashArray);
        ctx.setLineDashOffset(shape.dashOffset);
        ctx.stroke();
      }
      ctx.restore();
    }
    ctx.restore();
  };
  return v;
}

inline void LiteUIImpl::requestRepaint() {
  pollAndRelayout();
#if defined(_WIN32)
  if (hwnd_)
    InvalidateRect(hwnd_, nullptr, FALSE);
#else
  if (eglReady_)
    redraw();
#endif
}

#if defined(_WIN32)
inline int LiteUIImpl::addInterval(int ms, std::function<void()> fn) {
  UINT_PTR id =
      SetTimer(hwnd_, timers_.size() + 1, static_cast<UINT>(ms), nullptr);
  timers_[id] = std::move(fn);
  return static_cast<int>(id);
}
inline void LiteUIImpl::removeInterval(int handle) {
  KillTimer(hwnd_, static_cast<UINT_PTR>(handle));
  timers_.erase(static_cast<UINT_PTR>(handle));
}
inline void LiteUIImpl::wake() {
  if (!hwnd_)
    return;
  // PostMessage is documented as callable from any thread. Only post if none
  // is already waiting; WndProc clears the flag when it picks it up.
  if (!wakePending_.exchange(true) && !PostMessageW(hwnd_, kWakeMsg, 0, 0))
    wakePending_.store(false); // queue full: let the next wake() retry
}
#else
inline int LiteUIImpl::addInterval(int ms, std::function<void()> fn) {
  int fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK);
  itimerspec spec{};
  spec.it_value.tv_sec = ms / 1000;
  spec.it_value.tv_nsec = (ms % 1000) * 1000000L;
  spec.it_interval = spec.it_value; // repeating
  timerfd_settime(fd, 0, &spec, nullptr);
  int handle = nextIntervalHandle_++;
  intervalHandleToFd_[handle] = fd;
  intervalTimers_.push_back({fd, std::move(fn)});
  return handle;
}
inline void LiteUIImpl::removeInterval(int handle) {
  auto it = intervalHandleToFd_.find(handle);
  if (it == intervalHandleToFd_.end())
    return;
  int fd = it->second;
  intervalTimers_.erase(
      std::remove_if(intervalTimers_.begin(), intervalTimers_.end(),
                     [fd](const IntervalTimer &t) { return t.fd == fd; }),
      intervalTimers_.end());
  close(fd);
  intervalHandleToFd_.erase(it);
}
inline void LiteUIImpl::wake() {
  if (wakeFd_ < 0)
    return;
  const uint64_t one = 1;
  // Nonblocking eventfd: this can only fail if the 64-bit counter is full,
  // in which case it is already readable and a wake is already pending.
  if (write(wakeFd_, &one, sizeof one) < 0) {
  }
}
#endif

inline void LiteUIImpl::setRoot(View view) {
  // Every one of these is a raw View* into root_'s subtree. root_ is
  // about to be destroyed (freeTextResources() below, then replaced) —
  // leaving any of these pointing at it would dangle the moment the old
  // tree's destructor runs, and the next dispatched event (a keypress
  // via focusedView_, a scroll via scrollDrag_.target, ...) would then use-after-free.
  focusedView_ = nullptr;
  ptrRouter_.invalidate();
  scrollDrag_ = ScrollDrag{};
  if (hasRoot_)
    root_.freeTextResources();
  root_ = std::move(view);
  hasRoot_ = true;
  ptrRouter_.root = &root_;
  // First pass: runs every onLayout callback (e.g. a track capturing its
  // own width into a plain variable) so any positionSource/valueSource
  // that reads such app-side state sees a real value, not whatever it
  // was default-initialized to.
  relayout();
  // Now poll dynamic sources — textSource/valueSource/positionSource/etc.
  // — so a Text with only `source` set isn't blank, and anything whose
  // source depends on state the pass above just populated computes
  // correctly instead of against stale zeros.
  checkForUpdates(root_);
  // Second pass: applies whatever checkForUpdates just wrote (e.g. the
  // now-correct style.left from positionSource) to the actual layout
  // before the first paint.
  relayout();
#if defined(_WIN32)
  if (hwnd_)
    InvalidateRect(hwnd_, nullptr, FALSE);
#else
  if (eglReady_)
    redraw();
#endif
}

// Out-of-line definition of the blocking event loop.
inline void LiteUIImpl::run() {
// Windows-specific message loop.
#if defined(_WIN32)
  // Storage for each retrieved message.
  MSG msg;
  // GetMessage blocks until a message arrives and returns 0 on WM_QUIT, ending
  // the loop.
  while (GetMessage(&msg, nullptr, 0, 0)) {
    // Translate virtual-key messages into character messages (needed for text
    // input).
    TranslateMessage(&msg);
    // Send the message on to WndProc for handling.
    DispatchMessage(&msg);
  }
// Linux/Wayland-specific event loop.
#else
  while (running_) {
    // Apply the newest pointer position (one drag/hover update + at most one
    // redraw) before blocking. Must happen here, outside the
    // prepare_read/read_events window below — see flushPendingMotion.
    flushPendingMotion();
    flushPendingPen(); // parked pen/touch motion, with all its samples
    while (wl_display_prepare_read(display_) != 0)
      wl_display_dispatch_pending(display_);
    // Events dispatched by the loop above may have recorded fresh motion.
    // Give up the read intent and go around again to flush it, rather than
    // sleeping in poll() with an unapplied pointer position.
    if (motionPending_ || penTouchPending_) {
      wl_display_cancel_read(display_);
      continue;
    }
    wl_display_flush(display_);

    std::vector<pollfd> fds;
    fds.push_back({wl_display_get_fd(display_), POLLIN, 0});
    size_t repeatIdx = fds.size();
    if (repeatTimerFd_ >= 0)
      fds.push_back({repeatTimerFd_, POLLIN, 0});
    size_t wakeIdx = fds.size();
    if (wakeFd_ >= 0)
      fds.push_back({wakeFd_, POLLIN, 0});
    size_t intervalStart = fds.size();
    for (auto &t : intervalTimers_)
      fds.push_back({t.fd, POLLIN, 0});
    // In-flight clipboard writes (a reader's pipe was full): see WlClipboard.
    const size_t clipStart = fds.size();
    const size_t clipCount = wlClip_.appendPollFds(fds);

    int n = poll(fds.data(), static_cast<nfds_t>(fds.size()),
                 wlClip_.pollTimeoutMs());
    if (n < 0) {
      wl_display_cancel_read(display_);
      break;
    }
    if (fds[0].revents & POLLIN)
      wl_display_read_events(display_);
    else
      wl_display_cancel_read(display_);
    wl_display_dispatch_pending(display_);
    wlClip_.servicePolled(fds.data() + clipStart, clipCount);

    if (repeatTimerFd_ >= 0 && fds[repeatIdx].revents & POLLIN)
      fireRepeatIfDue();

    for (size_t i = 0; i < intervalTimers_.size(); ++i) {
      if (fds[intervalStart + i].revents & POLLIN) {
        uint64_t exp;
        {
          ssize_t n = read(intervalTimers_[i].fd, &exp, sizeof(exp));
          (void)n; // timerfd drain; value unused
        }
        intervalTimers_[i].fn();
        requestRepaint();
      }
    }

    // wake() from another thread. Handled after the interval timers because
    // the handler is free to add/remove intervals, which would shift the
    // indices the loop above relies on.
    if (wakeFd_ >= 0 && (fds[wakeIdx].revents & POLLIN)) {
      uint64_t n;
      if (read(wakeFd_, &n, sizeof n) > 0) { // drain: N wakes -> one callback
        if (wakeHandler_)
          wakeHandler_();
        requestRepaint();
      }
    }
  }
#endif
}

static LiteUI *liteui_currentFacade_ = nullptr;
LiteUI::LiteUI(const std::string &title, int width, int height,
               bool hideTitlebar)
    : p_(new LiteUIImpl(title, width, height, hideTitlebar)) {
  liteui_currentFacade_ = this;
}
LiteUI::~LiteUI() {
  if (liteui_currentFacade_ == this)
    liteui_currentFacade_ = nullptr;
  delete p_;
}
void LiteUI::run() { p_->run(); }
void LiteUI::setRoot(View view) { p_->setRoot(std::move(view)); }
void LiteUI::requestClose() { p_->requestClose(); }
void LiteUI::requestMinimize() { p_->requestMinimize(); }
void LiteUI::requestMaximize() { p_->requestMaximize(); }
void LiteUI::requestMove() { p_->requestMove(); }
bool LiteUI::isMaximized() const { return p_->isMaximized(); }
void LiteUI::setOnCloseRequest(std::function<void()> fn) {
  p_->setOnCloseRequest(std::move(fn));
}
void LiteUI::forceClose() { p_->forceClose(); }
KeyModifiers LiteUI::modifiers() const { return p_->modifiers(); }
int LiteUI::addInterval(int ms, std::function<void()> fn) {
  return p_->addInterval(ms, std::move(fn));
}
void LiteUI::removeInterval(int handle) { p_->removeInterval(handle); }
void LiteUI::setWindowBackground(Color c) { p_->setWindowBackground(c); }
void LiteUI::setScrollbarColors(Color track, Color thumb) {
  p_->setScrollbarColors(track, thumb);
}
void LiteUI::addShortcut(KeyModifiers mods, Key key, std::function<void()> fn) {
  p_->addShortcut(mods, key, std::move(fn));
}
void LiteUI::requestRepaint() { p_->requestRepaint(); }
LiteUI *LiteUI::current() { return liteui_currentFacade_; }
void LiteUI::wake() { p_->wake(); }
float LiteUI::contentScale() const { return p_->contentScale(); }
void LiteUI::setScaleChangedHandler(std::function<void()> fn) {
  p_->setScaleChangedHandler(std::move(fn));
}
void LiteUI::setFileDropHandler(std::function<void(DropEvent &)> fn) {
  p_->setFileDropHandler(std::move(fn));
}
void LiteUI::setWakeHandler(std::function<void()> fn) {
  p_->setWakeHandler(std::move(fn));
}

