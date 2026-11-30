#pragma once

#include <cstdint>

// Plain RGBA color, one byte per channel (alpha defaults to 255).
struct Color {
  uint8_t r = 0, g = 0, b = 0, a = 255;
  bool operator==(const Color &) const = default;
};
