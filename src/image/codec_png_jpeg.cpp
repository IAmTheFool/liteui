// src/image/codec_png_jpeg.cpp

// Image files <-> ImageBuffer: libpng / libjpeg backend.

#include "image/codec_internal.hpp"
#include "platform/linux_common.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_codec.hpp"
#include "liteui/gfx/pixel_format.hpp"

namespace liteui_image {
namespace detail {
namespace {
// Read-callback state for libpng's png_set_read_fn — tracks how far
// we've consumed into the caller's buffer.
struct PngMemReader {
  const uint8_t *data;
  size_t size, offset = 0;
};
inline void pngMemRead(png_structp png, png_bytep out, png_size_t count) {
  auto *r = static_cast<PngMemReader *>(png_get_io_ptr(png));
  if (r->offset + count > r->size) {
    png_error(png, "liteui: PNG read past end of buffer");
    return;
  }
  std::memcpy(out, r->data + r->offset, count);
  r->offset += count;
}

// Custom error manager so a corrupt/truncated JPEG returns nullopt instead
// of libjpeg's default error_exit calling exit() and killing the process.
// Mirrors the setjmp/longjmp escape libpng uses via png_jmpbuf above.
struct JpegErrorMgr {
  jpeg_error_mgr pub; // must be first member — libjpeg treats this struct
                      // as a jpeg_error_mgr* via reinterpret_cast
  jmp_buf escape;
  std::string message;
};

inline void jpegErrorExit(j_common_ptr cinfo) {
  auto *err = reinterpret_cast<JpegErrorMgr *>(cinfo->err);
  char buf[JMSG_LENGTH_MAX];
  (*cinfo->err->format_message)(cinfo, buf);
  err->message = buf;
  longjmp(err->escape, 1);
}

} // namespace
} // namespace detail
} // namespace liteui_image

namespace liteui_image {
namespace codec_detail {
namespace {// libpng's default handlers print to stderr. These keep the message for the
// caller instead (warnings are dropped) and jump back to the setjmp point.
struct PngDiag {
  char message[192];
};
inline void pngErrorFn(png_structp png, png_const_charp msg) {
  if (auto *d = static_cast<PngDiag *>(png_get_error_ptr(png)))
    std::snprintf(d->message, sizeof d->message, "%s", msg ? msg : "");
  png_longjmp(png, 1);
}
inline void pngWarningFn(png_structp, png_const_charp) {}
inline std::string pngMessage(const PngDiag &d, const char *fallback) {
  return d.message[0] ? std::string("PNG: ") + d.message
                      : std::string(fallback);
}

} // namespace

// libpng can narrow 16 -> 8 bits while reading (png_set_scale_16, libpng >= 1.5.4).
// LITEUI_NO_PNG_SCALE16 turns that off, which makes decodeBackendInto narrow after
// the read instead (the tests use it to check that path).
#if defined(PNG_READ_SCALE_16_TO_8_SUPPORTED) && !defined(LITEUI_NO_PNG_SCALE16)
#define LITEUI_HAS_PNG_SCALE16 1
#endif

namespace {

// PNG -> the caller's memory (see decodeMemoryInto). 16-bit files stay 16-bit
// (RGBA16_UNORM) unless `to8bit` is set, in which case libpng narrows them while
// it reads (png_set_scale_16, the same (v + 128) / 257 as convertImage) and the
// delivered format is RGBA8_UNORM; everything else is delivered as RGBA8. `info`
// is the already-probed header.
inline bool decodePngInto(const uint8_t *data, size_t size,
                          const ImageInfo &info, bool to8bit,
                          const ImageAllocFn &alloc, std::string *err) {
  // Everything with a destructor is declared BEFORE setjmp: libpng reports
  // errors by longjmp, which skips the destructors of anything created after
  // it (that would leak a whole picture).
  std::vector<png_bytep> rows;
  PngDiag diag = {};

  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, &diag,
                                           pngErrorFn, pngWarningFn);
  png_infop pinfo = png ? png_create_info_struct(png) : nullptr;
  if (!png || !pinfo) {
    if (png)
      png_destroy_read_struct(&png, pinfo ? &pinfo : nullptr, nullptr);
    if (err)
      *err = "libpng init failed";
    return false;
  }
  if (setjmp(png_jmpbuf(png))) {
    png_destroy_read_struct(&png, &pinfo, nullptr);
    if (err)
      *err = pngMessage(diag, "libpng decode error");
    return false;
  }

  detail::PngMemReader reader{data, size};
  png_set_read_fn(png, &reader, detail::pngMemRead);
  png_read_info(png, pinfo);

