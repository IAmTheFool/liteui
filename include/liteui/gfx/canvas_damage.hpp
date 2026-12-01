#pragma once

#include <algorithm>
#include <cmath>
#include <functional>
#include <mutex>
#include <utility>

// ---- Canvas damage (partial redraw) ---------------------------------------
// An axis-aligned rectangle in a canvas's LOGICAL units: the same space
// onPaint draws in, origin at the top-left of the canvas content box.
struct DirtyRect {
  float x = 0, y = 0, w = 0, h = 0;
  bool empty() const { return !(w > 0.0f) || !(h > 0.0f); }
  float right() const { return x + w; }
  float bottom() const { return y + h; }
  // A rectangle larger than any canvas: invalidating it repaints the whole
  // canvas (it is clamped to the surface, and a box that covers the surface
  // is drawn as a full repaint).
  static constexpr DirtyRect everything() { return {0.0f, 0.0f, 1e9f, 1e9f}; }
  // Smallest rectangle containing both; an empty operand is ignored.
  DirtyRect united(const DirtyRect &o) const {
    if (empty())
      return o;
    if (o.empty())
      return *this;
    const float x0 = std::min(x, o.x), y0 = std::min(y, o.y);
    const float x1 = std::max(right(), o.right());
    const float y1 = std::max(bottom(), o.bottom());
    return {x0, y0, x1 - x0, y1 - y0};
  }
};

// The damage an app reports for a Canvas (Canvas::damage). THREAD
// SAFE: invalidate() may be called from any thread, e.g. a
// worker that has just finished a tile. The UI thread drains the accumulated
// damage on its next poll and repaints only that region.
//
//   auto damage = std::make_shared<CanvasDamage>();
//   damage->setNotify([&ui] { ui.wake(); });   // optional; see below
//   Canvas c; c.damage = damage;
//   ...
//   // worker thread, tile at (x, y, w, h) in canvas logical units finished:
//   damage->invalidate(x, y, w, h);            // also wakes the UI loop
//
// setNotify's callback runs on the invalidating thread, after the lock is
// released; LiteUI::wake() is the intended callback (it is the one call that
// is safe off the UI thread). Without a notify callback the damage is picked
// up at the next poll/repaint for any reason, so the app must wake the loop
// itself. Damage from several calls between two polls is merged into ONE
// bounding rectangle, so scattered tiles repaint the box around them.
class CanvasDamage {
public:
  // Marks (x, y, w, h) stale. A rectangle with no area is ignored; one with a
  // non-finite coordinate is treated as covering the whole canvas (a missed
  // repaint is worse than an extra one). Negative sizes are normalised. To
  // repaint everything, invalidate(DirtyRect::everything()).
  void invalidate(float x, float y, float w, float h) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) ||
        !std::isfinite(h)) {
      invalidate(DirtyRect::everything());
      return;
    }
    if (w < 0) {
      x += w;
      w = -w;
    }
    if (h < 0) {
      y += h;
      h = -h;
    }
    const DirtyRect r{x, y, w, h};
    if (r.empty())
      return;
    std::function<void()> n;
    {
      std::lock_guard<std::mutex> lk(m_);
      rect_ = rect_.united(r);
      any_ = true;
      n = notify_;
    }
    if (n)
      n();
  }
  void invalidate(const DirtyRect &r) { invalidate(r.x, r.y, r.w, r.h); }
  // Called after every invalidation, on the invalidating thread. Set it before
  // starting the threads that invalidate (it is locked, but a callback that
  // captures a LiteUI must not outlive it: join the workers first).
  void setNotify(std::function<void()> fn) {
    std::lock_guard<std::mutex> lk(m_);
    notify_ = std::move(fn);
  }

  struct Pending {
    bool any = false; // something was reported since the last take()
    DirtyRect rect;   // bounding box of the reported rectangles
  };
  // Library-internal: returns and clears the accumulated damage.
  Pending take() {
    std::lock_guard<std::mutex> lk(m_);
    Pending p{any_, rect_};
    any_ = false;
    rect_ = DirtyRect{};
    return p;
  }

private:
  std::mutex m_;
  bool any_ = false;
  DirtyRect rect_;
  std::function<void()> notify_;
};

// Pure helpers behind retained-canvas partial redraw: no GPU, no platform
// headers, so the rounding rules can be unit-tested on their own.
namespace liteui_canvas_damage {
// Half-open pixel rectangle [x0,x1) x [y0,y1) in DEVICE pixels of the canvas
// backing store (y grows downward, row 0 = top of the canvas).
struct DeviceRect {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  int width() const { return x1 - x0; }
  int height() const { return y1 - y0; }
  bool empty() const { return x1 <= x0 || y1 <= y0; }
  bool operator==(const DeviceRect &) const = default;
};

// Rounds a logical rectangle OUTWARD to whole device pixels (so a fractionally
// covered pixel is repainted, never left stale) and clamps it to the
// pw x ph backing store. A tiny epsilon absorbs float noise so an exact pixel
// boundary doesn't grow by a whole pixel.
inline DeviceRect toDevice(const DirtyRect &r, float scale, int pw,
                           int ph) noexcept {
  constexpr float kEps = 1e-3f;
  DeviceRect d;
  if (r.empty() || !(scale > 0.0f) || pw <= 0 || ph <= 0)
    return d;
  auto clampI = [](double v, int lo, int hi) {
    return static_cast<int>(std::min<double>(std::max<double>(v, lo), hi));
  };
  d.x0 = clampI(std::floor(static_cast<double>(r.x) * scale + kEps), 0, pw);
  d.y0 = clampI(std::floor(static_cast<double>(r.y) * scale + kEps), 0, ph);
  d.x1 =
      clampI(std::ceil(static_cast<double>(r.right()) * scale - kEps), 0, pw);
  d.y1 =
      clampI(std::ceil(static_cast<double>(r.bottom()) * scale - kEps), 0, ph);
  return d;
}

// What one canvas redraw has to do.
struct Plan {
  bool nothing = false; // damage lies entirely off-canvas: skip onPaint
  bool full = true;     // repaint the whole surface (clear everything)
  DeviceRect dev;       // region to clear + repaint when !full
  DirtyRect logical;    // `dev` back in logical units (what ctx.damage() says)
};

// Decides between a full and a partial redraw. A full request (first build,
// resize, device or context loss) or damage that covers the whole surface
// gives a full redraw; anything else repaints just the damaged box.
inline Plan plan(bool fullRequested, const DirtyRect &pending, float scale,
                 int pw, int ph) noexcept {
  Plan p;
  if (fullRequested || pending.empty())
    return p; // full
  p.dev = toDevice(pending, scale, pw, ph);
  if (p.dev.empty()) {
    p.nothing = true;
    p.full = false;
    return p;
  }
  if (p.dev.x0 == 0 && p.dev.y0 == 0 && p.dev.x1 == pw && p.dev.y1 == ph)
    return p; // covers everything
  p.full = false;
  p.logical = {p.dev.x0 / scale, p.dev.y0 / scale, p.dev.width() / scale,
               p.dev.height() / scale};
  return p;
}
} // namespace liteui_canvas_damage
