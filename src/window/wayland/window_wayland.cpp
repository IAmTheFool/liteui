// window/wayland/window_wayland.cpp
//
// LiteUIImpl, Wayland backend: registry, surfaces and scale, window management, cursor,
// construction/teardown, event loop, timers.

#include "window/window_impl.hpp"

void LiteUIImpl::requestClose() {
    running_ = false;
  }

void LiteUIImpl::requestMinimize() {
    if (toplevel_)
      xdg_toplevel_set_minimized(toplevel_);
  }

void LiteUIImpl::requestMaximize() {
    if (!toplevel_)
      return;
    if (maximized_)
      xdg_toplevel_unset_maximized(toplevel_);
    else
      xdg_toplevel_set_maximized(toplevel_);
    maximized_ = !maximized_;
  }

bool LiteUIImpl::isMaximized() const {
    return maximized_;
  }

void LiteUIImpl::requestMove() {
    if (seat_ && toplevel_)
      xdg_toplevel_move(toplevel_, seat_, lastPressSerial_);
  }

void LiteUIImpl::forceClose() {
    running_ = false;
  }

KeyModifiers LiteUIImpl::modifiers() const {
    return modState_;
  }

void LiteUIImpl::finishDropDispatch() {
    pollAndRelayout();
    redraw();
  }

LiteUIImpl::OutputInfo * LiteUIImpl::findOutput(wl_output *o) {
    for (auto &i : outputs_)
      if (i.output == o)
        return &i;
    return nullptr;
  }

void LiteUIImpl::chooseScale() {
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

void LiteUIImpl::setScale(float s, bool frac) {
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

void LiteUIImpl::applyScaleGeometry() {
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

void LiteUIImpl::freeScaleDependentResources() {
    if (!eglReady_)
      return;
    makeContextCurrent();
    if (hasRoot_)
      root_.freeTextResources();
  }

void LiteUIImpl::reloadCursorTheme() {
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

void LiteUIImpl::surfaceEnter(void *data, wl_surface *, wl_output *o) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (auto *i = self->findOutput(o))
      i->entered = true;
    self->chooseScale();
  }

void LiteUIImpl::surfaceLeave(void *data, wl_surface *, wl_output *o) {
    auto *self = static_cast<LiteUIImpl *>(data);
    if (auto *i = self->findOutput(o))
      i->entered = false;
    self->chooseScale();
  }

void LiteUIImpl::surfaceConfigure(void *data, xdg_surface *xs, uint32_t serial) {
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

void LiteUIImpl::toplevelConfigure(void *data, xdg_toplevel *, int32_t width,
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

void LiteUIImpl::registryGlobal(void *data, wl_registry *registry, uint32_t name,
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

uint32_t LiteUIImpl::resizeEdgeAt(double px, double py) const {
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

const char * LiteUIImpl::cursorNameForEdge(uint32_t edge) {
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

LiteUIImpl::CursorNames LiteUIImpl::xcursorNames(Cursor c) {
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

void LiteUIImpl::refreshCursor() {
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

void LiteUIImpl::setCursor(const char *name, const char *alt) {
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

void LiteUIImpl::resize(int newWidth, int newHeight) {
    width_ = newWidth;
    height_ = newHeight;
    applyScaleGeometry(); // buffer = logical size * scale_, mapped to width_ x height_
    relayout();

    pollAndRelayout();
    if (eglReady_)
      redraw();
  }

LiteUIImpl::LiteUIImpl(const std::string &title, int w, int h,
                              bool hideTitlebar)
    : width_(w > 0 ? w : 800), height_(h > 0 ? h : 600) {
  startMaximized_ = (w <= 0 || h <= 0);
  hideTitlebar_ = hideTitlebar;
  activeInstance_ = this;
  ptrRouter_.poll = [this] { return pollAndRelayout(); };
  ptrRouter_.focus = [this](View *v) { setFocus(v); };
// Windows-specific construction path.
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
}

LiteUIImpl::~LiteUIImpl() {
  if (activeInstance_ == this)
    activeInstance_ = nullptr;
  if (hasRoot_)
    root_.freeTextResources(); // must run before releasing d2dFactory_ / before
                               // eglMakeCurrent(NO_CONTEXT) below

// Windows-specific teardown path.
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
}

void LiteUIImpl::requestRepaint() {
  pollAndRelayout();
  if (eglReady_)
    redraw();
}

int LiteUIImpl::addInterval(int ms, std::function<void()> fn) {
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

void LiteUIImpl::removeInterval(int handle) {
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

void LiteUIImpl::wake() {
  if (wakeFd_ < 0)
    return;
  const uint64_t one = 1;
  // Nonblocking eventfd: this can only fail if the 64-bit counter is full,
  // in which case it is already readable and a wake is already pending.
  if (write(wakeFd_, &one, sizeof one) < 0) {
  }
}

void LiteUIImpl::setRoot(View view) {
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
  if (eglReady_)
    redraw();
}

void LiteUIImpl::run() {
// Windows-specific message loop.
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
}

void View::freeTextResources() {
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
  for (auto &c : children)
    c.freeTextResources();
}
