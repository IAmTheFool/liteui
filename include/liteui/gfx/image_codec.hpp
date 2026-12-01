#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_display.hpp"
#include "liteui/gfx/pixel_format.hpp"

namespace liteui_image {
// 8-bit RGBA convenience wrappers over decodeFileInto / decodeMemoryInto
// (declared further down, with the rules they share): same content-based
// format detection and PNG validation, decoded straight into the CanvasImage
// (no intermediate copy), with a 16-bit PNG narrowed to the nearest byte while
// it is read (DecodeOptions::to8bit). New code that cares about precision, or
// wants the image's own format, should call decodeFileBuffer directly.
std::optional<CanvasImage> decodeMemory(const uint8_t *data, size_t size,
                                        std::string *errorOut = nullptr);
std::optional<CanvasImage> decodeFile(const std::string &path,
                                      std::string *errorOut = nullptr);

// ---- Pixel conversion between ImageBuffer formats ----------------------
// Colour conventions: the UNORM formats (RGBA8, RGBA16) hold sRGB-encoded,
// display-referred colour; the float formats (RGBA16F, RGBA32F) hold
// LINEAR-light colour (the working formats, not clamped to 0..1). Alpha is
// straight (not premultiplied) everywhere and is never colour-transformed:
// it is only scaled or quantised.
//
// IEC 61966-2-1 sRGB transfer functions. Not clamped; negative inputs are
// mirrored about 0 (f(-x) = -f(x)); NaN in gives NaN out.
float srgbToLinear(float encoded);
float linearToSrgb(float linear);

// Converts `src` into the format named by dst.format, replacing dst's
// contents with a tightly packed image of src's size. Returns false and
// leaves dst untouched if src is invalid, either format is unsupported, or
// allocation fails.
//   same format        : plain copy (padding dropped)
//   UNORM <-> UNORM    : the encoded values are rescaled (8->16 is x257,
//                        16->8 rounds); no transfer function is involved
//   anything else      : through linear float. UNORM sources are sRGB-
//                        decoded; UNORM destinations get NaN -> 0, a clamp
//                        to 0..1 (+-inf clamp), sRGB encoding and rounding.
//                        Float destinations keep the values (RGBA16F rounds
//                        to half precision and overflows to inf past 65504).
// Converting an image into itself is a no-op (it already has that format).
bool convertImage(const ImageBuffer &source, ImageBuffer &destination);

// Display-ready RGBA8 copy of `source` as a CanvasImage: RGBA8 buffers are
// copied as-is (padding dropped); RGBA32F buffers are treated as linear
// light and sRGB-encoded with clamping (no tone mapping). nullopt if the
// buffer is invalid/unsupported or too large for CanvasImage's int sizes.
std::optional<CanvasImage> toCanvasImage(const ImageBuffer &source);
std::optional<CanvasImage> toCanvasImage(const ImageBuffer &source,
                                         const DisplaySettings &settings);

// Display adapter: an RGBA8 image ready for the existing paint path.
//  - RGBA32_FLOAT (linear light): rgb *= 2^exposureEv, then the clamp mode
//    (NaN -> 0, negatives -> 0, +inf is a very bright value), sRGB-encode,
//    round to 8 bits. Alpha is only clamped/quantised, never exposed.
//  - RGBA8_UNORM: already display-referred, copied unchanged (padding
//    dropped) whatever the settings; convert to RGBA32_FLOAT first with
//    convertImage if you want to apply exposure to an 8-bit image.
// nullopt if `source` is invalid or its format unsupported.
std::optional<ImageBuffer>
makeDisplayImage(const ImageBuffer &source,
                 const DisplaySettings &settings = {});
// Rows are processed in small chunks (no full-size float copy), so an
// RGBA16_FLOAT photo is displayed without ever doubling its memory.
// RGBA16_UNORM is display-referred like RGBA8 and is just rescaled to 8 bits.

// A rectangle of pixels in an image.
struct ImageRect {
  uint32_t x = 0, y = 0, width = 0, height = 0;
};

// Same as makeDisplayImage but only for `region` of the source, producing
// an RGBA8 image of the region's size. This is the building block for
// tiled / viewport-only rendering of large photos: the result is bit-for-
// bit what the matching crop of the full display image would be. nullopt
// if the region does not lie inside the source.
std::optional<ImageBuffer> makeDisplayImage(const ImageBuffer &source,
                                            const DisplaySettings &settings,
                                            const ImageRect &region);

// Reduced-resolution copy for fast previews (e.g. while a slider moves):
// each output pixel is the box average of up to factor x factor source
// pixels, computed in linear light and weighted by alpha so transparent
// pixels don't darken edges (a block of fully transparent pixels gets rgb
// 0). Output is ceil(w/factor) x ceil(h/factor) in the SAME format as the
// source. factor 1 copies; factor 0 or an invalid source gives nullopt.
std::optional<ImageBuffer> downscaleImage(const ImageBuffer &source,
                                          uint32_t factor);

// ---- Image files <-> ImageBuffer, 8- and 16-bit ---------------------------
// decodeFile / decodeMemory above always give an 8-bit CanvasImage (a 16-bit
// PNG is narrowed to 8 bits); they are wrappers over the functions below,
// which keep the file's own precision and speak ImageBuffer:
//
//   JPEG, and PNG of 8 bits per channel or fewer  ->  RGBA8_UNORM
//   PNG of 16 bits per channel                    ->  RGBA16_UNORM
//
// Both are sRGB-encoded, display-referred, straight (non-premultiplied)
// alpha, tightly packed, exactly as the PixelFormat comments describe.
// Values arrive as stored in the file: gray becomes RGB, a missing alpha
// becomes opaque, a PNG tRNS chunk becomes alpha, palettes and 1/2/4-bit
// samples are expanded. No gamma / ICC / EXIF-orientation handling is
// applied. The RGB of a pixel whose alpha is 0 is not specified: libpng keeps
// the colour the file stored there, WIC returns black for a gray PNG (8 bits
// or fewer) with a tRNS colour key. To work in the float formats, convert
// afterwards with convertImage (a 16-bit PNG then survives losslessly as
// RGBA32_FLOAT).
//
// The format is recognised from the file's content, never its extension.
// Every function returns nullopt / false and fills *errorOut on failure.

enum class ImageFileFormat : uint8_t { Unknown, Png, Jpeg };

// What a file says about itself, read from its header only (no pixel data
// is decoded, so this is cheap even for a huge picture).
struct ImageInfo {
  ImageFileFormat format = ImageFileFormat::Unknown;
  uint32_t width = 0, height = 0;
  int bitDepth =
      8; // bits per channel in the file: PNG 1/2/4/8/16, JPEG 8 (rarely 12)
  bool hasAlpha = false;  // an alpha channel, or a PNG tRNS chunk
  bool truncated = false; // PNG only: the file ends before its IEND chunk
                          // (decoding such a file is refused on every platform)

