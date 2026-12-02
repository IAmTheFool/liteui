// window/wayland/wayland_input.cpp
//
// LiteUIImpl, Wayland backend: pointer, keyboard, touch and tablet input.

#include "window/window_impl.hpp"

void LiteUIImpl::seatCapabilities(void *data, wl_seat *seat, uint32_t caps) {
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

bool LiteUIImpl::flushTouch(TouchPoint &p) {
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

bool LiteUIImpl::flushTool(TabletTool &t) {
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

bool LiteUIImpl::flushPenTouchPending() {
    penTouchPending_ = false;
    bool changed = false;
    for (auto &t : tabletTools_)
      if (!t->pending.empty())
        changed |= flushTool(*t);
    for (auto &p : touchPoints_)
      changed |= flushTouch(p);
    return changed;
  }

void LiteUIImpl::touchDown(void *data, wl_touch *, uint32_t serial, uint32_t time,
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

void LiteUIImpl::touchUp(void *data, wl_touch *, uint32_t, uint32_t time,
                      int32_t wlId) {
    auto *self = static_cast<LiteUIImpl *>(data);
    for (auto &p : self->touchPoints_)
      if (p.wlId == wlId && !p.lifted) {
        p.lifted = true;
        p.timeMs = widenMs32(time);
      }
  }

void LiteUIImpl::touchMotion(void *data, wl_touch *, uint32_t time, int32_t wlId,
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

void LiteUIImpl::touchCancel(void *data, wl_touch *) {
    auto *self = static_cast<LiteUIImpl *>(data);
    for (auto &p : self->touchPoints_)
      self->cancelPointerInput(p.id);
    self->touchPoints_.clear();
    if (self->eglReady_)
      self->redraw();
  }

void LiteUIImpl::processTouchFrame() {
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

void LiteUIImpl::setToolCursor(TabletTool &t) {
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

void LiteUIImpl::processToolFrame(TabletTool &t, uint64_t ms) {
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

void LiteUIImpl::toolRemoved(void *data, zwp_tablet_tool_v2 *tool) {
    TabletTool *t = toolOf(data);
    LiteUIImpl *self = t->owner;
    const bool changed = self->penLeftRange(t->id);
    zwp_tablet_tool_v2_destroy(tool);
    std::erase_if(self->tabletTools_,
                  [t](const auto &p) { return p.get() == t; });
    if (changed && self->eglReady_)
      self->redraw();
  }

void LiteUIImpl::toolProximityIn(void *data, zwp_tablet_tool_v2 *, uint32_t serial,
                              zwp_tablet_v2 *, wl_surface *) {
    TabletTool *t = toolOf(data);
    t->proxIn = true;
    t->inProximity = true;
    t->proxSerial = serial;
  }

void LiteUIImpl::toolMotion(void *data, zwp_tablet_tool_v2 *, wl_fixed_t x,
                         wl_fixed_t y) {
    TabletTool *t = toolOf(data);
    t->x = static_cast<float>(wl_fixed_to_double(x));
    t->y = static_cast<float>(wl_fixed_to_double(y));
    t->havePosition = t->dirty = true;
  }

void LiteUIImpl::toolTilt(void *data, zwp_tablet_tool_v2 *, wl_fixed_t tx,
                       wl_fixed_t ty) {
    TabletTool *t = toolOf(data);
    t->tiltX = static_cast<float>(wl_fixed_to_double(tx)); // degrees, -90..90
    t->tiltY = static_cast<float>(wl_fixed_to_double(ty));
    t->dirty = true;
  }

void LiteUIImpl::toolButton(void *data, zwp_tablet_tool_v2 *, uint32_t,
                         uint32_t button, uint32_t state) {
    TabletTool *t = toolOf(data);
    const bool pressed = state == ZWP_TABLET_TOOL_V2_BUTTON_STATE_PRESSED;
    if (button == 0x14b) // BTN_STYLUS  (linux/input-event-codes.h)
      t->stylus1 = pressed;
    else if (button == 0x14c) // BTN_STYLUS2
      t->stylus2 = pressed;
  }

void LiteUIImpl::tabletSeatToolAdded(void *data, zwp_tablet_seat_v2 *,
                                  zwp_tablet_tool_v2 *tool) {
    auto *self = static_cast<LiteUIImpl *>(data);
    auto t = std::make_unique<TabletTool>();
    t->owner = self;
    t->tool = tool;
    t->id = self->nextPenId_++;
    zwp_tablet_tool_v2_add_listener(tool, &toolListener, t.get());
    self->tabletTools_.push_back(std::move(t));
  }

void LiteUIImpl::maybeCreateTabletSeat() {
    if (tabletSeat_ || !tabletManager_ || !seat_)
      return;
    tabletSeat_ = zwp_tablet_manager_v2_get_tablet_seat(tabletManager_, seat_);
    zwp_tablet_seat_v2_add_listener(tabletSeat_, &tabletSeatListener, this);
  }

void LiteUIImpl::pointerEnter(void *data, wl_pointer *, uint32_t serial,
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

void LiteUIImpl::pointerLeave(void *data, wl_pointer *, uint32_t, wl_surface *) {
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

void LiteUIImpl::pointerMotion(void *data, wl_pointer *, uint32_t, wl_fixed_t sx,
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

void LiteUIImpl::flushPendingMotion() {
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

void LiteUIImpl::pointerAxis(void *data, wl_pointer *, uint32_t, uint32_t axis,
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
void LiteUIImpl::pointerAxisSource(void *data, wl_pointer *, uint32_t source) {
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
#endif

#ifdef WL_POINTER_FRAME_SINCE_VERSION
void LiteUIImpl::pointerAxisDiscrete(void *data, wl_pointer *, uint32_t axis,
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
void LiteUIImpl::pointerAxisValue120(void *data, wl_pointer *, uint32_t axis,
                                  int32_t v120) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (axis > 1)
      return;
    self->axis_[axis].v120 += v120;
    self->axis_[axis].hasV120 = true;
    self->axisPending_ = true;
  }
#endif

void LiteUIImpl::flushAxisFrame() {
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

void LiteUIImpl::pointerButton(void *data, wl_pointer *, uint32_t serial, uint32_t,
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

void LiteUIImpl::keyboardKeymap(void *data, wl_keyboard *, uint32_t format,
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

void LiteUIImpl::keyboardLeave(void *data, wl_keyboard *, uint32_t, wl_surface *) {
    auto *self = static_cast<LiteUIImpl *>(data);
    self->wlClip_.setFocused(false);
    self->setFocus(nullptr);
    self->repeatKeycode_ = 0;
  }

void LiteUIImpl::keyboardKey(void *data, wl_keyboard *, uint32_t serial, uint32_t,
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

void LiteUIImpl::keyboardModifiers(void *data, wl_keyboard *, uint32_t,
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

void LiteUIImpl::armRepeatTimer(int delayMs) {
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

void LiteUIImpl::fireRepeatIfDue() {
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

void LiteUIImpl::handlePress(uint32_t serial, MouseButton btn) {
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

void LiteUIImpl::handleRelease(MouseButton btn) {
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
