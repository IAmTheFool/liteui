// src/clipboard/clipboard_common.cpp

// Clipboard: text helpers, DIB <-> CanvasImage conversion and the image
// clipboard with its in-process fallback (platform-independent).

#include "clipboard/clipboard_internal.hpp"
#if defined(_WIN32)
#include "platform/win32_common.hpp"
#else
#include "platform/linux_common.hpp"
#endif
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_codec.hpp"
#include "liteui/gfx/pixel_format.hpp"

namespace liteui_clipboard {
namespace {
// Same-process fallback: only used when NO working OS clipboard mechanism
// exists (headless container, no wl-copy/xclip/xsel, Windows clipboard
// permanently locked). It is never consulted when the OS clipboard works,
// so it can't paste stale text over something the user copied elsewhere.
inline std::string &internalFallback() {
  static std::string s;
  return s;
}

// Same idea for images: the in-process copy made by setImageWithFallback,
// consulted only when the OS clipboard cannot be asked (see getImageWithFallback).
inline std::optional<CanvasImage> &internalImageFallback() {
  static std::optional<CanvasImage> s;
  return s;
}

} // namespace

std::string toLF(const std::string &in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] == '\r') {
      if (i + 1 < in.size() && in[i + 1] == '\n')
        continue;  // CRLF: drop the CR, the LF is kept on the next iteration
      out += '\n'; // lone CR (classic Mac line ending)
      continue;
    }
    out += in[i];
  }
  return out;
}

std::string toCRLF(const std::string &in) {
  std::string out;
  out.reserve(in.size() + in.size() / 16 + 1);
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] == '\n' && (i == 0 || in[i - 1] != '\r'))
      out += '\r';
    out += in[i];
  }
  return out;
}
} // namespace liteui_clipboard

