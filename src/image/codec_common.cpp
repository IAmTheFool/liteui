// src/image/codec_common.cpp

// Image files <-> ImageBuffer: the part that needs no codec library. probe*,
// file reading/writing, input validation and the public entry points live
// here; the actual decoders/encoders are the per-platform backends
// (codec_wic.cpp, codec_png_jpeg.cpp).

#include "image/codec_internal.hpp"
#if defined(_WIN32)
#include "platform/win32_common.hpp"
#else
#include "platform/linux_common.hpp"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_codec.hpp"
#include "liteui/gfx/image_display.hpp"
#include "liteui/gfx/pixel_format.hpp"

namespace liteui_image {
namespace codec_detail {
namespace {inline uint32_t be32(const uint8_t *p) {
  return (static_cast<uint32_t>(p[0]) << 24) |
         (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}
inline uint32_t be16(const uint8_t *p) {
  return (static_cast<uint32_t>(p[0]) << 8) | static_cast<uint32_t>(p[1]);
}

// UTF-8 path in, FILE* out (the Windows CRT's fopen would read the path in
// the ANSI code page, so go through the wide variant there).
inline FILE *openFile(const std::string &path, bool forWrite) {
#if defined(_WIN32)
  return _wfopen(toWide(path).c_str(), forWrite ? L"wb" : L"rb");
#else
  return std::fopen(path.c_str(), forWrite ? "wb" : "rb");
#endif
}
inline bool seekTo(FILE *f, uint64_t off) {
#if defined(_WIN32)
  return _fseeki64(f, static_cast<__int64>(off), SEEK_SET) == 0;
#else
  return fseeko(f, static_cast<off_t>(off), SEEK_SET) == 0;
#endif
}
inline bool fileLength(FILE *f, uint64_t &len) {
#if defined(_WIN32)
  if (_fseeki64(f, 0, SEEK_END) != 0)
    return false;
  const __int64 n = _ftelli64(f);
#else
  if (fseeko(f, 0, SEEK_END) != 0)
    return false;
  const off_t n = ftello(f);
#endif
  if (n < 0)
    return false;
  len = static_cast<uint64_t>(n);
  return true;
}

// Random-access byte sources for the header probe, so one parser serves
// both a memory buffer and a file (the file is never read whole).
struct MemSource {
  const uint8_t *data;
  uint64_t length;
  uint64_t size() const { return length; }
  bool read(uint64_t off, void *dst, size_t n) const {
    if (off > length || n > length - off)
      return false;
    std::memcpy(dst, data + off, n);
    return true;
  }
};
struct FileSource {
  FILE *f;
  uint64_t length;
  uint64_t size() const { return length; }
  bool read(uint64_t off, void *dst, size_t n) const {
    if (off > length || n > length - off)
      return false;
    return seekTo(f, off) && std::fread(dst, 1, n, f) == n;
  }
};

// PNG: IHDR gives size/depth/colour type; then the chunk list is walked
// (lengths only, nothing is read or checksummed) to see whether a tRNS
// chunk exists and whether the file really reaches its IEND.
template <class Src>
std::optional<ImageInfo> probePng(const Src &src, std::string *err) {
  auto fail = [&](const char *msg) -> std::optional<ImageInfo> {
    if (err)
      *err = msg;
    return std::nullopt;
  };
  const uint64_t total = src.size();
  // Layout after the 8-byte signature: length(4) "IHDR"(4) then 13 bytes:
  // width(4) height(4) depth(1) colorType(1) compression(1) filter(1)
  // interlace(1).
  uint8_t h[21];
  if (!src.read(8, h, sizeof h))
    return fail("not a valid PNG (header too short)");
  if (be32(h) != 13 || std::memcmp(h + 4, "IHDR", 4) != 0)
    return fail("not a valid PNG (no IHDR chunk)");
  ImageInfo info;
  info.format = ImageFileFormat::Png;
  info.width = be32(h + 8);
  info.height = be32(h + 12);
  info.bitDepth = h[16];
  const int colorType = h[17];
  if (info.width == 0 || info.height == 0 || info.width > 0x7FFFFFFFu ||
      info.height > 0x7FFFFFFFu)
    return fail("not a valid PNG (bad image size)");
  const bool depthOk = info.bitDepth == 1 || info.bitDepth == 2 ||
                       info.bitDepth == 4 || info.bitDepth == 8 ||
                       info.bitDepth == 16;
  const bool typeOk = colorType == 0 || colorType == 2 || colorType == 3 ||
                      colorType == 4 || colorType == 6;
  if (!depthOk || !typeOk)
    return fail("not a valid PNG (bad bit depth or color type)");
  info.hasAlpha = colorType == 4 || colorType == 6;

  bool sawEnd = false;
  uint64_t off = 8;
  for (;;) {
    uint8_t c[8];
    if (off + 12 > total || !src.read(off, c, sizeof c))
      break; // ran out of file before an IEND
    const uint64_t len = be32(c);
    if (len > 0x7FFFFFFFull)
      return fail("not a valid PNG (corrupt chunk length)");
    const uint64_t next = off + 12 + len; // length + type + data + CRC
    if (next > total)
      break;
    if (std::memcmp(c + 4, "tRNS", 4) == 0)
      info.hasAlpha = true;
    if (std::memcmp(c + 4, "IEND", 4) == 0) {
      sawEnd = true;
      break;
    }
    off = next;
  }
  info.truncated = !sawEnd;
  return info;
}

// JPEG: walk the marker segments up to the first start-of-frame, which
// holds precision, height and width.
template <class Src>
std::optional<ImageInfo> probeJpeg(const Src &src, std::string *err) {
  auto fail = [&](const char *msg) -> std::optional<ImageInfo> {
    if (err)
      *err = msg;
    return std::nullopt;
  };
  uint64_t pos = 2; // past the FF D8 that sniffing already matched
  for (int guard = 0; guard < 100000; ++guard) {
    uint8_t b = 0;
    if (!src.read(pos, &b, 1))
      return fail("not a valid JPEG (header is truncated)");
    if (b != 0xFF)
      return fail("not a valid JPEG (corrupt marker)");
    uint8_t code = 0xFF;
    while (code == 0xFF) // any number of 0xFF fill bytes may precede a code
    {
      ++pos;
      if (!src.read(pos, &code, 1))
        return fail("not a valid JPEG (header is truncated)");
    }
    ++pos; // now just past the marker code
    if (code == 0xD8 || code == 0x01 || (code >= 0xD0 && code <= 0xD7))
      continue; // standalone marker, no length field
    if (code == 0xD9 || code == 0xDA)
      return fail("not a valid JPEG (no frame header before the image data)");
    uint8_t seg[8];
    if (!src.read(pos, seg, 2))
      return fail("not a valid JPEG (header is truncated)");
    const uint32_t len = be16(seg);
    if (len < 2)
      return fail("not a valid JPEG (corrupt segment length)");
    const bool sof =
        code >= 0xC0 && code <= 0xCF && code != 0xC4 && code != 0xC8 &&
        code != 0xCC; // DHT, JPG, DAC share the range but are not frames
    if (sof) {
      if (len < 8 || !src.read(pos + 2, seg, 6))
        return fail("not a valid JPEG (corrupt frame header)");
      ImageInfo info;
      info.format = ImageFileFormat::Jpeg;
      info.bitDepth = seg[0];
      info.height = be16(seg + 1);
      info.width = be16(seg + 3);
      if (info.width == 0 || info.height == 0)
        return fail(
            "unsupported JPEG (image height is not in the frame header)");
      return info;
    }
    pos += len;
  }
  return fail("not a valid JPEG (too many segments before the frame header)");
}

template <class Src>
std::optional<ImageInfo> probeSource(const Src &src, std::string *err) {
  static const uint8_t kPngSig[8] = {0x89, 0x50, 0x4E, 0x47,
                                     0x0D, 0x0A, 0x1A, 0x0A};
  uint8_t head[8] = {};
  const size_t n =
      static_cast<size_t>(std::min<uint64_t>(src.size(), sizeof head));
  if (n == 0) {
    if (err)
      *err = "empty file";
    return std::nullopt;
  }
  if (!src.read(0, head, n)) {
    if (err)
      *err = "failed to read file";
    return std::nullopt;
  }
  if (n == 8 && std::memcmp(head, kPngSig, 8) == 0)
    return probePng(src, err);
  if (n >= 3 && head[0] == 0xFF && head[1] == 0xD8 && head[2] == 0xFF)
    return probeJpeg(src, err);
  if (err)
    *err = "unrecognized image format (not PNG or JPEG)";
  return std::nullopt;
}

inline bool readFileBytes(const std::string &path, std::vector<uint8_t> &out,
                          std::string *err) {
  FILE *f = openFile(path, false);
  if (!f) {
    if (err)
      *err = "failed to open file";
    return false;
  }
  uint64_t len = 0;
  bool ok = fileLength(f, len) && seekTo(f, 0);
  if (ok) {
    try {
      out.resize(static_cast<size_t>(len));
    } catch (const std::exception &) {
      std::fclose(f);
      if (err)
        *err = "out of memory";
      return false;
    }
    ok = len == 0 || std::fread(out.data(), 1, out.size(), f) == out.size();
  }
  std::fclose(f);
  if (!ok && err)
    *err = "failed to read file";
  return ok;
}

// Writes `path` via "<path>.tmp" + rename, so an existing file is replaced
// in one step and a failed write leaves nothing half-written.
inline bool writeFileAtomic(const std::string &path,
                            const std::vector<uint8_t> &bytes,
                            std::string *err) {
  const std::string tmp = path + ".tmp";
  FILE *f = openFile(tmp, true);
  if (!f) {
    if (err)
      *err = "failed to create file";
    return false;
  }
  bool ok = bytes.empty() ||
            std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
  ok = std::fflush(f) == 0 && ok;
  ok = std::fclose(f) == 0 && ok;
#if defined(_WIN32)
  const std::wstring wtmp = toWide(tmp);
  if (ok)
    ok = MoveFileExW(wtmp.c_str(), toWide(path).c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
  if (!ok)
    _wremove(wtmp.c_str());
#else
  if (ok)
    ok = std::rename(tmp.c_str(), path.c_str()) == 0;
  if (!ok)
    std::remove(tmp.c_str());
#endif
  if (!ok && err)
    *err = "failed to write file";
  return ok;
}

} // namespace

bool isOpaque(const ImageBuffer &img) {
  const bool wide = img.format == PixelFormat::RGBA16_UNORM;
  for (uint32_t y = 0; y < img.height; ++y) {
    const std::byte *row = img.row(y);
    if (wide) {
      for (uint32_t x = 0; x < img.width; ++x) {
        uint16_t a;
        std::memcpy(&a, row + (static_cast<size_t>(x) * 4 + 3) * 2, 2);
        if (a != 0xFFFF)
          return false;
      }
    } else {
      for (uint32_t x = 0; x < img.width; ++x)
        if (static_cast<uint8_t>(row[static_cast<size_t>(x) * 4 + 3]) != 0xFF)
          return false;
    }
  }
  return true;
}

namespace {

// Walks every chunk of a PNG held in memory and checks the file is whole:
// each chunk's data and CRC are present and correct, there is at least one
// IDAT, and the last chunk is IEND. (The signature and IHDR were already
// checked by probePng.) libpng enforces most of this itself; WIC does not, so
// this runs before either decoder, which also makes the two agree.
inline bool validatePngChunks(const uint8_t *d, size_t n, std::string *err) {
  auto fail = [&](const char *msg) {
    if (err)
      *err = msg;
    return false;
  };
  size_t off = 8;
  bool sawIdat = false, sawEnd = false;
  while (off + 12 <= n) {
    const uint64_t len = be32(d + off);
    if (len > 0x7FFFFFFFull)
      return fail("PNG chunk length is invalid");
    if (off + 12 + len > n)
      return fail("PNG is truncated");
    const uint8_t *type =
        d + off + 4; // type and data are contiguous: one CRC run
    if (crc32(type, static_cast<size_t>(4 + len)) != be32(d + off + 8 + len))
      return fail("PNG is corrupt (chunk CRC mismatch)");
    if (std::memcmp(type, "IDAT", 4) == 0)
      sawIdat = true;
    if (std::memcmp(type, "IEND", 4) == 0) {
      sawEnd = true;
      break;
    }
    off += 12 + static_cast<size_t>(len);
  }
  if (!sawEnd)
    return fail("PNG is truncated");
  if (!sawIdat)
    return fail("PNG has no image data");
  return true;
}

// Alpha composited over white, rounded: exact for a == 255.
inline uint8_t overWhite(uint8_t c, uint8_t a) {
  return static_cast<uint8_t>(
      (static_cast<unsigned>(c) * a + 255u * (255u - a) + 127u) / 255u);
}

} // namespace

void packRowRgb(const uint8_t *src, uint32_t w, bool flatten, bool bgr,
                       uint8_t *dst) {
  for (uint32_t x = 0; x < w; ++x, src += 4, dst += 3) {
    const uint8_t a = src[3];
    const bool blend = flatten && a != 255;
    const uint8_t r = blend ? overWhite(src[0], a) : src[0];
    const uint8_t g = blend ? overWhite(src[1], a) : src[1];
    const uint8_t b = blend ? overWhite(src[2], a) : src[2];
    dst[0] = bgr ? b : r;
    dst[1] = g;
    dst[2] = bgr ? r : b;
  }
}

bool wantFullChroma(const JpegEncodeOptions &o) {
  return o.chroma == JpegChroma::S444 ||
         (o.chroma == JpegChroma::Auto && o.quality >= 90);
}

namespace {

inline bool checkEncodable(const ImageBuffer &img, bool jpeg,
                           std::string *err) {
  auto fail = [&](const char *msg) {
    if (err)
      *err = msg;
    return false;
  };
  if (!img.valid() || img.empty())
    return fail("image is empty or invalid");
  if (jpeg) {
    if (img.format != PixelFormat::RGBA8_UNORM)
      return fail(
          "JPEG needs an RGBA8_UNORM image (convert with convertImage first)");
    if (!jpegSizeOk(img.width, img.height))
      return fail("JPEG can't hold a picture this size");
  } else {
    if (img.format != PixelFormat::RGBA8_UNORM &&
        img.format != PixelFormat::RGBA16_UNORM)
      return fail("PNG needs an RGBA8_UNORM or RGBA16_UNORM image (convert "
                  "with convertImage first)");
    if (img.width > 0x7FFFFFFFu || img.height > 0x7FFFFFFFu)
      return fail("image is too large for PNG");
  }
  return true;
}

} // namespace
} // namespace codec_detail
} // namespace liteui_image

namespace liteui_image {
std::optional<ImageInfo> probeMemory(const uint8_t *data, size_t size,
                                     std::string *errorOut) {
  if (!data || size == 0) {
    if (errorOut)
      *errorOut = "empty buffer";
    return std::nullopt;
  }
  return codec_detail::probeSource(codec_detail::MemSource{data, size},
                                   errorOut);
}

std::optional<ImageInfo> probeFile(const std::string &path,
                                   std::string *errorOut) {
  FILE *f = codec_detail::openFile(path, false);
  if (!f) {
    if (errorOut)
      *errorOut = "failed to open file";
    return std::nullopt;
  }
  uint64_t len = 0;
  std::optional<ImageInfo> info;
  if (codec_detail::fileLength(f, len))
    info =
        codec_detail::probeSource(codec_detail::FileSource{f, len}, errorOut);
  else if (errorOut)
    *errorOut = "failed to read file";
  std::fclose(f);
  return info;
}
} // namespace liteui_image

namespace liteui_image {
namespace codec_detail {
bool copyBufferInto(const ImageBuffer &b, bool to8bit,
                           const ImageAllocFn &alloc, std::string *err) {
  const bool narrow = to8bit && b.format == PixelFormat::RGBA16_UNORM;
  const PixelFormat f = narrow ? PixelFormat::RGBA8_UNORM : b.format;
  std::byte *dst = nullptr;
  try {
    dst = alloc(b.width, b.height, f);
  } catch (const std::exception &) {
    dst = nullptr;
  }
  if (!dst) {
    if (err)
      *err = "out of memory";
    return false;
  }
  const size_t rowBytes = static_cast<size_t>(b.width) * bytesPerPixel(f);
  const size_t samples = static_cast<size_t>(b.width) * 4;
  for (uint32_t y = 0; y < b.height; ++y) {
    const std::byte *s = b.row(y);
    std::byte *d = dst + static_cast<size_t>(y) * rowBytes;
    if (!narrow) {
      std::memcpy(d, s, rowBytes);
    } else {
      for (size_t i = 0; i < samples; ++i) {
        uint16_t v;
        std::memcpy(&v, s + i * 2, 2);
        d[i] = static_cast<std::byte>((v + 128u) / 257u);
      }
    }
  }
  return true;
}
} // namespace codec_detail
} // namespace liteui_image

namespace liteui_image {
bool decodeMemoryInto(const uint8_t *data, size_t size,
                      const ImageAllocFn &alloc, std::string *errorOut,
                      const DecodeOptions &options) {
  try {
    if (!alloc) {
      if (errorOut)
        *errorOut = "no allocator";
      return false;
    }
    auto info = probeMemory(data, size, errorOut);
    if (!info)
      return false;
    if (info->truncated) {
      if (errorOut)
        *errorOut = "PNG is truncated";
      return false;
    }
    if (info->format == ImageFileFormat::Png &&
        !codec_detail::validatePngChunks(data, size, errorOut))
      return false;
    return codec_detail::decodeBackendInto(data, size, *info, options.to8bit,
                                           alloc, errorOut);
  } catch (const std::exception &e) {
    if (errorOut)
      *errorOut = std::string("decode failed: ") + e.what();
    return false;
  }
}

bool decodeFileInto(const std::string &path, const ImageAllocFn &alloc,
                    std::string *errorOut, const DecodeOptions &options) {
  // The whole file is read into memory first: both libpng and WIC then decode
  // from one buffer, and the same code path serves decodeMemoryInto.
  std::vector<uint8_t> bytes;
  try {
    if (!codec_detail::readFileBytes(path, bytes, errorOut))
      return false;
  } catch (const std::exception &e) {
    if (errorOut)
      *errorOut = std::string("read failed: ") + e.what();
    return false;
  }
  if (bytes.empty()) {
    if (errorOut)
      *errorOut = "empty file";
    return false;
  }
  return decodeMemoryInto(bytes.data(), bytes.size(), alloc, errorOut, options);
}

std::optional<ImageBuffer> decodeMemoryBuffer(const uint8_t *data, size_t size,
                                              std::string *errorOut,
                                              const DecodeOptions &options) {
  std::optional<ImageBuffer> out;
  auto alloc = [&out](uint32_t w, uint32_t h, PixelFormat f) -> std::byte * {
    out = ImageBuffer::create(w, h, f);
    return out ? out->pixels.data() : nullptr;
  };
  if (!decodeMemoryInto(data, size, alloc, errorOut, options))
    return std::nullopt;
  return out;
}

std::optional<ImageBuffer> decodeFileBuffer(const std::string &path,
                                            std::string *errorOut,
                                            const DecodeOptions &options) {
  std::optional<ImageBuffer> out;
  auto alloc = [&out](uint32_t w, uint32_t h, PixelFormat f) -> std::byte * {
    out = ImageBuffer::create(w, h, f);
    return out ? out->pixels.data() : nullptr;
  };
  if (!decodeFileInto(path, alloc, errorOut, options))
    return std::nullopt;
  return out;
}

// ---- The 8-bit API: thin wrappers over decodeFileInto -------------------------
// decodeFile / decodeMemory used to be two more decoders per platform (WIC on
// Windows; libpng + libjpeg, chosen by file EXTENSION, on Linux). They are now
// wrappers: decodeFileInto / decodeMemoryInto decode (so every check those make
// applies: the format comes from the content, a truncated PNG or one with a bad
// chunk CRC is refused), straight into the CanvasImage's own pixels, with
// DecodeOptions::to8bit so a 16-bit PNG is narrowed to the nearest byte,
// (v + 128) / 257, the rule convertImage uses (the old Linux decoder cut the low
// byte off; WIC rounded).
} // namespace liteui_image

namespace liteui_image {
namespace codec_detail {
namespace {// Decodes into a CanvasImage (always RGBA8: the caller asked for to8bit).
template <class Run>
inline std::optional<CanvasImage> decodeToCanvas(Run &&run, std::string *err) {
  std::optional<CanvasImage> img;
  bool tooLarge = false;
  auto alloc = [&](uint32_t w, uint32_t h, PixelFormat f) -> std::byte * {
    constexpr auto kMax =
        static_cast<uint32_t>(std::numeric_limits<int>::max());
    if (f != PixelFormat::RGBA8_UNORM)
      return nullptr;
    if (w > kMax || h > kMax) {
      tooLarge = true;
      return nullptr;
    }
    try {
      img.emplace(static_cast<int>(w), static_cast<int>(h));
    } catch (const std::exception &) {
      return nullptr;
    }
    return reinterpret_cast<std::byte *>(img->pixels.data());
  };
  DecodeOptions options;
  options.to8bit = true;
  if (!run(ImageAllocFn(alloc), options)) {
    if (tooLarge && err)
      *err = "image is too large";
    return std::nullopt;
  }
  return img;
}

} // namespace
} // namespace codec_detail
} // namespace liteui_image

namespace liteui_image {
std::optional<CanvasImage> decodeMemory(const uint8_t *data, size_t size,
                                        std::string *errorOut) {
  return codec_detail::decodeToCanvas(
      [&](const ImageAllocFn &alloc, const DecodeOptions &opt) {
        return decodeMemoryInto(data, size, alloc, errorOut, opt);
      },
      errorOut);
}

std::optional<CanvasImage> decodeFile(const std::string &path,
                                      std::string *errorOut) {
  return codec_detail::decodeToCanvas(
      [&](const ImageAllocFn &alloc, const DecodeOptions &opt) {
        return decodeFileInto(path, alloc, errorOut, opt);
      },
      errorOut);
}

bool encodePngMemory(std::vector<uint8_t> &out, const ImageBuffer &image,
                     std::string *errorOut, const PngEncodeOptions &options) {
  out.clear();
  if (!codec_detail::checkEncodable(image, false, errorOut))
    return false;
  bool ok = false;
  try {
    ok = codec_detail::encodePngBackend(out, image, options, errorOut);
  } catch (const std::exception &e) {
    if (errorOut)
      *errorOut = std::string("PNG encode failed: ") + e.what();
  }
  if (!ok)
    out.clear();
  return ok;
}

bool encodePng(const std::string &path, const ImageBuffer &image,
               std::string *errorOut, const PngEncodeOptions &options) {
  std::vector<uint8_t> bytes;
  return encodePngMemory(bytes, image, errorOut, options) &&
         codec_detail::writeFileAtomic(path, bytes, errorOut);
}

bool encodeJpegMemory(std::vector<uint8_t> &out, const ImageBuffer &image,
                      const JpegEncodeOptions &options, std::string *errorOut) {
  out.clear();
  if (!codec_detail::checkEncodable(image, true, errorOut))
    return false;
  JpegEncodeOptions opt = options;
  opt.quality = std::clamp(opt.quality, 1, 100);
  bool ok = false;
  try {
    ok = codec_detail::encodeJpegBackend(out, image, opt, errorOut);
  } catch (const std::exception &e) {
    if (errorOut)
      *errorOut = std::string("JPEG encode failed: ") + e.what();
  }
  if (!ok)
    out.clear();
  return ok;
}

bool encodeJpegMemory(std::vector<uint8_t> &out, const ImageBuffer &image,
                      int quality, std::string *errorOut) {
  JpegEncodeOptions opt;
  opt.quality = quality;
  return encodeJpegMemory(out, image, opt, errorOut);
}

bool encodeJpeg(const std::string &path, const ImageBuffer &image,
                const JpegEncodeOptions &options, std::string *errorOut) {
  std::vector<uint8_t> bytes;
  return encodeJpegMemory(bytes, image, options, errorOut) &&
         codec_detail::writeFileAtomic(path, bytes, errorOut);
}

bool encodeJpeg(const std::string &path, const ImageBuffer &image, int quality,
                std::string *errorOut) {
  JpegEncodeOptions opt;
  opt.quality = quality;
  return encodeJpeg(path, image, opt, errorOut);
}
} // namespace liteui_image

namespace liteui_image {
float srgbToLinear(float encoded) {
  const float a = std::fabs(encoded);
  const float r =
      a <= 0.04045f ? a / 12.92f : std::pow((a + 0.055f) / 1.055f, 2.4f);
  return std::copysign(r, encoded);
}

float linearToSrgb(float linear) {
  const float a = std::fabs(linear);
  const float r =
      a <= 0.0031308f ? a * 12.92f : 1.055f * std::pow(a, 1.0f / 2.4f) - 0.055f;
  return std::copysign(r, linear);
}
} // namespace liteui_image

namespace liteui_image {
namespace detail {
namespace {// 8-bit sRGB code -> linear float, built once.
inline const float *srgbDecode8Table() {
  static const auto table = [] {
    std::array<float, 256> t{};
    for (int i = 0; i < 256; ++i)
      t[i] = srgbToLinear(static_cast<float>(i) / 255.0f);
    return t;
  }();
  return table.data();
}

// 16-bit sRGB code -> linear float (256 KB), built once.
inline const float *srgbDecode16Table() {
  static const std::vector<float> table = [] {
    std::vector<float> t(65536);
    for (int i = 0; i < 65536; ++i)
      t[i] = srgbToLinear(static_cast<float>(i) / 65535.0f);
    return t;
  }();
  return table.data();
}

// half -> float for every possible 16-bit pattern (256 KB), built once;
// faster than the branchy halfToFloat in the per-pixel loops.
inline const float *halfDecodeTable() {
  static const std::vector<float> table = [] {
    std::vector<float> t(65536);
    for (uint32_t i = 0; i < 65536; ++i)
      t[i] = halfToFloat(static_cast<uint16_t>(i));
    return t;
  }();
  return table.data();
}

// linear 0..1 -> sRGB 0..1 by table lookup with linear interpolation.
// 16384 steps keep the error near 1e-6, far below half an LSB even of a
// 16-bit output, and replace a pow() per channel per pixel.
constexpr uint32_t kEncodeSteps = 16384;
inline const float *srgbEncodeTable() {
  static const std::vector<float> table = [] {
    std::vector<float> t(kEncodeSteps + 1);
    for (uint32_t i = 0; i <= kEncodeSteps; ++i)
      t[i] = linearToSrgb(static_cast<float>(i) /
                          static_cast<float>(kEncodeSteps));
    return t;
  }();
  return table.data();
}
// `v` must already be in 0..1 (see clamp01).
inline float encodeFast(const float *table, float v) {
  const float t = v * static_cast<float>(kEncodeSteps);
  const auto i = static_cast<uint32_t>(t);
  if (i >= kEncodeSteps)
    return table[kEncodeSteps];
  const float f = t - static_cast<float>(i);
  return table[i] + (table[i + 1] - table[i]) * f;
}

// NaN -> 0, clamp to 0..1.
inline float clamp01(float v) {
  return (v != v) ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v));
}
inline uint8_t quantize8(float v) {
  // clamp01 bounds v to [0,1], so +0.5f then truncation rounds correctly.
  // NOLINTNEXTLINE(bugprone-incorrect-roundings)
  return static_cast<uint8_t>(clamp01(v) * 255.0f + 0.5f);
}
inline uint16_t quantize16(float v) {
  // clamp01 bounds v to [0,1], so +0.5f then truncation rounds correctly.
  // NOLINTNEXTLINE(bugprone-incorrect-roundings)
  return static_cast<uint16_t>(clamp01(v) * 65535.0f + 0.5f);
}

// Pixels processed per step by the row loops: float scratch space stays
// a fixed 16 KB whatever the image size.
constexpr uint32_t kChunk = 1024;

inline bool isUnorm(PixelFormat f) {
  return f == PixelFormat::RGBA8_UNORM || f == PixelFormat::RGBA16_UNORM;
}

// Loads n pixels of row y starting at column x0 as linear-light float
// RGBA. UNORM colour is sRGB-decoded; their alpha is just normalised.
// The caller has validated the buffer and the range.
inline void loadLinear(const ImageBuffer &b, uint32_t y, uint32_t x0,
                       uint32_t n, float *out) {
  const std::byte *p = b.pixels.data() + static_cast<size_t>(y) * b.rowStride +
                       static_cast<size_t>(x0) * bytesPerPixel(b.format);
  switch (b.format) {
  case PixelFormat::RGBA8_UNORM: {
    const float *lut = srgbDecode8Table();
    const uint8_t *q = reinterpret_cast<const uint8_t *>(p);
    for (uint32_t i = 0; i < n; ++i, q += 4, out += 4) {
      out[0] = lut[q[0]];
      out[1] = lut[q[1]];
      out[2] = lut[q[2]];
      out[3] = static_cast<float>(q[3]) / 255.0f;
    }
    break;
  }
  case PixelFormat::RGBA16_UNORM: {
    const float *lut = srgbDecode16Table();
    for (uint32_t i = 0; i < n; ++i, p += 8, out += 4) {
      uint16_t v[4];
      std::memcpy(v, p, sizeof v);
      out[0] = lut[v[0]];
      out[1] = lut[v[1]];
      out[2] = lut[v[2]];
      out[3] = static_cast<float>(v[3]) / 65535.0f;
    }
    break;
  }
  case PixelFormat::RGBA16_FLOAT: {
    const float *lut = halfDecodeTable();
    for (uint32_t i = 0; i < n; ++i, p += 8, out += 4) {
      uint16_t v[4];
      std::memcpy(v, p, sizeof v);
      out[0] = lut[v[0]];
      out[1] = lut[v[1]];
      out[2] = lut[v[2]];
      out[3] = lut[v[3]];
    }
    break;
  }
  case PixelFormat::RGBA32_FLOAT:
    std::memcpy(out, p, static_cast<size_t>(n) * 16);
    break;
  }
}

// Inverse of loadLinear: stores n linear float RGBA pixels. UNORM
// destinations sanitise (NaN -> 0), clamp, sRGB-encode and round.
inline void storeLinear(ImageBuffer &b, uint32_t y, uint32_t x0, uint32_t n,
                        const float *in) {
  std::byte *p = b.pixels.data() + static_cast<size_t>(y) * b.rowStride +
                 static_cast<size_t>(x0) * bytesPerPixel(b.format);
  switch (b.format) {
  case PixelFormat::RGBA8_UNORM: {
    const float *tab = srgbEncodeTable();
    uint8_t *q = reinterpret_cast<uint8_t *>(p);
    for (uint32_t i = 0; i < n; ++i, q += 4, in += 4) {
      q[0] = quantize8(encodeFast(tab, clamp01(in[0])));
      q[1] = quantize8(encodeFast(tab, clamp01(in[1])));
      q[2] = quantize8(encodeFast(tab, clamp01(in[2])));
      q[3] = quantize8(in[3]);
    }
    break;
  }
  case PixelFormat::RGBA16_UNORM: {
    const float *tab = srgbEncodeTable();
    for (uint32_t i = 0; i < n; ++i, p += 8, in += 4) {
      const uint16_t v[4] = {quantize16(encodeFast(tab, clamp01(in[0]))),
                             quantize16(encodeFast(tab, clamp01(in[1]))),
                             quantize16(encodeFast(tab, clamp01(in[2]))),
                             quantize16(in[3])};
      std::memcpy(p, v, sizeof v);
    }
    break;
  }
  case PixelFormat::RGBA16_FLOAT:
    for (uint32_t i = 0; i < n; ++i, p += 8, in += 4) {
      uint16_t v[4];
      for (int c = 0; c < 4; ++c)
        v[c] = floatToHalf(in[c]);
      std::memcpy(p, v, sizeof v);
    }
    break;
  case PixelFormat::RGBA32_FLOAT:
    std::memcpy(p, in, static_cast<size_t>(n) * 16);
    break;
  }
}

// RGBA8 display copy of `region` (already bounds-checked by the caller).
inline std::optional<ImageBuffer>
displayRegion(const ImageBuffer &src, const ImageRect &r,
              const DisplaySettings &settings) {
  auto out = ImageBuffer::create(r.width, r.height, PixelFormat::RGBA8_UNORM);
  if (!out || out->empty())
    return out;
  const size_t bpp = bytesPerPixel(src.format);

  if (src.format == PixelFormat::RGBA8_UNORM) {
    for (uint32_t y = 0; y < r.height; ++y)
      std::memcpy(out->pixels.data() + static_cast<size_t>(y) * out->rowStride,
                  src.pixels.data() +
                      static_cast<size_t>(r.y + y) * src.rowStride +
                      static_cast<size_t>(r.x) * bpp,
                  static_cast<size_t>(r.width) * 4);
    return out;
  }
  if (src.format == PixelFormat::RGBA16_UNORM) {
    for (uint32_t y = 0; y < r.height; ++y) {
      const std::byte *s = src.pixels.data() +
                           static_cast<size_t>(r.y + y) * src.rowStride +
                           static_cast<size_t>(r.x) * bpp;
      uint8_t *d = reinterpret_cast<uint8_t *>(out->pixels.data()) +
                   static_cast<size_t>(y) * out->rowStride;
      for (size_t i = 0; i < static_cast<size_t>(r.width) * 4; ++i) {
        uint16_t v;
        std::memcpy(&v, s + i * 2, 2);
        d[i] = static_cast<uint8_t>((v + 128u) / 257u);
      }
    }
    return out;
  }

  // Float sources (linear light): exposure, clamp mode, sRGB, quantise.
  float ev = settings.exposureEv;
  if (!std::isfinite(ev))
    ev = 0.0f;
  const float gain = std::exp2(std::clamp(ev, -32.0f, 32.0f));
  const bool keepHue = settings.clamp == ClampMode::PreserveHue;
  const float *tab = srgbEncodeTable();
  float buf[kChunk * 4];

  for (uint32_t y = 0; y < r.height; ++y) {
    uint8_t *d = reinterpret_cast<uint8_t *>(out->pixels.data()) +
                 static_cast<size_t>(y) * out->rowStride;
    for (uint32_t x0 = 0; x0 < r.width; x0 += kChunk) {
      const uint32_t n = std::min(kChunk, r.width - x0);
      loadLinear(src, r.y + y, r.x + x0, n, buf);
      for (uint32_t i = 0; i < n; ++i) {
        const float *px = buf + static_cast<size_t>(i) * 4;
        float rgb[3];
        for (int c = 0; c < 3; ++c) {
          const float v = px[c] * gain;
          rgb[c] = (v != v) ? 0.0f : v; // NaN -> 0
        }
        if (keepHue) {
          const float m = std::max({rgb[0], rgb[1], rgb[2]});
          if (std::isinf(m)) {
            for (float &c : rgb) // only the infinite channels count
              c = std::isinf(c) && c > 0.0f ? 1.0f : 0.0f;
          } else if (m > 1.0f) {
            const float inv = 1.0f / m;
            for (float &c : rgb)
              c *= inv;
          }
        }
        uint8_t *o = d + static_cast<size_t>(x0 + i) * 4;
        o[0] = quantize8(encodeFast(tab, clamp01(rgb[0])));
        o[1] = quantize8(encodeFast(tab, clamp01(rgb[1])));
        o[2] = quantize8(encodeFast(tab, clamp01(rgb[2])));
        o[3] = quantize8(px[3]);
      }
    }
  }
  return out;
}

} // namespace
} // namespace detail
} // namespace liteui_image

