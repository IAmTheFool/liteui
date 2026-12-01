// src/core/pointer_router.cpp
//
// Pointer router.

#include "core/pointer_router.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>
#include "liteui/core/dynamic.hpp"
#include "liteui/core/events.hpp"
#include "liteui/core/input.hpp"
#include "liteui/layout/view.hpp"

namespace liteui_pointer {

void collectAbsolutes(const View &v, std::vector<AbsoluteEntry> &out,
                             ClipRect clip) {
  ClipRect childClip = (v.scrollsX() || v.scrollsY())
                           ? clip.intersect(v.computed.x, v.computed.y,
                                            v.computed.w, v.computed.h)
                           : clip;
  for (const auto &child : v.children) {
    if (resolveDynamic(child.style.display, child.computed.resolvedDisplay) ==
        Display::None)
      continue; // a display:none subtree contributes no absolutes either
    if (child.style.position == Position::Absolute)
      out.push_back({&child, static_cast<int>(out.size()),
                     child.style.escapeClip ? ClipRect{} : childClip});
    collectAbsolutes(child, out, childClip);
  }
}

void sortAbsolutes(std::vector<AbsoluteEntry> &absolutes) {
  std::stable_sort(absolutes.begin(), absolutes.end(),
                   [](const AbsoluteEntry &a, const AbsoluteEntry &b) {
                     int za = resolveDynamic(a.view->style.zIndex,
                                             a.view->computed.resolvedZIndex);
                     int zb = resolveDynamic(b.view->style.zIndex,
                                             b.view->computed.resolvedZIndex);
                     if (za != zb)
                       return za < zb;
                     return a.order < b.order;
                   });
}

void Router::invalidate() {
    ++generation_;
    for (auto &p : pointers_) {
      for (int i = 0; i < 3; ++i)
        p->pressed[i] = nullptr;
      p->captured = nullptr;
      p->captureChain.clear();
      p->downMask = 0;
    }
    for (auto &c : lastClick_)
      c = {};
  }

void Router::down(PointerEvent e) {
    if (e.button == MouseButton::None)
      return;
    const MouseButton btn = e.button;
    const int i = idx(btn);
    PointerState &st = stateFor(e);
    prepare(st, e);
    st.held |= buttonBit(btn);
    st.downMask |= buttonBit(btn);
    e.buttons = st.held;
    fixPressure(e);
    e.coalesced = {};

    Scratch chain(*this);
    chainAt(e.windowX, e.windowY,
            [btn](const View &v) { return wantsPress(v, btn); }, chain.v);
    View *target = chain.v.empty() ? nullptr : chain.v.front();
    st.pressed[i] = target;

    // Focus before any handler, as it always was: a left press focuses the
    // target if it's focusable and otherwise clears focus.
    if (btn == MouseButton::Left && focus)
      focus((target && target->focusable) ? target : nullptr);

    const uint64_t gen = generation_;
    View *stopper = nullptr, *deepestDown = nullptr;
    bool aborted = false;
    for (View *v : chain.v) {
      if (v->onPointerDown) {
        if (!deepestDown)
          deepestDown = v;
        setLocal(e, *v);
        v->onPointerDown(e);
        if (gen != generation_) {
          aborted = true;
          break;
        }
        if (e.propagationStopped()) {
          stopper = v;
          break;
        }
      }
    }

    if (!aborted && !st.captured) {
      if (View *cap = stopper ? stopper : deepestDown) {
        st.captured = cap;
        st.captureChain.clear();
        st.captureChain.push_back(cap);
        ancestorsOf(*cap, st.captureChain);
      }
    }
    if (!aborted && poll)
      poll(); // reconcile what the handlers changed; may invalidate()
  }

bool Router::move(PointerEvent e) {
    PointerState &st = stateFor(e); // a pen hovering creates its state
    prepare(st, e);
    e.button = MouseButton::None;
    e.buttons = st.held;
    fixPressure(e);
    if (!root)
      return false;

    // A move always carries at least its own position as a sample.
    PointerSample own{e.windowX, e.windowY, e.pressure, e.tiltX,
                      e.tiltY,   e.twist,   e.timeMs};
    if (e.coalesced.empty())
      e.coalesced = std::span<const PointerSample>(&own, 1);

    const uint64_t gen = generation_;
    bool ran = false;
    {
      Scratch chain(*this);
      if (st.captured)
        chain.v = st.captureChain;
      else
        chainAt(e.windowX, e.windowY,
                [](const View &v) {
                  return (bool)v.onPointerMove && !isDisabled(v);
                },
                chain.v);
      ran |= bubble(chain.v, e, &View::onPointerMove, gen, st.captured != nullptr);
    }
    if (gen != generation_)
      return poll ? poll() : false;

    return ran && poll ? poll() : false;
  }

bool Router::up(PointerEvent e) {
    if (e.button == MouseButton::None)
      return false;
    PointerState *stp = find(e.pointerId);
    if (!stp)
      return false;
    PointerState &st = *stp;
    const MouseButton btn = e.button;
    const int i = idx(btn);
    prepare(st, e);
    st.held &= static_cast<uint8_t>(~buttonBit(btn));
    e.buttons = st.held;
    fixPressure(e);
    e.coalesced = {};
    const bool hadDown = (st.downMask & buttonBit(btn)) != 0;
    st.downMask &= static_cast<uint8_t>(~buttonBit(btn));
    // A finger's pointer ceases to exist when it lifts.
    const uint32_t id = st.id;
    const bool transient = st.type == PointerType::Touch && st.held == 0;
    auto finish = [&](bool r) {
      if (transient)
        erase(id);
      return r;
    };
    if (!hadDown || !root)
      return finish(false); // a release with no matching press we saw

    const uint64_t gen = generation_;

    // 1. pointerup — to the capture target, else to whatever is under it.
    {
      Scratch chain(*this);
      const bool viaCapture = st.captured != nullptr;
      if (viaCapture)
        chain.v = st.captureChain;
      else
        chainAt(e.windowX, e.windowY,
                [](const View &v) {
                  return (bool)v.onPointerUp && !isDisabled(v);
                },
                chain.v);
      bubble(chain.v, e, &View::onPointerUp, gen, viaCapture);
    }
    if (gen != generation_)
      return finish(poll ? poll() : false);
    if (st.held == 0) { // capture lasts until the last button is released
      st.captured = nullptr;
      st.captureChain.clear();
    }

    // 2. click — only if the release landed on the view the press did.
    View *pressedTarget = st.pressed[i];
    st.pressed[i] = nullptr;
    if (pressedTarget) {
      Scratch chain(*this);
      chainAt(e.windowX, e.windowY,
              [btn](const View &v) { return wantsPress(v, btn); }, chain.v);
      if (!chain.v.empty() && chain.v.front() == pressedTarget) {
        e.clickCount = countClick(pressedTarget, e);
        dispatchClick(chain.v, e, gen);
      }
    }
    return finish(poll ? poll() : false);
  }

void Router::cancel(MouseButton b) {
    if (b == MouseButton::None)
      return;
    PointerState &st = mouse();
    const int i = idx(b);
    const uint8_t bit = buttonBit(b);
    st.pressed[i] = nullptr;
    st.held &= static_cast<uint8_t>(~bit);
    st.downMask &= static_cast<uint8_t>(~bit);
    if (st.held == 0)
      cancelCapture(st);
  }

void Router::cancelPointer(uint32_t id) {
    if (id == kMousePointerId) {
      cancelAll();
      return;
    }
    PointerState *stp = find(id);
    if (!stp)
      return;
    PointerState &st = *stp;
    for (int i = 0; i < 3; ++i)
      st.pressed[i] = nullptr;
    st.held = 0;
    st.downMask = 0;
    cancelCapture(st);
    erase(id);
  }

bool Router::wheel(WheelEvent &e) {
    if (!root || (e.dx == 0.0f && e.dy == 0.0f))
      return false;
    if (e.timeMs == 0)
      e.timeMs = nowMs();
    const uint64_t gen = generation_;
    bool ran = false;
    Scratch chain(*this);
    // Wheel handlers don't care whether a view is disabled.
    chainAt(e.windowX, e.windowY, [](const View &v) { return (bool)v.onWheel; },
            chain.v);
    for (View *v : chain.v) {
      e.x = e.windowX - v->computed.x;
      e.y = e.windowY - v->computed.y;
      v->onWheel(e);
      ran = true;
      if (gen != generation_ || e.propagationStopped())
        break;
    }
    if (ran && poll)
      poll();
    return ran;
  }

Cursor Router::cursorAt(float x, float y) {
    if (!root)
      return Cursor::Default;
    PointerState &st = mouse();
    Scratch chain(*this);
    if (st.captured)
      chain.v = st.captureChain;
    else
      chainAt(x, y, [](const View &) { return true; }, chain.v);
    for (const View *v : chain.v) {
      Cursor c = resolveDynamic(v->style.cursor, v->computed.resolvedCursor);
      if (c != Cursor::Inherit)
        return c;
    }
    return Cursor::Default;
  }

bool Router::hover(PointerEvent e, bool *needPoll) {
    if (!root)
      return false;
    PointerState &st = stateFor(e);
    prepare(st, e);
    e.button = MouseButton::None;
    e.buttons = st.held;
    fixPressure(e);
    e.coalesced = {};
    return updateHover(*root, e, ClipRect{}, needPoll);
  }

View * Router::dropTargetAt(float x, float y) {
    if (!root)
      return nullptr;
    Scratch chain(*this);
    chainAt(x, y,
            [](const View &v) { return (bool)v.onDrop && !isDisabled(v); },
            chain.v);
    return chain.v.empty() ? nullptr : chain.v.front();
  }

const Router::PointerState * Router::find(uint32_t id) const {
    for (const auto &p : pointers_)
      if (p->id == id)
        return p.get();
    return nullptr;
  }

Router::PointerState & Router::stateFor(const PointerEvent &e) {
    if (PointerState *s = find(e.pointerId))
      return *s;
    pointers_.push_back(std::make_unique<PointerState>(e.pointerId, e.type));
    return *pointers_.back();
  }

uint64_t Router::nowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
  }