namespace liteui_clipboard {
namespace detail {
bool &persistOnExit() {
  static bool v = true;
  return v;
}

bool hasPngSignature(const std::vector<uint8_t> &b) {
  static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  return b.size() >= sizeof(sig) && std::memcmp(b.data(), sig, sizeof(sig)) == 0;
}

bool validCanvasImage(const CanvasImage &img) {
  if (img.width <= 0 || img.height <= 0)
    return false;
  const size_t w = static_cast<size_t>(img.width);
  const size_t h = static_cast<size_t>(img.height);
  if (w > std::numeric_limits<size_t>::max() / 4 / h)
    return false;
  return img.pixels.size() == w * h * 4;
}

bool encodeClipboardPng(const CanvasImage &img,
                               std::vector<uint8_t> &png) {
  png.clear();
  if (!validCanvasImage(img))
    return false;
  auto buf = ImageBuffer::create(static_cast<uint32_t>(img.width),
                                 static_cast<uint32_t>(img.height),
                                 PixelFormat::RGBA8_UNORM);
  if (!buf || buf->pixels.size() != img.pixels.size())
    return false;
  std::memcpy(buf->pixels.data(), img.pixels.data(), img.pixels.size());
  liteui_image::PngEncodeOptions opt;
  opt.compression = 1; // runs on the UI thread: favour speed over size
  if (!liteui_image::encodePngMemory(png, *buf, nullptr, opt) || png.empty() ||
      png.size() > kMaxImageBytes) {
    png.clear();
    return false;
  }
  return true;
}

uint16_t dibGet16(const uint8_t *p) {
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t dibGet32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

void dibPut16(uint8_t *p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}

void dibPut32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; ++i)
    p[i] = static_cast<uint8_t>(v >> (8 * i));
}

bool buildDibV5(const CanvasImage &img, std::vector<uint8_t> &out) {
  out.clear();
  if (!validCanvasImage(img))
    return false;
  constexpr size_t kHdr = 124;
  const size_t w = static_cast<size_t>(img.width);
  const size_t h = static_cast<size_t>(img.height);
  const size_t pixBytes = w * h * 4; // validCanvasImage ruled out overflow
  if (pixBytes > kMaxImageBytes - kHdr)
    return false;
  out.assign(kHdr + pixBytes, 0);
  uint8_t *hd = out.data();
  dibPut32(hd + 0, static_cast<uint32_t>(kHdr)); // bV5Size
  dibPut32(hd + 4, static_cast<uint32_t>(w));    // bV5Width
  dibPut32(hd + 8, static_cast<uint32_t>(h));    // bV5Height (> 0: bottom-up)
  dibPut16(hd + 12, 1);                          // bV5Planes
  dibPut16(hd + 14, 32);                         // bV5BitCount
  dibPut32(hd + 16, 3);                          // bV5Compression = BI_BITFIELDS
  dibPut32(hd + 20, static_cast<uint32_t>(pixBytes)); // bV5SizeImage
  dibPut32(hd + 40, 0x00FF0000u);                // bV5RedMask
  dibPut32(hd + 44, 0x0000FF00u);                // bV5GreenMask
  dibPut32(hd + 48, 0x000000FFu);                // bV5BlueMask
  dibPut32(hd + 52, 0xFF000000u);                // bV5AlphaMask
  dibPut32(hd + 56, 0x73524742u);                // bV5CSType = LCS_sRGB ('sRGB')
  dibPut32(hd + 108, 4);                         // bV5Intent = LCS_GM_IMAGES
  uint8_t *dst = out.data() + kHdr;
  for (size_t y = 0; y < h; ++y) {
    const uint8_t *src = img.pixels.data() + (h - 1 - y) * w * 4; // flip
    for (size_t x = 0; x < w; ++x, src += 4, dst += 4) {
      dst[0] = src[2]; // B
      dst[1] = src[1]; // G
      dst[2] = src[0]; // R
      dst[3] = src[3]; // A
    }
  }
  return true;
}

bool parseDib(const uint8_t *d, size_t size, CanvasImage &out) {
  out = CanvasImage();
  if (!d || size < 40)
    return false;
  const uint32_t hdr = dibGet32(d);
  if (hdr < 40 || hdr > size)
    return false;
  const int32_t wRaw = static_cast<int32_t>(dibGet32(d + 4));
  const int32_t hRaw = static_cast<int32_t>(dibGet32(d + 8));
  const uint16_t planes = dibGet16(d + 12), bpp = dibGet16(d + 14);
  const uint32_t comp = dibGet32(d + 16), clrUsed = dibGet32(d + 32);
  constexpr uint32_t BI_RGB_ = 0, BI_BITFIELDS_ = 3, BI_ALPHABITFIELDS_ = 6;
  if (wRaw <= 0 || hRaw == 0 || planes != 1)
    return false;
  if (bpp != 24 && bpp != 32)
    return false;
  const bool bitfields =
      bpp == 32 && (comp == BI_BITFIELDS_ || comp == BI_ALPHABITFIELDS_);
  if (comp != BI_RGB_ && !bitfields)
    return false;
  const bool topDown = hRaw < 0;
  const uint64_t w = static_cast<uint64_t>(wRaw);
  const uint64_t h = topDown ? static_cast<uint64_t>(-static_cast<int64_t>(hRaw))
                             : static_cast<uint64_t>(hRaw);
  if (w > static_cast<uint64_t>(std::numeric_limits<int>::max()) ||
      h > static_cast<uint64_t>(std::numeric_limits<int>::max()) ||
      w * h * 4 > kMaxImageBytes)
    return false;

  uint32_t mR = 0x00FF0000u, mG = 0x0000FF00u, mB = 0x000000FFu, mA = 0;
  uint64_t off = hdr;
  if (bitfields) {
    if (hdr >= 52) { // masks are inside the header (V2+/V4/V5)
      mR = dibGet32(d + 40);
      mG = dibGet32(d + 44);
      mB = dibGet32(d + 48);
      if (hdr >= 56)
        mA = dibGet32(d + 52);
    } else { // plain BITMAPINFOHEADER: 3 (or 4) masks follow it
      const size_t n = comp == BI_ALPHABITFIELDS_ ? 4 : 3;
      if (off + n * 4 > size)
        return false;
      mR = dibGet32(d + off);
      mG = dibGet32(d + off + 4);
      mB = dibGet32(d + off + 8);
      if (n == 4)
        mA = dibGet32(d + off + 12);
      off += n * 4;
    }
    if (!mR || !mG || !mB)
      return false;
  } else if (bpp == 32 && hdr >= 56) {
    mA = dibGet32(d + 52); // V4/V5 BI_RGB that still carries an alpha mask
  }
  if (clrUsed > 256)
    return false;
  off += static_cast<uint64_t>(clrUsed) * 4; // optional colour table

  const uint64_t stride = ((w * bpp + 31) / 32) * 4;
  if (off + stride * h > size)
    return false;

  struct Chan {
    unsigned shift = 0, max = 0;
    static Chan of(uint32_t m) {
      Chan c;
      if (!m)
        return c;
      unsigned lo = 0, hi = 31;
      while (!((m >> lo) & 1u))
        ++lo;
      while (!((m >> hi) & 1u))
        --hi;
      c.shift = lo;
      c.max = (hi - lo >= 31) ? 0xFFFFFFFFu : ((1u << (hi - lo + 1)) - 1u);
      return c;
    }
    uint8_t get(uint32_t v, uint32_t m) const {
      const uint64_t x = (v & m) >> shift;
      return max == 255 ? static_cast<uint8_t>(x)
                        : static_cast<uint8_t>((x * 255 + max / 2) / max);
    }
  };
  const Chan cR = Chan::of(mR), cG = Chan::of(mG), cB = Chan::of(mB),
             cA = Chan::of(mA);

  CanvasImage img(static_cast<int>(w), static_cast<int>(h));
  bool anyAlpha = false;
  for (uint64_t y = 0; y < h; ++y) {
    const uint8_t *src = d + off + (topDown ? y : h - 1 - y) * stride;
    uint8_t *dst = img.pixels.data() + y * w * 4;
    for (uint64_t x = 0; x < w; ++x, dst += 4) {
      if (bpp == 24) {
        const uint8_t *px = src + x * 3;
        dst[0] = px[2];
        dst[1] = px[1];
        dst[2] = px[0];
        dst[3] = 255;
      } else {
        const uint32_t v = dibGet32(src + x * 4);
        dst[0] = cR.get(v, mR);
        dst[1] = cG.get(v, mG);
        dst[2] = cB.get(v, mB);
        if (mA) {
          dst[3] = cA.get(v, mA);
          anyAlpha = anyAlpha || dst[3] != 0;
        } else {
          dst[3] = 255;
        }
      }
    }
  }
  if (mA && !anyAlpha) // alpha channel never filled: treat as opaque
    for (size_t i = 3; i < img.pixels.size(); i += 4)
      img.pixels[i] = 255;
  out = std::move(img);
  return true;
}
} // namespace detail
} // namespace liteui_clipboard

