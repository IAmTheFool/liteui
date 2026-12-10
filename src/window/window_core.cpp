// window/window_core.cpp
//
// LiteUIImpl: the platform-independent window logic (scrolling, focus, pointer feed, layout
// bookkeeping, change detection).

#include "window/window_impl.hpp"
#include <ranges>

void LiteUIImpl::handleCloseRequested() {
    if (onCloseRequest_)
      onCloseRequest_();
    else
      forceClose();
  }

void LiteUIImpl::relayout() {
    if (!hasRoot_)
      return;
    // No built-in titlebar on Linux, and on Windows either none (frameless,
    // the default) or the native one outside the client area — in every case
    // the root view owns the whole client area.
    liteui_layout::layoutRoot(root_, static_cast<float>(width_),
                              static_cast<float>(height_));
  }

LiteUIImpl::PixRect LiteUIImpl::vThumbRect(const View &v) {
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

LiteUIImpl::PixRect LiteUIImpl::hThumbRect(const View &v) {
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

LiteUIImpl::ScrollPress LiteUIImpl::resolveScrollTarget(View &v, float x, float y,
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
    for (auto &child : std::views::reverse(v.children)) {
      if (child.style.position == Position::Absolute ||
          resolveDynamic(child.style.display, child.computed.resolvedDisplay) ==
              Display::None)
        continue;
      ScrollPress r = resolveScrollTarget(child, x, y, childClip);
      if (r.kind != ScrollHit::None)
        return r;
    }
    if (v.scrollsX() || v.scrollsY())
      return {ScrollHit::Content, &v, 0};
    return {};
  }

bool LiteUIImpl::beginScrollPress(float x, float y,
                        uint32_t pointerId) {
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

bool LiteUIImpl::updateScrollDrag(float x, float y,
                        uint32_t pointerId) {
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

bool LiteUIImpl::endScrollPress(float x, float y, const PointerEvent *e) {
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

bool LiteUIImpl::applyWheelScroll(float x, float y, float deltaX, float deltaY) {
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

bool LiteUIImpl::checkForUpdates(View &v) {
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

bool LiteUIImpl::reconcileChildren(View &v, const std::vector<std::string> &keys) {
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

void LiteUIImpl::invalidateViewPointers() {
    ptrRouter_.invalidate(); // press and capture targets, silently
    dropDisp_.forget();
    scrollDrag_ = {};
    focusedView_ = nullptr;
  }

bool LiteUIImpl::pollAndRelayout() {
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

void LiteUIImpl::setFocus(View *v) {
    if (v == focusedView_)
      return;
    if (focusedView_ && focusedView_->onBlur)
      focusedView_->onBlur();
    focusedView_ = v;
    if (focusedView_ && focusedView_->onFocus)
      focusedView_->onFocus();
  }

bool LiteUIImpl::dispatchKeyDown(KeyEvent e) {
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

bool LiteUIImpl::dispatchKeyUp(KeyEvent e) {
    if (focusedView_ && focusedView_->onKeyUp) {
      focusedView_->onKeyUp(e);
      pollAndRelayout();
      return true;
    }
    return false;
  }

bool LiteUIImpl::dispatchTextInput(uint32_t codepoint) {
    if (focusedView_ && focusedView_->onTextInput) {
      focusedView_->onTextInput(codepoint);
      pollAndRelayout();
      return true;
    }
    return false;
  }

PointerEvent LiteUIImpl::makePointerEvent(float x, float y,
                                MouseButton btn) const {
    PointerEvent e;
    e.windowX = e.x = x;
    e.windowY = e.y = y;
    e.button = btn;
    e.mods = modifiers();
    e.type = PointerType::Mouse;
    return e;
  }

bool LiteUIImpl::feedPointer(const PointerFrame &f) {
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

bool LiteUIImpl::cancelPointerInput(uint32_t id) {
    ptrRouter_.cancelPointer(id);
    if (scrollDrag_.mode != DragMode::None && scrollOwner_ == id)
      scrollDrag_ = {};
    fedButtons_.erase(id);
    return true;
  }

bool LiteUIImpl::penLeftRange(uint32_t id) {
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

uint64_t LiteUIImpl::widenMs32(uint32_t t) {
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

bool LiteUIImpl::dispatchWheel(float x, float y, float dx, float dy,
                     bool precise) {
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