void Router::prepare(PointerState &st, PointerEvent &e) {
    if (e.timeMs == 0)
      e.timeMs = nowMs();
    e.x = e.windowX;
    e.y = e.windowY;
    st.lastX = e.windowX;
    st.lastY = e.windowY;
    st.lastMods = e.mods;
  }

bool Router::hasClickFamily(const View &v, MouseButton b) {
    switch (b) {
    case MouseButton::Left:
      return (bool)v.onClick || (bool)v.onDoubleClick;
    case MouseButton::Middle:
      return (bool)v.onAuxClick;
    case MouseButton::Right:
      return (bool)v.onContextMenu;
    default:
      return false;
    }
  }

bool Router::pathTo(View &v, const View *target, std::vector<View *> &out) {
    for (auto &c : v.children) {
      if (&c == target || pathTo(c, target, out)) {
        out.push_back(&v);
        return true;
      }
    }
    return false;
  }

bool Router::bubble(const std::vector<View *> &chain, PointerEvent e,
              PointerHandler View::*h, uint64_t gen, bool filter) {
    bool ran = false;
    for (View *v : chain) {
      if (!(v->*h) || (filter && isDisabled(*v)))
        continue;
      setLocal(e, *v);
      (v->*h)(e);
      ran = true;
      if (gen != generation_ || e.propagationStopped())
        break;
    }
    return ran;
  }

