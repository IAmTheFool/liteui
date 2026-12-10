// window/win32/window_win32.cpp
//
// LiteUIImpl, Win32 backend: window procedure, construction/teardown, event loop, timers.

#include "window/window_impl.hpp"

void LiteUIImpl::requestClose() {
    if (hwnd_)
      PostMessageW(hwnd_, WM_CLOSE, 0, 0);
  }

void LiteUIImpl::requestMinimize() {
    if (hwnd_)
      ShowWindow(hwnd_, SW_MINIMIZE);
  }

void LiteUIImpl::requestMaximize() {
    if (hwnd_)
      ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
  }

bool LiteUIImpl::isMaximized() const {
    return hwnd_ && IsZoomed(hwnd_);
  }

void LiteUIImpl::requestMove() {
    // Can't start the move from here: we're still inside WM_LBUTTONDOWN,
    // which is about to grab the mouse. Leave a note for that handler.
    moveRequested_ = true;
  }

void LiteUIImpl::forceClose() {
    if (hwnd_)
      DestroyWindow(hwnd_);
  }

KeyModifiers LiteUIImpl::modifiers() const {
    return currentModifiers();
  }

void LiteUIImpl::finishDropDispatch() {
    pollAndRelayout();
    if (hwnd_)
      InvalidateRect(hwnd_, nullptr, FALSE);
  }

void LiteUIImpl::setupFileDrop() {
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

void LiteUIImpl::teardownFileDrop() {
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

LRESULT CALLBACK LiteUIImpl::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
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
        auto cu = static_cast<uint32_t>(wp);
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
    default:
      break;
    }
    // Any message not explicitly handled above falls through to Windows'
    // default behavior.
    return DefWindowProcW(hwnd, msg, wp, lp);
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
}

LiteUIImpl::~LiteUIImpl() {
  if (activeInstance_ == this)
    activeInstance_ = nullptr;
  if (hasRoot_)
    root_.freeTextResources(); // must run before releasing d2dFactory_ / before
                               // eglMakeCurrent(NO_CONTEXT) below

// Windows-specific teardown path.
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
}

void LiteUIImpl::requestRepaint() {
  pollAndRelayout();
  if (hwnd_)
    InvalidateRect(hwnd_, nullptr, FALSE);
}

int LiteUIImpl::addInterval(int ms, std::function<void()> fn) {
  UINT_PTR id =
      SetTimer(hwnd_, timers_.size() + 1, static_cast<UINT>(ms), nullptr);
  timers_[id] = std::move(fn);
  return static_cast<int>(id);
}

void LiteUIImpl::removeInterval(int handle) {
  KillTimer(hwnd_, static_cast<UINT_PTR>(handle));
  timers_.erase(static_cast<UINT_PTR>(handle));
}

void LiteUIImpl::wake() {
  if (!hwnd_)
    return;
  // PostMessage is documented as callable from any thread. Only post if none
  // is already waiting; WndProc clears the flag when it picks it up.
  if (!wakePending_.exchange(true) && !PostMessageW(hwnd_, kWakeMsg, 0, 0))
    wakePending_.store(false); // queue full: let the next wake() retry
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
  if (hwnd_)
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void LiteUIImpl::run() {
// Windows-specific message loop.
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
}

void View::freeTextResources() {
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
  for (auto &c : children)
    c.freeTextResources();
}