namespace liteui_clipboard {
bool imageSupported() { return detail::osImageSupported(); }

bool hasImage() { return detail::osHasImage() == detail::ClipStatus::Ok; }

bool setImage(const CanvasImage &image) {
  return detail::osWriteImage(image) == detail::ClipStatus::Ok;
}

std::optional<CanvasImage> getImage() {
  CanvasImage img;
  if (detail::osReadImage(img) != detail::ClipStatus::Ok)
    return std::nullopt;
  return img;
}

void setPersistOnExit(bool enable) { detail::persistOnExit() = enable; }

void setTextWithFallback(const std::string &s) {
  internalFallback() = s;
  internalImageFallback().reset(); // most recent copy wins: text replaces an image
  setText(s);
}

std::string getTextWithFallback() {
  if (std::optional<std::string> os = getText())
    return toLF(*os);
  return internalFallback();
}

bool setImageWithFallback(const CanvasImage &image) {
  if (!detail::validCanvasImage(image))
    return false;
  internalImageFallback() = image;
  internalFallback().clear(); // most recent copy wins: an image replaces text
  return setImage(image);
}

bool hasImageWithFallback() {
  switch (detail::osHasImage()) {
  case detail::ClipStatus::Ok:
    return true;
  case detail::ClipStatus::Unsupported:
  case detail::ClipStatus::Unreachable:
    return internalImageFallback().has_value(); // the OS could not be asked
  default:
    return false; // the OS answered: no image
  }
}

std::optional<CanvasImage> getImageWithFallback() {
  CanvasImage img;
  switch (detail::osReadImage(img)) {
  case detail::ClipStatus::Ok:
    return img;
  case detail::ClipStatus::Unsupported:
  case detail::ClipStatus::Unreachable:
    return internalImageFallback(); // the OS could not be asked
  default:
    return std::nullopt; // the OS answered: no (readable) image
  }
}

void clearImageFallback() { internalImageFallback().reset(); }
} // namespace liteui_clipboard