uint8_t Router::countClick(View *target, const PointerEvent &e) {
    ClickRecord &c = lastClick_[static_cast<int>(e.type)];
    const bool again = c.target == target && c.button == e.button &&
                       e.timeMs >= c.timeMs &&
                       e.timeMs - c.timeMs <= kDoubleClickMs &&
                       std::abs(e.windowX - c.x) <= kDoubleClickSlop &&
                       std::abs(e.windowY - c.y) <= kDoubleClickSlop;
    const uint8_t n = again ? static_cast<uint8_t>(std::min(c.count + 1, 255)) : 1;
    c = {target, e.button, e.windowX, e.windowY, e.timeMs, n};
    return n;
  }

void Router::dispatchClick(const std::vector<View *> &chain, PointerEvent e,
                     uint64_t gen) {
    const MouseButton btn = e.button;
    const PointerEvent pristine = e.fresh();
    for (View *v : chain) {
      setLocal(e, *v);
      bool stop = false;
      switch (btn) {
      case MouseButton::Left:
        if (v->onClick) {
          v->onClick(e);
          stop = v->onClick.endsBubbling();
        }
        break;
      case MouseButton::Middle:
        if (v->onAuxClick)
          v->onAuxClick(e);
        break;
      case MouseButton::Right:
        if (v->onContextMenu)
          v->onContextMenu(e);
        break;
      default:
        break;
      }
      if (gen != generation_ || stop || e.propagationStopped())
        break;
    }
    if (gen == generation_ && btn == MouseButton::Left &&
        pristine.clickCount == 2)
      bubble(chain, pristine, &View::onDoubleClick, gen, false);
  }

