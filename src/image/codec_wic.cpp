// src/image/codec_wic.cpp

// Image files <-> ImageBuffer: WIC backend.

#include "image/codec_internal.hpp"
#include "platform/win32_common.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_codec.hpp"
#include "liteui/gfx/pixel_format.hpp"

namespace liteui_image {
namespace codec_detail {
namespace {// Minimal owning COM pointer (no ATL / WRL dependency).
template <class T> struct ComRef {
  T *p = nullptr;
  ComRef() = default;
  ComRef(const ComRef &) = delete;
  ComRef &operator=(const ComRef &) = delete;
  ~ComRef() { reset(); }
  void reset() {
    if (p) {
      p->Release();
      p = nullptr;
    }
  }
  T **put() {
    reset();
    return &p;
  }
  T *get() const { return p; }
  T *operator->() const { return p; }
  explicit operator bool() const { return p != nullptr; }
};

// CoInitialize for the scope. S_OK and S_FALSE both need a matching
// CoUninitialize; RPC_E_CHANGED_MODE (the host chose another apartment
// model) is tolerated and needs none.
struct WicCom {
  HRESULT hr;
  WicCom() : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
  ~WicCom() {
    if (SUCCEEDED(hr))
      CoUninitialize();
  }
  WicCom(const WicCom &) = delete;
  WicCom &operator=(const WicCom &) = delete;
};

inline bool wicFactory(ComRef<IWICImagingFactory> &f, std::string *err) {
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put()));
  if (FAILED(hr)) {
    if (err)
      *err = "WIC: CoCreateInstance failed";
    return false;
  }
  return true;
}

} // namespace

