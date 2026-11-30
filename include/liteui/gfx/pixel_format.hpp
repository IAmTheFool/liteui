#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>

// ---- Pixel formats (storage description only) ---------------------------
// An image's storage format, its colour space and the format a display
// backend wants are three separate properties; this enum covers only the
// first. CanvasImage above is still always RGBA8_UNORM. The helpers are tiny
// constexpr inline functions, so they add nothing to build time.
enum class PixelFormat : uint8_t {
  RGBA8_UNORM,  // 4 x uint8, sRGB-encoded colour, display-referred
  RGBA16_UNORM, // 4 x uint16, sRGB-encoded colour, display-referred
  RGBA16_FLOAT, // 4 x IEEE half, linear light (half the memory of FP32;
                // ~3 decimal digits, max 65504)
  RGBA32_FLOAT  // 4 x IEEE single, linear light (not clamped to 0..1)
};

// Bytes in one pixel; 0 for a value that isn't a valid PixelFormat.
constexpr size_t bytesPerPixel(PixelFormat f) noexcept {
  switch (f) {
  case PixelFormat::RGBA8_UNORM:
    return 4;
  case PixelFormat::RGBA16_UNORM:
  case PixelFormat::RGBA16_FLOAT:
    return 8;
  case PixelFormat::RGBA32_FLOAT:
    return 16;
  }
  return 0;
}

// Smallest legal row size in bytes (width * bytesPerPixel), or nullopt if
// the format is invalid or the product overflows size_t. A row may be
// longer than this (padded stride) but never shorter.
constexpr std::optional<size_t> minimumRowBytes(uint32_t width,
                                                PixelFormat f) noexcept {
  const size_t bpp = bytesPerPixel(f);
  if (bpp == 0 || width > std::numeric_limits<size_t>::max() / bpp)
    return std::nullopt;
  return static_cast<size_t>(width) * bpp;
}

// Total buffer size for `height` rows. rowStride == 0 means tightly packed;
// otherwise it must be >= minimumRowBytes. Returns nullopt for an invalid
// format, a too-small stride, or any overflow. Zero width or height is
// valid and gives 0 bytes (an empty image).
constexpr std::optional<size_t> imageByteSize(uint32_t width, uint32_t height,
                                              PixelFormat f,
                                              size_t rowStride = 0) noexcept {
  const auto minRow = minimumRowBytes(width, f);
  if (!minRow)
    return std::nullopt;
  const size_t stride = rowStride ? rowStride : *minRow;
  if (stride < *minRow)
    return std::nullopt;
  if (height != 0 && stride > std::numeric_limits<size_t>::max() / height)
    return std::nullopt;
  return stride * static_cast<size_t>(height);
}

// IEEE 754 binary16 <-> float. floatToHalf rounds to nearest-even, turns
// values beyond 65504 into +-infinity, flushes nothing (subnormals are kept)
// and keeps NaN as NaN. halfToFloat is exact.
inline float halfToFloat(uint16_t h) noexcept {
  const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
  uint32_t e = (h >> 10) & 0x1Fu;
  uint32_t m = h & 0x3FFu;
  uint32_t bits;
  if (e == 0) {
    if (m == 0)
      bits = sign;
    else // subnormal: normalise
    {
      int shift = 0;
      while (!(m & 0x400u)) {
        m <<= 1;
        ++shift;
      }
      m &= 0x3FFu;
      bits = sign | (static_cast<uint32_t>(113 - shift) << 23) | (m << 13);
    }
  } else if (e == 31)
    bits = sign | 0x7F800000u | (m << 13);
  else
    bits = sign | ((e + 112u) << 23) | (m << 13);
  float f;
  std::memcpy(&f, &bits, sizeof f);
  return f;
}

inline uint16_t floatToHalf(float f) noexcept {
  uint32_t x;
  std::memcpy(&x, &f, sizeof x);
  const uint32_t sign = (x >> 16) & 0x8000u;
  const uint32_t e = (x >> 23) & 0xFFu;
  uint32_t m = x & 0x7FFFFFu;
  if (e == 0xFFu) // inf / NaN
    return static_cast<uint16_t>(sign | 0x7C00u |
                                 (m ? (0x200u | (m >> 13)) : 0u));
  const int exp = static_cast<int>(e) - 127 + 15;
  if (exp >= 31) // overflow
    return static_cast<uint16_t>(sign | 0x7C00u);
  if (exp <= 0) // subnormal half, or zero
  {
    if (exp < -10)
      return static_cast<uint16_t>(sign);
    m |= 0x800000u;
    const int shift = 14 - exp;
    uint32_t half = m >> shift;
    const uint32_t rem = m & ((1u << shift) - 1u);
    const uint32_t mid = 1u << (shift - 1);
    if (rem > mid || (rem == mid && (half & 1u)))
      ++half;
    return static_cast<uint16_t>(sign | half);
  }
  uint32_t half = (static_cast<uint32_t>(exp) << 10) | (m >> 13);
  const uint32_t rem = m & 0x1FFFu;
  if (rem > 0x1000u || (rem == 0x1000u && (half & 1u)))
    ++half; // a carry into the exponent is correct (and may reach infinity)
  return static_cast<uint16_t>(sign | half);
}

// Formats ImageBuffer can allocate and read/write: all of PixelFormat.
constexpr bool isStorageSupported(PixelFormat f) noexcept {
  return bytesPerPixel(f) != 0;
}