void Router::cancelCapture(PointerState &st) {
    if (!st.captured)
      return;
    std::vector<View *> chain = std::move(st.captureChain);
    st.captured = nullptr;
    st.captureChain.clear();
    PointerEvent e;
    e.pointerId = st.id;
    e.type = st.type;
    e.windowX = st.lastX;
    e.windowY = st.lastY;
    e.mods = st.lastMods;
    e.buttons = st.held;
    e.timeMs = nowMs();
    fixPressure(e);
    bubble(chain, e, &View::onPointerCancel, generation_, false);
  }

void Router::fireBoundary(View &v, PointerHandler View::*h,
                           const PointerEvent &proto, bool *needPoll) {
    if (!(v.*h))
      return;
    PointerEvent e = proto;
    e.x = proto.windowX - v.computed.x;
    e.y = proto.windowY - v.computed.y;
    (v.*h)(e);
    if (needPoll)
      *needPoll = true;
  }

bool Router::updateHover(View &v, const PointerEvent &p, ClipRect clip,
                          bool *needPoll) {
    if (resolveDynamic(v.style.visibility, v.computed.resolvedVisibility) ==
        Visibility::Hidden) {
      bool changed = v.computed.isHovered;
      if (changed)
        fireBoundary(v, &View::onPointerLeave, p, needPoll);
      v.computed.isHovered = false; // scrolled-out/None already relied on
                                    // this same "force false" idiom
      return changed;
    }
    bool inside = clip.contains(p.windowX, p.windowY) &&
                  containsPoint(v, p.windowX, p.windowY);
    bool changed = false;
    if (inside != v.computed.isHovered) {
      v.computed.isHovered = inside;
      if (v.style.hoverColor)
        v.computed.dirty = true;
      changed = true;
      fireBoundary(v, inside ? &View::onPointerEnter : &View::onPointerLeave, p,
                   needPoll);
    }
    ClipRect childClip = (v.scrollsX() || v.scrollsY())
                             ? clip.intersect(v.computed.x, v.computed.y,
                                              v.computed.w, v.computed.h)
                             : clip;
    for (auto &c : v.children)
      changed |= updateHover(c, p, childClip, needPoll);
    return changed;
  }

} // namespace liteui_pointer