namespace liteui_image {
bool convertImage(const ImageBuffer &src, ImageBuffer &dst) {
  if (!src.valid() || !isStorageSupported(src.format) ||
      !isStorageSupported(dst.format))
    return false;
  const PixelFormat to = dst.format;
  if (&src == &dst)
    return true; // dst.format == src.format here: nothing to do

  auto out = ImageBuffer::create(src.width, src.height, to);
  if (!out)
    return false;
  if (out->empty()) {
    dst = std::move(*out);
    return true;
  }

  const bool rescale =
      src.format != to && detail::isUnorm(src.format) && detail::isUnorm(to);
  // `out` was created packed (stride 0), so its stride is one minimal row.
  const size_t rowBytes = out->rowStride;
  float buf[detail::kChunk * 4];
  for (uint32_t y = 0; y < src.height; ++y) {
    const std::byte *s =
        src.pixels.data() + static_cast<size_t>(y) * src.rowStride;
    std::byte *d = out->pixels.data() + static_cast<size_t>(y) * out->rowStride;
    if (src.format == to) {
      std::memcpy(d, s, rowBytes);
    } else if (rescale) {
      const size_t count = static_cast<size_t>(src.width) * 4;
      if (to == PixelFormat::RGBA16_UNORM) // 8 -> 16: exact x257
      {
        for (size_t i = 0; i < count; ++i) {
          const auto v =
              static_cast<uint16_t>(static_cast<uint8_t>(s[i]) * 257u);
          std::memcpy(d + i * 2, &v, 2);
        }
      } else // 16 -> 8: round to nearest
      {
        for (size_t i = 0; i < count; ++i) {
          uint16_t v;
          std::memcpy(&v, s + i * 2, 2);
          d[i] = static_cast<std::byte>((v + 128u) / 257u);
        }
      }
    } else {
      for (uint32_t x0 = 0; x0 < src.width; x0 += detail::kChunk) {
        const uint32_t n = std::min(detail::kChunk, src.width - x0);
        detail::loadLinear(src, y, x0, n, buf);
        detail::storeLinear(*out, y, x0, n, buf);
      }
    }
  }
  dst = std::move(*out);
  return true;
}

std::optional<ImageBuffer> makeDisplayImage(const ImageBuffer &src,
                                            const DisplaySettings &settings,
                                            const ImageRect &region) {
  if (!src.valid())
    return std::nullopt;
  if (region.x > src.width || region.width > src.width - region.x ||
      region.y > src.height || region.height > src.height - region.y)
    return std::nullopt;
  return detail::displayRegion(src, region, settings);
}

std::optional<ImageBuffer> makeDisplayImage(const ImageBuffer &src,
                                            const DisplaySettings &settings) {
  return makeDisplayImage(src, settings,
                          ImageRect{0, 0, src.width, src.height});
}

std::optional<ImageBuffer> downscaleImage(const ImageBuffer &src,
                                          uint32_t factor) {
  if (!src.valid() || factor == 0)
    return std::nullopt;
  if (src.empty() || factor == 1) {
    ImageBuffer out;
    out.format = src.format;
    if (!convertImage(src, out))
      return std::nullopt;
    return out;
  }
  const auto nw =
      static_cast<uint32_t>((uint64_t{src.width} + factor - 1) / factor);
  const auto nh =
      static_cast<uint32_t>((uint64_t{src.height} + factor - 1) / factor);
  auto out = ImageBuffer::create(nw, nh, src.format);
  if (!out)
    return std::nullopt;

  std::vector<double> acc(static_cast<size_t>(nw) * 4);
  std::vector<float> outRow(static_cast<size_t>(nw) * 4);
  float buf[detail::kChunk * 4];
  for (uint32_t oy = 0; oy < nh; ++oy) {
    std::ranges::fill(acc, 0.0);
    const uint32_t sy0 = oy * factor;
    const auto sy1 = static_cast<uint32_t>(
        std::min<uint64_t>(src.height, uint64_t{sy0} + factor));
    for (uint32_t sy = sy0; sy < sy1; ++sy)
      for (uint32_t x0 = 0; x0 < src.width; x0 += detail::kChunk) {
        const uint32_t n = std::min(detail::kChunk, src.width - x0);
        detail::loadLinear(src, sy, x0, n, buf);
        for (uint32_t i = 0; i < n; ++i) {
          const float *px = buf + static_cast<size_t>(i) * 4;
          double *a = acc.data() + static_cast<size_t>((x0 + i) / factor) * 4;
          const double w = px[3]; // alpha weights colour
          a[0] += px[0] * w;
          a[1] += px[1] * w;
          a[2] += px[2] * w;
          a[3] += w;
        }
      }
    for (uint32_t ox = 0; ox < nw; ++ox) {
      const uint64_t cols =
          std::min<uint64_t>(src.width, uint64_t{ox} * factor + factor) -
          uint64_t{ox} * factor;
      const double count = static_cast<double>(cols * (sy1 - sy0));
      const double *a = acc.data() + static_cast<size_t>(ox) * 4;
      float *o = outRow.data() + static_cast<size_t>(ox) * 4;
      for (int c = 0; c < 3; ++c)
        o[c] = a[3] > 0.0 ? static_cast<float>(a[c] / a[3]) : 0.0f;
      o[3] = static_cast<float>(a[3] / count);
    }
    for (uint32_t x0 = 0; x0 < nw; x0 += detail::kChunk)
      detail::storeLinear(*out, oy, x0, std::min(detail::kChunk, nw - x0),
                          outRow.data() + static_cast<size_t>(x0) * 4);
  }
  return out;
}

std::optional<CanvasImage> toCanvasImage(const ImageBuffer &src) {
  return toCanvasImage(src, DisplaySettings{});
}

std::optional<CanvasImage> toCanvasImage(const ImageBuffer &src,
                                         const DisplaySettings &settings) {
  constexpr auto kMaxDim =
      static_cast<uint32_t>(std::numeric_limits<int>::max());
  if (src.width > kMaxDim || src.height > kMaxDim)
    return std::nullopt;
  auto disp = makeDisplayImage(src, settings);
  if (!disp)
    return std::nullopt;
  ImageBuffer &rgba8 = *disp;
  CanvasImage img;
  img.width = static_cast<int>(rgba8.width);
  img.height = static_cast<int>(rgba8.height);
  img.pixels.resize(rgba8.pixels.size());
  if (!rgba8.pixels.empty())
    std::memcpy(img.pixels.data(), rgba8.pixels.data(), rgba8.pixels.size());
  return img;
}
} // namespace liteui_image
