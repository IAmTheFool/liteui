#pragma once

#include <cstdint>

// ---------------------------------------------------------------------------
// liteui_wheel — turns raw scroll input into WheelEvent deltas, with no
// window, platform or renderer dependency (like liteui_pointer, so the unit
// tests can drive it directly, on every platform).
//
// Wayland describes one physical scroll as a group of events closed by
// wl_pointer.frame: per-axis continuous pixels (axis), whole notches
// (axis_discrete, v5-v7) or 1/120ths of a notch (axis_value120, v8), plus
// the device kind (axis_source). The Wayland backend accumulates those into
// two Axis records and calls normalize() once per frame. The result is what
// Win32's WM_MOUSEWHEEL produces: 40px per wheel notch, precise == false for
// whole notches, precise == true for touchpads and fractional-notch wheels.
// ---------------------------------------------------------------------------
namespace liteui_wheel {

// Pixels scrolled per wheel notch. WM_MOUSEWHEEL uses the same 40px step, so
// a mouse wheel scrolls (and zooms, in apps that treat !precise as a notch)
// identically on both platforms.
inline constexpr float kNotchPx = 40.0f;

// What physically produced the scroll.
enum class Source {
  Unknown, // the compositor didn't say (Wayland < v5, or no axis_source sent)
  Wheel,   // notched or hi-res mouse wheel, including tilt wheels
  Finger,  // touchpad / touchscreen / continuous (pixel-accurate) scrolling
};

// Everything received for ONE axis (vertical or horizontal) in ONE frame.
struct Axis {
  double value = 0;     // continuous pixels from wl_pointer.axis (summed)
  int32_t v120 = 0;     // 1/120ths of a notch, wl_pointer.axis_value120 (v8)
  int32_t discrete = 0; // whole notches, wl_pointer.axis_discrete (v5-v7)
  bool hasValue = false, hasV120 = false, hasDiscrete = false;
};

struct Result {
  float dx = 0, dy = 0; // pixels; +dy = content scrolls down, +dx = right
  bool precise = false;
  // A frame can carry no movement at all (e.g. one that only holds
  // axis_stop); such a frame must not produce a WheelEvent.
  bool empty() const { return dx == 0.0f && dy == 0.0f; }
};

// Normalizes one accumulated frame.
//  - Wheel: value120/120 notches (preferred, v8), else discrete notches
//    (v5-v7), else the raw value; each notch is kNotchPx. `precise` is false
//    unless the wheel reported a fractional notch (same rule as Win32).
//  - Finger: the compositor's pixel value, precise = true.
//  - Unknown source: a v120 / discrete count can only come from a wheel, so
//    treat it as one; otherwise pass the raw value through, precise = false.
// Wayland's sign (positive = down/right) already matches WheelEvent's.
Result normalize(Source src, const Axis &vertical,
                        const Axis &horizontal);

} // namespace liteui_wheel