  // The format decodeFileBuffer / decodeMemoryBuffer return for this file.
  PixelFormat bufferFormat() const {
    return bitDepth == 16 ? PixelFormat::RGBA16_UNORM
                          : PixelFormat::RGBA8_UNORM;
  }
};

// Reads the header of a PNG or JPEG: size, bit depth, alpha, and (PNG) whether
// the file is complete. nullopt if it is neither format or the header is
// damaged.
std::optional<ImageInfo> probeFile(const std::string &path,
                                   std::string *errorOut = nullptr);
std::optional<ImageInfo> probeMemory(const uint8_t *data, size_t size,
                                     std::string *errorOut = nullptr);

// Decodes a PNG or JPEG into an ImageBuffer in the file's own depth (see
// above): bufferFormat() of probeFile(path).
//
// A PNG is checked before it is decoded, identically on every platform: a file
// that is cut off before its IEND chunk ("PNG is truncated"), has a chunk whose
// CRC does not match ("PNG is corrupt (chunk CRC mismatch)", for any chunk,
// ancillary ones included) or has no IDAT chunk ("PNG has no image data") is
// refused. libpng would catch most of this itself, but WIC decodes such files
// "successfully" with blank rows, so the check is done up front for both.
// The CRC pass reads the whole file once (a few hundred MB/s).
//
// Unusual JPEGs depend on the platform codec: libjpeg (Linux) refuses
// CMYK/YCCK and 12-bit files, WIC (Windows) may decode them.
//
// DecodeOptions::to8bit asks for at most 8 bits per channel: a 16-bit PNG then
// comes back as RGBA8_UNORM, each sample narrowed to the nearest byte,
// (v + 128) / 257 (the rule convertImage uses). Everything else is unaffected.
// On Linux libpng narrows while it reads, so the 16-bit picture is never held
// in memory; on Windows the picture is decoded at 16 bits and narrowed right
// after. Use it when the 16 bits would be thrown away anyway (thumbnails, an
// 8-bit canvas).
struct DecodeOptions {
  bool to8bit = false;
};
std::optional<ImageBuffer> decodeFileBuffer(const std::string &path,
                                            std::string *errorOut = nullptr,
                                            const DecodeOptions &options = {});
std::optional<ImageBuffer>
decodeMemoryBuffer(const uint8_t *data, size_t size,
                   std::string *errorOut = nullptr,
                   const DecodeOptions &options = {});

// Decodes into memory the CALLER owns, so a picture is never held twice (a
// decodeFileBuffer result copied into a CanvasImage or another container
// briefly needs double the memory). `alloc(width, height, format)` is called
// exactly once, after the file has been probed and (for a PNG) validated, and
// before any pixel is written; it must return a pointer to
// width * height * bytesPerPixel(format) writable bytes, tightly packed (no row
// padding), in the machine's byte order for 16-bit samples, or nullptr (out of
// memory, unwanted format): the decode then fails with "out of memory". The
// memory has to stay valid until the call returns; it is not touched after
// that. `format` is RGBA8_UNORM, or RGBA16_UNORM for a 16-bit PNG when
// options.to8bit is false. If the decode fails after alloc was called, the
// memory is left half written. alloc is not called for a file that is refused
// up front (truncated, bad CRC, unknown format).
using ImageAllocFn = std::function<std::byte *(uint32_t width, uint32_t height,
                                               PixelFormat format)>;
bool decodeFileInto(const std::string &path, const ImageAllocFn &alloc,
                    std::string *errorOut = nullptr,
                    const DecodeOptions &options = {});
bool decodeMemoryInto(const uint8_t *data, size_t size,
                      const ImageAllocFn &alloc,
                      std::string *errorOut = nullptr,
                      const DecodeOptions &options = {});

// CRC-32 as PNG and zlib use it (polynomial 0xEDB88320), e.g. for a chunk you
// build yourself. `crc` is the value so far, 0 to start, like zlib's crc32():
// the CRC of a buffer given in pieces is
// crc32(b, nb, crc32(a, na)) == crc32 of a followed by b. The check value is
// crc32("123456789") == 0xCBF43926. Defined here, inline, so it needs no
// compiled code and no platform library.
inline uint32_t crc32(const uint8_t *p, size_t n, uint32_t crc = 0) {
  struct Table {
    uint32_t v[256];
    Table() {
      for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k)
          c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        v[i] = c;
      }
    }
  };
  static const Table table;
  crc = ~crc;
  for (size_t i = 0; i < n; ++i)
    crc = table.v[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

struct PngEncodeOptions {
  // zlib level 0..9 (libpng). Default 3: on a 24-megapixel 16-bit photo,
  // level 6 took ~6x longer than level 3 (31 s vs 5 s) for a file only ~1.4%
  // smaller. Raise it for archival output. The Windows (WIC) encoder has no
  // such knob and ignores it.
  int compression = 3;
  // An image whose alpha is everywhere fully opaque is written as RGB
  // (smaller file, and what a JPEG converted to PNG should look like). Turn
  // off to always write RGBA.
  bool dropOpaqueAlpha = true;
};

// Encodes `image` as a PNG. RGBA8_UNORM gives an 8-bit PNG, RGBA16_UNORM a
// 16-bit one; the float formats are refused (convert them to a UNORM format
// first, with convertImage). The Memory form replaces `out`; the file form
// writes to "<path>.tmp" and renames it over `path`, so a failed write never
// leaves a half-written file behind.
bool encodePngMemory(std::vector<uint8_t> &out, const ImageBuffer &image,
                     std::string *errorOut = nullptr,
                     const PngEncodeOptions &options = {});
bool encodePng(const std::string &path, const ImageBuffer &image,
               std::string *errorOut = nullptr,
               const PngEncodeOptions &options = {});

// Largest width or height a JPEG can hold (the format stores each side in 16
// bits; 65535 is the hard limit, this keeps clear of the encoders' edge cases).
// PNG has no such limit.
inline constexpr uint32_t kJpegMaxSide = 65500;
inline bool jpegSizeOk(uint32_t width, uint32_t height) {
  return width >= 1 && height >= 1 && width <= kJpegMaxSide &&
         height <= kJpegMaxSide;
}

// JPEG has no alpha channel. What to do with the image's alpha:
enum class JpegAlpha : uint8_t {
  // Composite over white: c' = (c*a + 255*(255-a) + 127) / 255. Fully opaque
  // pixels are copied exactly. The default, because it gives the same bytes on
  // every platform (the RGB under a transparent pixel is not specified, see
  // above) and is what a flattened picture should look like.
  FlattenOverWhite,
  // Write the stored RGB as it is and ignore alpha.
  Discard
};

// Chroma subsampling of the encoded JPEG.
enum class JpegChroma : uint8_t {
  Auto, // 4:4:4 (no subsampling) at quality >= 90, to keep coloured edges
        // crisp; else 4:2:0
  S420, // 4:2:0: the smallest files
  S444  // 4:4:4
};

struct JpegEncodeOptions {
  int quality = 90; // 1..100; values outside are clamped
  JpegAlpha alpha = JpegAlpha::FlattenOverWhite;
  JpegChroma chroma = JpegChroma::Auto;
};

// Encodes `image` as a baseline JPEG. JPEG is 8-bit only: RGBA8_UNORM is
// accepted, anything else is refused (convert first), as is a side over
// kJpegMaxSide ("JPEG can't hold a picture this size"). Same Memory / file
// split as encodePng; the Memory form is what you want when splicing EXIF /
// ICC into the bytes. The int overloads use the default options at that
// quality. Windows (WIC) asks for the chroma setting as a property of its
// encoder, which it may not honour for every combination.
bool encodeJpegMemory(std::vector<uint8_t> &out, const ImageBuffer &image,
                      const JpegEncodeOptions &options,
                      std::string *errorOut = nullptr);
bool encodeJpegMemory(std::vector<uint8_t> &out, const ImageBuffer &image,
                      int quality = 90, std::string *errorOut = nullptr);
bool encodeJpeg(const std::string &path, const ImageBuffer &image,
                const JpegEncodeOptions &options,
                std::string *errorOut = nullptr);
bool encodeJpeg(const std::string &path, const ImageBuffer &image,
                int quality = 90, std::string *errorOut = nullptr);
} // namespace liteui_image
