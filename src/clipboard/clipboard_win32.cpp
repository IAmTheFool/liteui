// src/clipboard/clipboard_win32.cpp

// Clipboard: Windows backend (CF_UNICODETEXT / CF_DIB / registered PNG).

#include "clipboard/clipboard_internal.hpp"
#include "platform/win32_common.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/image_codec.hpp"

namespace liteui_clipboard {
namespace detail {
namespace {// Another process can briefly hold the clipboard open; a few short
// retries avoids spurious failures without ever blocking noticeably.
inline bool openClipboardRetry() {
  for (int i = 0; i < 5; ++i) {
    if (OpenClipboard(nullptr))
      return true;
    Sleep(10);
  }
  return false;
}

} // namespace
} // namespace detail
} // namespace liteui_clipboard

namespace liteui_clipboard {
bool setText(const std::string &utf8) {
  // Windows apps (Notepad, Word, browsers) expect CRLF line endings.
  std::string crlf = toCRLF(utf8);
  int wlen = MultiByteToWideChar(CP_UTF8, 0, crlf.c_str(), -1, nullptr, 0);
  if (wlen <= 0)
    return false;
  if (!detail::openClipboardRetry())
    return false;
  EmptyClipboard();
  HGLOBAL hMem =
      GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(wlen) * sizeof(wchar_t));
  if (!hMem) {
    CloseClipboard();
    return false;
  }
  wchar_t *dst = static_cast<wchar_t *>(GlobalLock(hMem));
  if (!dst) {
    GlobalFree(hMem);
    CloseClipboard();
    return false;
  }
  MultiByteToWideChar(CP_UTF8, 0, crlf.c_str(), -1, dst, wlen);
  GlobalUnlock(hMem);
  if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
    GlobalFree(hMem); // clipboard did NOT take ownership on failure
    CloseClipboard();
    return false;
  }
  CloseClipboard(); // on success the clipboard owns hMem
  return true;
}

std::optional<std::string> getText() {
  if (!detail::openClipboardRetry())
    return std::nullopt;
  std::string result;
  if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
      const wchar_t *w = static_cast<const wchar_t *>(GlobalLock(h));
      if (w) {
        int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr,
                                      nullptr);
        if (len > 1) {
          result.assign(static_cast<size_t>(len - 1), '\0');
          WideCharToMultiByte(CP_UTF8, 0, w, -1, result.data(), len, nullptr,
                              nullptr);
        }
        GlobalUnlock(h);
      }
    }
  }
  CloseClipboard();
  return result;
}

// ---- Windows image clipboard ----------------------------------------------
// Write: registered "PNG" first (most apps, incl. browsers and Office, prefer
// it because it keeps alpha), then CF_DIBV5. Formats are listed in the order
// they were set, so the best one goes first. Windows synthesizes CF_DIB and
// CF_BITMAP from CF_DIBV5.
// Read: "PNG", then CF_DIBV5, then CF_DIB; the next is tried when one is
// absent or can't be decoded. The clipboard is held only while bytes are
// copied out; decoding happens after it is closed, so a slow decode never
// blocks other apps.
} // namespace liteui_clipboard

namespace liteui_clipboard {
namespace detail {
namespace {
inline UINT pngClipboardFormat() {
  static const UINT f = RegisterClipboardFormatW(L"PNG");
  return f; // 0 if registration failed
}

// Hands `bytes` to the clipboard as format `fmt`. Must be called with the
// clipboard open. On success the clipboard owns the memory.
inline bool setClipboardBytes(UINT fmt, const std::vector<uint8_t> &bytes) {
  if (!fmt || bytes.empty())
    return false;
  HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
  if (!h)
    return false;
  void *dst = GlobalLock(h);
  if (!dst) {
    GlobalFree(h);
    return false;
  }
  std::memcpy(dst, bytes.data(), bytes.size());
  GlobalUnlock(h);
  if (!SetClipboardData(fmt, h)) {
    GlobalFree(h); // not taken: still ours
    return false;
  }
  return true;
}

// Copies format `fmt` out of the clipboard (opens and closes it). False if
// the format is absent, empty, over kMaxImageBytes, or the clipboard is busy.
inline bool readClipboardBytes(UINT fmt, std::vector<uint8_t> &out,
                               bool *openFailed = nullptr) {
  out.clear();
  if (!fmt || !IsClipboardFormatAvailable(fmt))
    return false;
  if (!openClipboardRetry()) {
    if (openFailed)
      *openFailed = true; // locked by another process, not "no such format"
    return false;
  }
  bool ok = false;
  if (HANDLE h = GetClipboardData(fmt)) {
    const SIZE_T n = GlobalSize(h);
    if (n > 0 && n <= kMaxImageBytes) {
      if (const void *p = GlobalLock(h)) {
        const auto *b = static_cast<const uint8_t *>(p);
        out.assign(b, b + n);
        GlobalUnlock(h);
        ok = true;
      }
    }
  }
  CloseClipboard();
  return ok;
}

} // namespace

bool osImageSupported() { return true; }

ClipStatus osWriteImage(const CanvasImage &img) {
  // Encode BEFORE opening the clipboard: the encode is the slow part.
  std::vector<uint8_t> png, dib;
  const bool havePng = encodeClipboardPng(img, png);
  const bool haveDib = buildDibV5(img, dib);
  if (!havePng && !haveDib)
    return ClipStatus::Error;
  if (!openClipboardRetry())
    return ClipStatus::Unreachable;
  EmptyClipboard();
  bool ok = false;
  if (havePng)
    ok = setClipboardBytes(pngClipboardFormat(), png) || ok;
  if (haveDib)
    ok = setClipboardBytes(CF_DIBV5, dib) || ok;
  CloseClipboard();
  return ok ? ClipStatus::Ok : ClipStatus::Error;
}

ClipStatus osReadImage(CanvasImage &out) {
  out = CanvasImage();
  const UINT pngFmt = pngClipboardFormat();
  bool anyOffered = false, couldNotOpen = false;
  std::vector<uint8_t> bytes;

  if (pngFmt && IsClipboardFormatAvailable(pngFmt)) {
    anyOffered = true;
    if (readClipboardBytes(pngFmt, bytes, &couldNotOpen) &&
        hasPngSignature(bytes))
      if (auto img = liteui_image::decodeMemory(bytes.data(), bytes.size())) {
        out = std::move(*img);
        return ClipStatus::Ok;
      }
  }
  for (UINT fmt : {static_cast<UINT>(CF_DIBV5), static_cast<UINT>(CF_DIB)}) {
    if (!IsClipboardFormatAvailable(fmt))
      continue;
    anyOffered = true;
    if (readClipboardBytes(fmt, bytes, &couldNotOpen) &&
        parseDib(bytes.data(), bytes.size(), out))
      return ClipStatus::Ok;
  }
  if (!anyOffered)
    return ClipStatus::None;
  return couldNotOpen ? ClipStatus::Unreachable : ClipStatus::Error;
}

ClipStatus osHasImage() {
  const UINT pngFmt = pngClipboardFormat();
  if ((pngFmt && IsClipboardFormatAvailable(pngFmt)) ||
      IsClipboardFormatAvailable(CF_DIBV5) || IsClipboardFormatAvailable(CF_DIB))
    return ClipStatus::Ok;
  return ClipStatus::None;
}
} // namespace detail
} // namespace liteui_clipboard