bool decodeBackendInto(const uint8_t *data, size_t size,
                              const ImageInfo &info, bool to8bit,
                              const ImageAllocFn &alloc, std::string *err) {
  auto fail = [&](const char *msg) {
    if (err)
      *err = msg;
    return false;
  };
  if (size > 0xFFFFFFFFull)
    return fail("WIC: buffer too large");
  const bool wide = info.bufferFormat() == PixelFormat::RGBA16_UNORM;
  const bool narrow = wide && to8bit;
  const PixelFormat outFmt =
      (wide && !narrow) ? PixelFormat::RGBA16_UNORM : PixelFormat::RGBA8_UNORM;
  const uint64_t outRow = static_cast<uint64_t>(info.width) * bytesPerPixel(outFmt);
  const uint64_t outBytes = outRow * info.height;
  if (outRow > 0xFFFFFFFFull || outBytes > std::numeric_limits<size_t>::max())
    return fail("WIC: image too large");
  // The one-shot copy hands WIC a UINT byte count; the banded narrowing path
  // has no such limit (each band is small).
  if (!narrow && outBytes > 0xFFFFFFFFull)
    return fail("WIC: image too large");

  WicCom com;
  ComRef<IWICImagingFactory> factory;
  if (!wicFactory(factory, err))
    return false;
  // InitializeFromMemory wraps the buffer in place: `data` only has to
  // outlive this call, which it does (decoding is synchronous).
  ComRef<IWICStream> stream;
  if (FAILED(factory->CreateStream(stream.put())) ||
      FAILED(stream->InitializeFromMemory(const_cast<BYTE *>(data),
                                          static_cast<DWORD>(size))))
    return fail("WIC: InitializeFromMemory failed");
  ComRef<IWICBitmapDecoder> decoder;
  if (FAILED(factory->CreateDecoderFromStream(stream.get(), nullptr,
                                              WICDecodeMetadataCacheOnDemand,
                                              decoder.put())))
    return fail("WIC: failed to decode buffer (unrecognized format?)");
  ComRef<IWICBitmapFrameDecode> frame;
  if (FAILED(decoder->GetFrame(0, frame.put())))
    return fail("WIC: file has no image frame");

  // A 16-bit gray PNG: WIC's converter does not return the exact 16-bit values
  // when widening 16bppGray to 64bppRGBA (every other 16-bit layout converts
  // exactly). Read the gray plane in its native format and replicate it into
  // RGB by hand instead.
  WICPixelFormatGUID native = {};
  const bool gray16 = wide && SUCCEEDED(frame->GetPixelFormat(&native)) &&
                      IsEqualGUID(native, GUID_WICPixelFormat16bppGray);
  ComRef<IWICFormatConverter> conv;
  IWICBitmapSource *src = frame.get();
  if (!gray16) {
    if (FAILED(factory->CreateFormatConverter(conv.put())) ||
        FAILED(conv->Initialize(
            frame.get(),
            wide ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
      return fail("WIC: decode/convert failed");
    src = conv.get();
  }
  UINT w = 0, h = 0;
  if (FAILED(src->GetSize(&w, &h)) || w != info.width || h != info.height)
    return fail("WIC: decoded size differs from the file header");

  // Everything that can refuse the file has run: only now ask for the memory.
  std::byte *dst = nullptr;
  try {
    dst = alloc(info.width, info.height, outFmt);
  } catch (const std::exception &) {
    dst = nullptr;
  }
  if (!dst)
    return fail("out of memory");

  if (!narrow && !gray16) {
    if (FAILED(src->CopyPixels(nullptr, static_cast<UINT>(outRow),
                               static_cast<UINT>(outBytes),
                               reinterpret_cast<BYTE *>(dst))))
      return fail("WIC: CopyPixels failed");
    return true;
  }

  // Banded path: gray16 (replicate into RGB) and/or narrowing to 8 bits.
  const size_t srcSamples = gray16 ? 1 : 4;
  const size_t srcRow = static_cast<size_t>(w) * srcSamples * 2;
  constexpr size_t kBandBytes = size_t(1) << 20;
  const UINT bandRows = static_cast<UINT>(
      std::clamp<size_t>(kBandBytes / srcRow, 1, std::max<UINT>(h, 1)));
  std::vector<uint16_t> band(static_cast<size_t>(bandRows) * w * srcSamples);
  auto narrow8 = [](uint16_t v) {
    return static_cast<uint8_t>((v + 128u) / 257u);
  };
  for (UINT y0 = 0; y0 < h; y0 += bandRows) {
    const UINT n = std::min(bandRows, h - y0);
    const WICRect rc = {0, static_cast<INT>(y0), static_cast<INT>(w),
                        static_cast<INT>(n)};
    if (FAILED(src->CopyPixels(&rc, static_cast<UINT>(srcRow),
                               static_cast<UINT>(srcRow * n),
                               reinterpret_cast<BYTE *>(band.data()))))
      return fail("WIC: CopyPixels failed");
    for (UINT r = 0; r < n; ++r) {
      const uint16_t *s = &band[static_cast<size_t>(r) * w * srcSamples];
      std::byte *d = dst + static_cast<size_t>(y0 + r) * static_cast<size_t>(outRow);
      if (narrow && !gray16) {
        uint8_t *d8 = reinterpret_cast<uint8_t *>(d);
        for (size_t i = 0, e = static_cast<size_t>(w) * 4; i < e; ++i)
          d8[i] = narrow8(s[i]);
      } else if (narrow) { // gray16 -> RGBA8
        uint8_t *d8 = reinterpret_cast<uint8_t *>(d);
        for (UINT x = 0; x < w; ++x) {
          const uint8_t g = narrow8(s[x]);
          d8[x * 4 + 0] = d8[x * 4 + 1] = d8[x * 4 + 2] = g;
          d8[x * 4 + 3] = 0xFF;
        }
      } else { // gray16 -> RGBA16
        for (UINT x = 0; x < w; ++x) {
          const uint16_t px[4] = {s[x], s[x], s[x], 0xFFFF};
          std::memcpy(d + static_cast<size_t>(x) * 8, px, 8);
        }
      }
    }
  }
  return true;
}

namespace {

// Encodes `bmp` (pixel layout srcFmt) with the given container encoder into
// memory, writing it as pixel format dstFmt (a converter is inserted when
// they differ, e.g. RGBA -> BGR, which also drops the alpha). jpegQuality is
// 0..1 for WIC's ImageQuality property, negative for PNG; jpegSubsampling is a
// WICJpegYCrCbSubsampling value, 0 to leave WIC's default. The properties are
// best effort: an encoder that rejects one is not an error.
inline bool wicEncodeBitmap(IWICImagingFactory *factory, const GUID &container,
                            IWICBitmap *bmp, UINT width, UINT height,
                            const GUID &srcFmt, const GUID &dstFmt,
                            float jpegQuality, int jpegSubsampling,
                            std::vector<uint8_t> &out, std::string *err) {
  auto fail = [&](const char *msg) {
    if (err)
      *err = msg;
    return false;
  };
  ComRef<IStream> stream;
  if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.put())))
    return fail("WIC: CreateStreamOnHGlobal failed");
  ComRef<IWICBitmapEncoder> enc;
  if (FAILED(factory->CreateEncoder(container, nullptr, enc.put())) ||
      FAILED(enc->Initialize(stream.get(), WICBitmapEncoderNoCache)))
    return fail("WIC: could not create the encoder");
  ComRef<IWICBitmapFrameEncode> frame;
  ComRef<IPropertyBag2> props;
  if (FAILED(enc->CreateNewFrame(frame.put(), props.put())))
    return fail("WIC: CreateNewFrame failed");
  if (props && jpegQuality >= 0.0f) {
    PROPBAG2 opt;
    ZeroMemory(&opt, sizeof opt);
    opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
    VARIANT v;
    ZeroMemory(&v, sizeof v);
    v.vt = VT_R4;
    v.fltVal = jpegQuality;
    props->Write(1, &opt, &v);
  }
  if (props && jpegSubsampling != 0) {
    PROPBAG2 opt;
    ZeroMemory(&opt, sizeof opt);
    opt.pstrName = const_cast<LPOLESTR>(L"JpegYCrCbSubsampling");
    VARIANT v;
    ZeroMemory(&v, sizeof v);
    v.vt = VT_UI1;
    v.bVal = static_cast<BYTE>(jpegSubsampling);
    props->Write(1, &opt, &v);
  }
  if (FAILED(frame->Initialize(props.get())) ||
      FAILED(frame->SetSize(width, height)))
    return fail("WIC: frame setup failed");
  WICPixelFormatGUID pf = dstFmt;
  if (FAILED(frame->SetPixelFormat(&pf)))
    return fail("WIC: SetPixelFormat failed");
  IWICBitmapSource *source = bmp;
  ComRef<IWICFormatConverter> conv;
  if (!IsEqualGUID(pf, srcFmt)) {
    if (FAILED(factory->CreateFormatConverter(conv.put())) ||
        FAILED(conv->Initialize(bmp, pf, WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeCustom)))
      return fail("WIC: pixel format conversion failed");
    source = conv.get();
  }
  if (FAILED(frame->WriteSource(source, nullptr)) || FAILED(frame->Commit()) ||
      FAILED(enc->Commit()))
    return fail("WIC: encoding failed");

  STATSTG st;
  ZeroMemory(&st, sizeof st);
  if (FAILED(stream->Stat(&st, STATFLAG_NONAME)))
    return fail("WIC: could not size the output");
  const ULONGLONG n = st.cbSize.QuadPart;
  LARGE_INTEGER zero;
  zero.QuadPart = 0;
  if (n == 0 || n > 0xFFFFFFFFull ||
      FAILED(stream->Seek(zero, STREAM_SEEK_SET, nullptr)))
    return fail("WIC: encoder produced no data");
  out.resize(static_cast<size_t>(n));
  ULONG got = 0;
  if (FAILED(stream->Read(out.data(), static_cast<ULONG>(n), &got)) || got != n)
    return fail("WIC: could not read back the output");
  return true;
}

} // namespace