  const png_uint_32 w = png_get_image_width(png, pinfo);
  const png_uint_32 h = png_get_image_height(png, pinfo);
  const int bitDepth = png_get_bit_depth(png, pinfo);
  const int colorType = png_get_color_type(png, pinfo);

  // Narrow while reading when asked (so the 16-bit picture is never held).
  // Without png_set_scale_16, decodeBackendInto reads the file at 16 bits and
  // narrows afterwards (to8bit is then false here).
  bool narrowedByPng = false;
#ifdef LITEUI_HAS_PNG_SCALE16
  if (to8bit && bitDepth == 16) {
    png_set_scale_16(png);
    narrowedByPng = true;
  }
#endif
  const bool wide = info.bufferFormat() == PixelFormat::RGBA16_UNORM &&
                    !narrowedByPng;
  const PixelFormat fmt =
      wide ? PixelFormat::RGBA16_UNORM : PixelFormat::RGBA8_UNORM;

  // Normalize every PNG variant to straight RGBA.
  if (colorType == PNG_COLOR_TYPE_PALETTE)
    png_set_palette_to_rgb(png);
  if (colorType == PNG_COLOR_TYPE_GRAY && bitDepth < 8)
    png_set_expand_gray_1_2_4_to_8(png);
  if (png_get_valid(png, pinfo, PNG_INFO_tRNS))
    png_set_tRNS_to_alpha(png);
  if (colorType == PNG_COLOR_TYPE_RGB || colorType == PNG_COLOR_TYPE_GRAY ||
      colorType == PNG_COLOR_TYPE_PALETTE)
    png_set_filler(png, wide ? 0xFFFF : 0xFF, PNG_FILLER_AFTER);
  if (colorType == PNG_COLOR_TYPE_GRAY ||
      colorType == PNG_COLOR_TYPE_GRAY_ALPHA)
    png_set_gray_to_rgb(png);
  png_set_interlace_handling(png);
  png_read_update_info(png, pinfo);

  const size_t bpp = wide ? 8 : 4;
  bool good = w == info.width && h == info.height &&
              png_get_rowbytes(png, pinfo) == static_cast<size_t>(w) * bpp;
  std::byte *dst = nullptr;
  if (good) {
    try { // an exception must not cross libpng's frames or skip the cleanup
      dst = alloc(w, h, fmt);
    } catch (const std::exception &) {
      dst = nullptr;
    }
    if (!dst) {
      png_destroy_read_struct(&png, &pinfo, nullptr);
      if (err)
        *err = "out of memory";
      return false;
    }
    rows.resize(h);
    for (png_uint_32 y = 0; y < h; ++y)
      rows[y] = reinterpret_cast<png_bytep>(dst + static_cast<size_t>(y) * w * bpp);
    png_read_image(png, rows.data());
  }
  png_destroy_read_struct(&png, &pinfo, nullptr);
  if (!good) {
    if (err)
      *err = "unexpected PNG layout";
    return false;
  }

