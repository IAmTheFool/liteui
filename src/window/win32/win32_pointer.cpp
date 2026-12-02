// window/win32/win32_pointer.cpp
//
// LiteUIImpl, Win32 backend: cursor and pointer handling.

#include "window/window_impl.hpp"

LPCTSTR LiteUIImpl::cursorResource(Cursor c) {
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

void LiteUIImpl::refreshCursor() {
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

bool LiteUIImpl::refreshMouseHover(bool *needPoll) {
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

bool LiteUIImpl::handleWinPointer(UINT msg, WPARAM wp) {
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

void LiteUIImpl::winPointerGone(UINT msg, UINT32 wid) {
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
