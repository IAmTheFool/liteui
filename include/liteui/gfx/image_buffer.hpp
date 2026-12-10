#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <optional>
#include <utility>
#include <vector>

#include "liteui/gfx/pixel_format.hpp"

// Generic pixel storage for any supported PixelFormat, independent of the UI.
// CanvasImage stays the RGBA8 type the canvas API uses; this is the
// higher-precision sibling. Rows are `rowStride` bytes apart (>= one packed
// row; padding is allowed). Bytes are std::byte because the contents are
// uint8 or float depending on `format`; accessors go through memcpy, so no
// alignment is assumed. Values are stored as given: no colour-space
// conversion, no clamping of float data.
struct ImageBuffer {
  uint32_t width = 0, height = 0;
  size_t rowStride = 0; // bytes between row starts
  PixelFormat format = PixelFormat::RGBA8_UNORM;
  std::vector<std::byte> pixels;

  ImageBuffer() = default;
  ImageBuffer(const ImageBuffer &) = default;
  ImageBuffer &operator=(const ImageBuffer &) = default;
  // A moved-from buffer is left empty (and valid), not half-described.
  ImageBuffer(ImageBuffer &&o) noexcept
      : width(o.width), height(o.height), rowStride(o.rowStride),
        format(o.format), pixels(std::move(o.pixels)) {
    o.reset();
  }
  ImageBuffer &operator=(ImageBuffer &&o) noexcept {
    if (this != &o) {
      width = o.width;
      height = o.height;
      rowStride = o.rowStride;
      format = o.format;
      pixels = std::move(o.pixels);
      o.reset();
    }
    return *this;
  }

  // Allocates a zero-filled buffer. rowStride 0 = tightly packed. Returns
  // nullopt for an unsupported format, a stride below one row, a size
  // overflow, or allocation failure. Zero width/height gives an empty image.
  static std::optional<ImageBuffer> create(uint32_t w, uint32_t h,
                                           PixelFormat f, size_t stride = 0) {
    if (!isStorageSupported(f))
      return std::nullopt;
    const auto minRow = minimumRowBytes(w, f);
    const auto total = imageByteSize(w, h, f, stride);
    if (!minRow || !total)
      return std::nullopt;
    ImageBuffer b;
    try {
      b.pixels.assign(*total, std::byte{0});
    } catch (const std::exception &) {
      return std::nullopt; // bad_alloc / length_error
    }
    b.width = w;
    b.height = h;
    b.format = f;
    b.rowStride = stride ? stride : *minRow;
    return b;
  }

  bool empty() const { return width == 0 || height == 0; }
  size_t byteSize() const { return pixels.size(); }

  // True when the fields and the buffer agree: supported format, stride >=
  // one row, pixels.size() == stride * height. An empty buffer is valid.
  bool valid() const {
    if (!isStorageSupported(format))
      return false;
    if (empty())
      return pixels.empty();
    const auto total = imageByteSize(width, height, format, rowStride);
    return rowStride != 0 && total && *total == pixels.size();
  }

  // Start of row y, or nullptr if the buffer is invalid or y is out of range.
  std::byte *row(uint32_t y) {
    return (y < height && valid() && !empty())
               ? pixels.data() + static_cast<size_t>(y) * rowStride
               : nullptr;
  }
  const std::byte *row(uint32_t y) const {
    return (y < height && valid() && !empty())
               ? pixels.data() + static_cast<size_t>(y) * rowStride
               : nullptr;
  }

  // Reads pixel (x, y) as four floats r,g,b,a exactly as stored: UNORM
  // formats are divided by 255 / 65535 (a plain normalisation, NOT an sRGB
  // decode), float formats are widened unchanged. False if out of range or
  // the buffer is invalid.
  bool getPixel(uint32_t x, uint32_t y, float out[4]) const {
    const std::byte *r = (x < width) ? row(y) : nullptr;
    if (!r)
      return false;
    const size_t bpp = bytesPerPixel(format);
    const std::byte *p = r + static_cast<size_t>(x) * bpp;
    switch (format) {
    case PixelFormat::RGBA8_UNORM:
      for (int i = 0; i < 4; ++i)
        out[i] = static_cast<float>(static_cast<uint8_t>(p[i])) / 255.0f;
      break;
    case PixelFormat::RGBA16_UNORM: {
      uint16_t v[4];
      std::memcpy(v, p, sizeof v);
      for (int i = 0; i < 4; ++i)
        out[i] = static_cast<float>(v[i]) / 65535.0f;
      break;
    }
    case PixelFormat::RGBA16_FLOAT: {
      uint16_t v[4];
      std::memcpy(v, p, sizeof v);
      for (int i = 0; i < 4; ++i)
        out[i] = halfToFloat(v[i]);
      break;
    }
    case PixelFormat::RGBA32_FLOAT:
      std::memcpy(out, p, 4 * sizeof(float));
      break;
    }
    return true;
  }

  // Writes pixel (x, y) from four floats. RGBA32F stores the values
  // untouched (HDR values > 1, negatives, NaN and inf are preserved).
  // RGBA16F rounds to half precision (beyond +-65504 becomes +-inf; NaN is
  // kept). The UNORM formats clamp to 0..1, round to nearest, and map NaN
  // to 0. False if out of range or the buffer is invalid.
  bool setPixel(uint32_t x, uint32_t y, const float in[4]) {
    std::byte *r = (x < width) ? row(y) : nullptr;
    if (!r)
      return false;
    std::byte *p = r + static_cast<size_t>(x) * bytesPerPixel(format);
    switch (format) {
    case PixelFormat::RGBA8_UNORM:
      for (int i = 0; i < 4; ++i) {
        float v = in[i];
        v = (v != v) ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v));
        // v is clamped to [0,1] above, so +0.5f then truncation is correct
        // rounding.
        // NOLINTNEXTLINE(bugprone-incorrect-roundings)
        p[i] = static_cast<std::byte>(static_cast<uint8_t>(v * 255.0f + 0.5f));
      }
      break;
    case PixelFormat::RGBA16_UNORM: {
      uint16_t v16[4];
      for (int i = 0; i < 4; ++i) {
        float v = in[i];
        v = (v != v) ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v));
        // v is clamped to [0,1] above, so +0.5f then truncation is correct
        // rounding.
        // NOLINTNEXTLINE(bugprone-incorrect-roundings)
        v16[i] = static_cast<uint16_t>(v * 65535.0f + 0.5f);
      }
      std::memcpy(p, v16, sizeof v16);
      break;
    }
    case PixelFormat::RGBA16_FLOAT: {
      uint16_t v16[4];
      for (int i = 0; i < 4; ++i)
        v16[i] = floatToHalf(in[i]);
      std::memcpy(p, v16, sizeof v16);
      break;
    }
    case PixelFormat::RGBA32_FLOAT:
      std::memcpy(p, in, 4 * sizeof(float));
      break;
    }
    return true;
  }

private:
  void reset() noexcept {
    width = height = 0;
    rowStride = 0;
    pixels.clear();
  }
};