  if (wide) {
    // libpng hands 16-bit samples over big-endian; make them native. Written
    // as byte assembly + memcpy, so it is right on either endianness.
    const size_t samples = static_cast<size_t>(w) * 4;
    for (png_uint_32 y = 0; y < h; ++y) {
      uint8_t *p = reinterpret_cast<uint8_t *>(dst + static_cast<size_t>(y) * w * bpp);
      for (size_t i = 0; i < samples; ++i, p += 2) {
        const auto v = static_cast<uint16_t>((p[0] << 8) | p[1]);
        std::memcpy(p, &v, 2);
      }
    }
  }
  return true;
}

// JPEG -> RGBA8 in the caller's memory (gray is replicated, alpha is opaque).
inline bool decodeJpegInto(const uint8_t *data, size_t size,
                           const ImageAllocFn &alloc, std::string *err) {
  std::vector<unsigned char> row; // declared before setjmp, see decodePngInto

  jpeg_decompress_struct cinfo;
  detail::JpegErrorMgr jerr;
  cinfo.err = jpeg_std_error(&jerr.pub);
  jerr.pub.error_exit = detail::jpegErrorExit;
  jerr.pub.output_message = [](j_common_ptr) {
  }; // warnings (corrupt data etc.) must not spam stderr
  if (setjmp(jerr.escape)) {
    jpeg_destroy_decompress(&cinfo);
    if (err)
      *err = jerr.message;
    return false;
  }

  jpeg_create_decompress(&cinfo);
  jpeg_mem_src(&cinfo, const_cast<unsigned char *>(data),
               static_cast<unsigned long>(size));
  jpeg_read_header(&cinfo, TRUE);
  // Ask for gray or RGB explicitly. libjpeg cannot convert CMYK/YCCK to RGB;
  // such a file raises its "unsupported color conversion" error here.
  cinfo.out_color_space = cinfo.num_components == 1 ? JCS_GRAYSCALE : JCS_RGB;
  jpeg_start_decompress(&cinfo);

  const int w = static_cast<int>(cinfo.output_width);
  const int h = static_cast<int>(cinfo.output_height);
  const int channels = cinfo.output_components; // 1 or 3
  std::byte *out = nullptr;
  try { // an exception must not cross libjpeg's frames or skip the cleanup
    out = alloc(static_cast<uint32_t>(w), static_cast<uint32_t>(h),
                PixelFormat::RGBA8_UNORM);
  } catch (const std::exception &) {
    out = nullptr;
  }
  if (!out) {
    jpeg_destroy_decompress(&cinfo);
    if (err)
      *err = "out of memory";
    return false;
  }
  row.resize(static_cast<size_t>(w) * channels);
  unsigned char *rowPtr = row.data();
  // libjpeg advances output_scanline inside jpeg_read_scanlines().
  // NOLINTNEXTLINE(bugprone-infinite-loop)
  while (cinfo.output_scanline < cinfo.output_height) {
    const int y = static_cast<int>(cinfo.output_scanline);
    jpeg_read_scanlines(&cinfo, &rowPtr, 1);
    uint8_t *dst = reinterpret_cast<uint8_t *>(out) +
                   static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
    for (int x = 0; x < w; ++x) {
      if (channels == 1)
        dst[x * 4 + 0] = dst[x * 4 + 1] = dst[x * 4 + 2] = row[x];
      else {
        dst[x * 4 + 0] = row[x * 3 + 0];
        dst[x * 4 + 1] = row[x * 3 + 1];
        dst[x * 4 + 2] = row[x * 3 + 2];
      }
      dst[x * 4 + 3] = 255; // JPEG carries no alpha channel
    }
  }
  jpeg_finish_decompress(&cinfo);
  jpeg_destroy_decompress(&cinfo);
  return true;
}

} // namespace

bool decodeBackendInto(const uint8_t *data, size_t size,
                              const ImageInfo &info, bool to8bit,
                              const ImageAllocFn &alloc, std::string *err) {
#ifndef LITEUI_HAS_PNG_SCALE16
  if (to8bit && info.format == ImageFileFormat::Png && info.bitDepth == 16) {
    std::optional<ImageBuffer> wide;
    auto keep = [&wide](uint32_t w, uint32_t h, PixelFormat f) -> std::byte * {
      wide = ImageBuffer::create(w, h, f);
      return wide ? wide->pixels.data() : nullptr;
    };
    if (!decodePngInto(data, size, info, false, keep, err))
      return false;
    return copyBufferInto(*wide, true, alloc, err);
  }
#endif
  if (info.format == ImageFileFormat::Png)
    return decodePngInto(data, size, info, to8bit, alloc, err);
  return decodeJpegInto(data, size, alloc, err);
}

namespace {

// libpng write callback appending to a vector. An allocation failure must
// not throw through libpng's C frames, so it is turned into png_error.
struct PngMemWriter {
  std::vector<uint8_t> *out;
};
inline void pngMemWrite(png_structp png, png_bytep data, png_size_t n) {
  auto *w = static_cast<PngMemWriter *>(png_get_io_ptr(png));
  bool ok = true;
  try {
    w->out->insert(w->out->end(), data, data + n);
  } catch (...) {
    ok = false;
  }
  if (!ok)
    png_error(png, "liteui: out of memory");
}
inline void pngMemFlush(png_structp) {}

// Feeds the image to libpng row by row. Kept out of encodePngBackend so no
// local of the setjmp-ing function is live across a possible longjmp.
struct PngLayout {
  bool wide; // 16 bits per channel
  bool rgb;  // no alpha channel written
};
inline void writePngRows(png_structp png, const ImageBuffer &img,
                         const PngLayout &layout) {
  const bool wide = layout.wide, rgb = layout.rgb;
  const int channels = rgb ? 3 : 4;
  std::vector<uint8_t> rowBuf(static_cast<size_t>(img.width) * channels *
                              (wide ? 2 : 1));
  for (uint32_t y = 0; y < img.height; ++y) {
    const uint8_t *src = reinterpret_cast<const uint8_t *>(img.row(y));
    if (!wide) {
      if (!rgb)
        std::memcpy(rowBuf.data(), src, rowBuf.size());
      else
        for (uint32_t x = 0; x < img.width; ++x)
          std::memcpy(&rowBuf[static_cast<size_t>(x) * 3],
                      src + static_cast<size_t>(x) * 4, 3);
    } else {
      // native 16-bit samples -> big-endian bytes (PNG's byte order)
      uint8_t *d = rowBuf.data();
      for (uint32_t x = 0; x < img.width; ++x)
        for (int c = 0; c < channels; ++c, d += 2) {
          uint16_t v;
          std::memcpy(&v, src + (static_cast<size_t>(x) * 4 + c) * 2, 2);
          d[0] = static_cast<uint8_t>(v >> 8);
          d[1] = static_cast<uint8_t>(v & 0xFF);
        }
    }
    png_write_row(png, rowBuf.data());
  }
}

} // namespace

bool encodePngBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                             const PngEncodeOptions &opt, std::string *err) {
  // Held in a struct that is passed by reference (so it lives in memory, not
  // a register) because libpng's error path longjmps back into this function.
  const PngLayout layout{img.format == PixelFormat::RGBA16_UNORM,
                         opt.dropOpaqueAlpha && isOpaque(img)};

  PngDiag diag = {};
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, &diag,
                                            pngErrorFn, pngWarningFn);
  png_infop pinfo = png ? png_create_info_struct(png) : nullptr;
  if (!png || !pinfo) {
    if (png)
      png_destroy_write_struct(&png, pinfo ? &pinfo : nullptr);
    if (err)
      *err = "libpng init failed";
    return false;
  }
  if (setjmp(png_jmpbuf(png))) {
    png_destroy_write_struct(&png, &pinfo);
    if (err)
      *err = pngMessage(diag, "libpng encode error");
    return false;
  }

  PngMemWriter writer{&out};
  png_set_write_fn(png, &writer, pngMemWrite, pngMemFlush);
  png_set_IHDR(png, pinfo, img.width, img.height, layout.wide ? 16 : 8,
               layout.rgb ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_RGB_ALPHA,
               PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
               PNG_FILTER_TYPE_DEFAULT);
  png_set_compression_level(png, std::clamp(opt.compression, 0, 9));
  png_write_info(png, pinfo);

  writePngRows(png, img, layout);
  png_write_end(png, pinfo);
  png_destroy_write_struct(&png, &pinfo);
  return true;
}

