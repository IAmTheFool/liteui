#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_codec.hpp"

#if defined(_WIN32)
#include "platform/win32_common.hpp"
#else
#include "platform/linux_common.hpp"
#endif

namespace liteui_image {
namespace codec_detail {
// True when every pixel's alpha is fully opaque.
bool isOpaque(const ImageBuffer &img);

// One RGBA8 row -> packed 8-bit colour, RGB or BGR (WIC wants BGR), with the
// alpha composited over white or ignored. The one place JPEG rows are made,
// for both backends.
void packRowRgb(const uint8_t *src, uint32_t w, bool flatten, bool bgr,
                       uint8_t *dst);

bool wantFullChroma(const JpegEncodeOptions &o);

// Per-platform codecs (defined below in the Windows / Linux branches). The
// public functions have already validated their arguments.
// Decodes `data` (already probed and validated) into the memory `alloc` returns.
bool decodeBackendInto(const uint8_t *data, size_t size,
                              const ImageInfo &info, bool to8bit,
                              const ImageAllocFn &alloc, std::string *err);
bool encodePngBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                             const PngEncodeOptions &opt, std::string *err);
bool encodeJpegBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                              const JpegEncodeOptions &opt, std::string *err);
} // namespace codec_detail
} // namespace liteui_image

namespace liteui_image {
namespace codec_detail {
// Copies a decoded buffer into the caller's memory, narrowing 16 -> 8 bits when
// asked (the rule is (v + 128) / 257, the same as convertImage). This is how a
// backend that has to decode to an ImageBuffer first (the libpng fallback when
// LITEUI_NO_PNG_SCALE16 is set) fills decodeXxxInto's storage; the WIC backend
// and the normal libpng / libjpeg path write there directly and do not use it.
bool copyBufferInto(const ImageBuffer &b, bool to8bit,
                           const ImageAllocFn &alloc, std::string *err);
} // namespace codec_detail
} // namespace liteui_image

#if defined(_WIN32)
namespace liteui_image {
namespace codec_detail {
// Decodes straight into the caller's memory (see decodeFileInto), so a picture
// is never held twice. The pixels come through a format converter to
// straight-alpha RGBA: 32bppRGBA for 8-bit files, 64bppRGBA (16-bit UNORM per
// channel) for a 16-bit PNG.
//   * 8-bit file, or 16-bit file kept at 16 bits: one CopyPixels into `alloc`'s
//     memory, no intermediate buffer.
//   * 16-bit file with to8bit: WIC still produces 16-bit samples, but they are
//     pulled in bands of about a megabyte and narrowed into the 8-bit storage
//     with (v + 128) / 257 right here, so the full 16-bit picture never exists
//     and the rounding is the library's own rule, not whatever WIC's converter
//     would do for 64bppRGBA -> 32bppRGBA.
// What WIC itself caches inside the decoder (e.g. an interlaced PNG) is outside
// our control and not counted here.
bool decodeBackendInto(const uint8_t *data, size_t size,
                              const ImageInfo &info, bool to8bit,
                              const ImageAllocFn &alloc, std::string *err);

bool encodePngBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                             const PngEncodeOptions &opt, std::string *err);

// JPEG: the colour is packed straight into a 24bpp BGR WIC bitmap (alpha
// already flattened or dropped by packRowRgb), so there is one copy of the
// picture, not two, and no format converter is needed.
bool encodeJpegBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                              const JpegEncodeOptions &opt, std::string *err);
} // namespace codec_detail
} // namespace liteui_image
#endif // _WIN32

#if !defined(_WIN32)
namespace liteui_image {
namespace codec_detail {
bool decodeBackendInto(const uint8_t *data, size_t size,
                              const ImageInfo &info, bool to8bit,
                              const ImageAllocFn &alloc, std::string *err);

bool encodePngBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                             const PngEncodeOptions &opt, std::string *err);

bool encodeJpegBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                              const JpegEncodeOptions &opt, std::string *err);
} // namespace codec_detail
} // namespace liteui_image
#endif // !_WIN32