bool encodePngBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                             const PngEncodeOptions &opt, std::string *err) {
  const bool wide = img.format == PixelFormat::RGBA16_UNORM;
  const bool rgb = opt.dropOpaqueAlpha && isOpaque(img);
  const GUID &src =
      wide ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppRGBA;
  const GUID &dst =
      wide ? (rgb ? GUID_WICPixelFormat48bppRGB : GUID_WICPixelFormat64bppRGBA)
           : (rgb ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA);
  if (img.pixels.size() > 0xFFFFFFFFull) {
    if (err)
      *err = "WIC: image too large";
    return false;
  }
  WicCom com;
  ComRef<IWICImagingFactory> factory;
  if (!wicFactory(factory, err))
    return false;
  ComRef<IWICBitmap> bmp; // copies the pixels
  if (FAILED(factory->CreateBitmapFromMemory(
          img.width, img.height, src, static_cast<UINT>(img.rowStride),
          static_cast<UINT>(img.pixels.size()),
          const_cast<BYTE *>(reinterpret_cast<const BYTE *>(img.pixels.data())),
          bmp.put()))) {
    if (err)
      *err = "WIC: CreateBitmapFromMemory failed";
    return false;
  }
  return wicEncodeBitmap(factory.get(), GUID_ContainerFormatPng, bmp.get(),
                         img.width, img.height, src, dst, -1.0f, 0, out, err);
}

bool encodeJpegBackend(std::vector<uint8_t> &out, const ImageBuffer &img,
                              const JpegEncodeOptions &opt, std::string *err) {
  auto fail = [&](const char *msg) {
    if (err)
      *err = msg;
    return false;
  };
  WicCom com;
  ComRef<IWICImagingFactory> factory;
  if (!wicFactory(factory, err))
    return false;
  ComRef<IWICBitmap> bmp;
  if (FAILED(factory->CreateBitmap(img.width, img.height,
                                   GUID_WICPixelFormat24bppBGR,
                                   WICBitmapCacheOnLoad, bmp.put())))
    return fail("WIC: CreateBitmap failed");
  {
    WICRect rc = {0, 0, static_cast<INT>(img.width),
                  static_cast<INT>(img.height)};
    ComRef<IWICBitmapLock>
        lock; // released at the end of this block, before encoding
    if (FAILED(bmp->Lock(&rc, WICBitmapLockWrite, lock.put())))
      return fail("WIC: could not lock the bitmap");
    UINT stride = 0, size = 0;
    BYTE *dst = nullptr;
    if (FAILED(lock->GetStride(&stride)) ||
        FAILED(lock->GetDataPointer(&size, &dst)) || !dst)
      return fail("WIC: could not address the bitmap");
    for (uint32_t y = 0; y < img.height; ++y)
      packRowRgb(reinterpret_cast<const uint8_t *>(img.row(y)), img.width,
                 opt.alpha == JpegAlpha::FlattenOverWhite, /*bgr=*/true,
                 dst + static_cast<size_t>(y) * stride);
  }
  return wicEncodeBitmap(factory.get(), GUID_ContainerFormatJpeg, bmp.get(),
                         img.width, img.height, GUID_WICPixelFormat24bppBGR,
                         GUID_WICPixelFormat24bppBGR,
                         static_cast<float>(opt.quality) / 100.0f,
                         wantFullChroma(opt) ? WICJpegYCrCbSubsampling444
                                             : WICJpegYCrCbSubsampling420,
                         out, err);
}
} // namespace codec_detail
} // namespace liteui_image