bool encodeJpegBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                              const JpegEncodeOptions &opt, std::string *err) {
  std::vector<unsigned char> rowBuf(static_cast<size_t>(img.width) * 3);
  unsigned char *buf =
      nullptr; // allocated by jpeg_mem_dest (malloc); freed below
  unsigned long bufSize = 0;

  jpeg_compress_struct cinfo;
  detail::JpegErrorMgr jerr;
  cinfo.err = jpeg_std_error(&jerr.pub);
  jerr.pub.error_exit = detail::jpegErrorExit;
  jerr.pub.output_message = [](j_common_ptr) {};
  if (setjmp(jerr.escape)) {
    jpeg_destroy_compress(&cinfo);
    std::free(buf);
    if (err)
      *err = jerr.message;
    return false;
  }

  jpeg_create_compress(&cinfo);
  jpeg_mem_dest(&cinfo, &buf, &bufSize);
  cinfo.image_width = img.width;
  cinfo.image_height = img.height;
  cinfo.input_components = 3;
  cinfo.in_color_space = JCS_RGB;
  jpeg_set_defaults(&cinfo);
  jpeg_set_quality(&cinfo, opt.quality, TRUE);
  // After the defaults: luma sampled 2x2 against 1x1 chroma is 4:2:0, luma 1x1
  // is 4:4:4.
  const int lumaSampling = wantFullChroma(opt) ? 1 : 2;
  cinfo.comp_info[0].h_samp_factor = lumaSampling;
  cinfo.comp_info[0].v_samp_factor = lumaSampling;
  jpeg_start_compress(&cinfo, TRUE);

  unsigned char *rowPtr = rowBuf.data();
  for (uint32_t y = 0; y < img.height; ++y) {
    packRowRgb(reinterpret_cast<const uint8_t *>(img.row(y)), img.width,
               opt.alpha == JpegAlpha::FlattenOverWhite, /*bgr=*/false,
               rowBuf.data());
    jpeg_write_scanlines(&cinfo, &rowPtr, 1);
  }
  jpeg_finish_compress(&cinfo);
  jpeg_destroy_compress(&cinfo);
  out.assign(buf, buf + bufSize);
  std::free(buf);
  return true;
}
} // namespace codec_detail
} // namespace liteui_image
