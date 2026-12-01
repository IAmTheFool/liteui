// src/core/wheel.cpp
//
// Scroll-wheel normalization.

#include "core/wheel.hpp"

namespace liteui_wheel {

Result normalize(Source src, const Axis &vertical,
                        const Axis &horizontal) {
  Result r;
  r.precise = src == Source::Finger;
  const Axis *axes[2] = {&vertical, &horizontal};
  float d[2] = {0.0f, 0.0f};
  for (int i = 0; i < 2; ++i) {
    const Axis &a = *axes[i];
    const bool wheelLike =
        src == Source::Wheel ||
        (src == Source::Unknown && (a.hasV120 || a.hasDiscrete));
    if (wheelLike && a.hasV120) {
      d[i] = static_cast<float>(a.v120) / 120.0f * kNotchPx;
      if (a.v120 % 120 != 0)
        r.precise = true; // fractional notch
    } else if (wheelLike && a.hasDiscrete) {
      d[i] = static_cast<float>(a.discrete) * kNotchPx;
    } else if (a.hasValue) {
      d[i] = static_cast<float>(a.value);
    }
  }
  r.dy = d[0];
  r.dx = d[1];
  return r;
}

} // namespace liteui_wheel
