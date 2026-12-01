// src/clipboard/clipboard_tools_linux.cpp

// Clipboard: Linux backend that shells out to wl-copy / xclip / xsel.

#include "clipboard/clipboard_internal.hpp"
#include "platform/linux_common.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/image_codec.hpp"

namespace liteui_clipboard {
namespace detail {
bool commandExists(const char *name) {
  std::string check = std::string("command -v ") + name + " >/dev/null 2>&1";
  return std::system(check.c_str()) == 0;
}

namespace {

inline bool envSet(const char *name) {
  const char *v = std::getenv(name);
  return v && *v;
}

} // namespace

const Tools &tools() {
  static const Tools t = [] {
    Tools r;
    if (envSet("WAYLAND_DISPLAY") && commandExists("wl-copy") &&
        commandExists("wl-paste")) {
      r.copyCmd = "wl-copy";
      // "--type text" makes wl-paste refuse non-text contents (an image)
      // instead of dumping binary data into the editor.
      r.pasteCmd = "wl-paste --no-newline --type text";
      r.imageCopyCmd = "wl-copy --type image/png";
      r.imagePasteCmd = "wl-paste --type image/png";
      r.imageListCmd = "wl-paste --list-types";
    } else if (envSet("DISPLAY") && commandExists("xclip")) {
      r.copyCmd = "xclip -selection clipboard";
      r.pasteCmd = "xclip -selection clipboard -o";
      r.imageCopyCmd = "xclip -selection clipboard -t image/png";
      r.imagePasteCmd = "xclip -selection clipboard -t image/png -o";
      r.imageListCmd = "xclip -selection clipboard -t TARGETS -o";
    } else if (envSet("DISPLAY") && commandExists("xsel")) {
      r.copyCmd = "xsel --clipboard --input";
      r.pasteCmd = "xsel --clipboard --output";
      // xsel is text-only: image commands stay empty => "unsupported".
    }
    return r;
  }();
  return t;
}

namespace {

// True when a tool process exited normally with status 0. pclose() returns
// the wait status, or -1 on error.
inline bool exitedOk(int status) {
  return status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Runs `cmd`, collecting stdout (binary-safe) into `out`. `limit` caps the
// bytes kept; exceeding it sets `tooBig`. Returns the pclose status, or -1 if
// the process couldn't be started.
inline int runCapture(const std::string &cmd, std::vector<uint8_t> &out,
                      size_t limit, bool &tooBig) {
  out.clear();
  tooBig = false;
  FILE *pipe = popen((cmd + " 2>/dev/null").c_str(), "r");
  if (!pipe)
    return -1;
  uint8_t buf[16384];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), pipe)) > 0) {
    if (out.size() + n > limit) {
      tooBig = true;
      break; // pclose below closes our end; the tool gets EPIPE and stops
    }
    out.insert(out.end(), buf, buf + n);
  }
  return pclose(pipe);
}

} // namespace

NativeClipboard *&nativeClipboard() {
  static NativeClipboard *p = nullptr;
  return p;
}

bool osImageSupported() {
  const NativeClipboard *nc = nativeClipboard();
  return (nc && nc->available()) || !tools().imageCopyCmd.empty();
}

namespace {

// Pipes PNG bytes into the tool's stdin. wl-copy / xclip read all of stdin,
// then fork to keep serving the selection, so pclose returns promptly. A
// non-zero exit status is reported as Error.
inline ClipStatus osWritePng(const std::vector<uint8_t> &png) {
  const Tools &t = tools();
  if (t.imageCopyCmd.empty())
    return ClipStatus::Unsupported;
  SigPipeGuard guard;
  FILE *pipe = popen((t.imageCopyCmd + " 2>/dev/null").c_str(), "w");
  if (!pipe)
    return ClipStatus::Unreachable;
  bool wrote = std::fwrite(png.data(), 1, png.size(), pipe) == png.size();
  wrote = (std::fflush(pipe) == 0) && wrote;
  int status = pclose(pipe);
  return (wrote && exitedOk(status)) ? ClipStatus::Ok : ClipStatus::Error;
}

// Reads the clipboard's image/png. The tools exit non-zero when the type is
// not on offer, which is reported as None; popen failure, an oversized
// payload, or bytes that don't start with the PNG signature are Errors.
inline ClipStatus osReadPng(std::vector<uint8_t> &png) {
  png.clear();
  const Tools &t = tools();
  if (t.imagePasteCmd.empty())
    return ClipStatus::Unsupported;
  bool tooBig = false;
  int status = runCapture(t.imagePasteCmd, png, kMaxImageBytes, tooBig);
  if (status == -1) { // the tool could not be started at all
    png.clear();
    return ClipStatus::Unreachable;
  }
  if (tooBig) {
    png.clear();
    return ClipStatus::Error;
  }
  if (!exitedOk(status) || png.empty()) {
    png.clear();
    return ClipStatus::None;
  }
  if (!hasPngSignature(png)) {
    png.clear();
    return ClipStatus::Error;
  }
  return ClipStatus::Ok;
}

// Asks the tool which types the clipboard offers and looks for an exact
// "image/png" line.
inline ClipStatus osHasPngTool() {
  const Tools &t = tools();
  if (t.imageListCmd.empty())
    return ClipStatus::Unsupported;
  std::vector<uint8_t> raw;
  bool tooBig = false;
  int status = runCapture(t.imageListCmd, raw, size_t(64) << 10, tooBig);
  if (status == -1)
    return ClipStatus::Unreachable;
  if (tooBig)
    return ClipStatus::Error;
  if (!exitedOk(status))
    return ClipStatus::None; // empty clipboard also lands here
  const std::string list(raw.begin(), raw.end());
  size_t pos = 0;
  while (pos <= list.size()) {
    size_t end = list.find('\n', pos);
    if (end == std::string::npos)
      end = list.size();
    std::string line = list.substr(pos, end - pos);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
      line.pop_back();
    if (line == "image/png")
      return ClipStatus::Ok;
    pos = end + 1;
  }
  return ClipStatus::None;
}

} // namespace

ClipStatus osHasImage() {
  NativeClipboard *nc = nativeClipboard();
  if (nc && nc->canRead())
    return nc->hasPng();
  return osHasPngTool();
}

ClipStatus osWriteImage(const CanvasImage &img) {
  NativeClipboard *nc = nativeClipboard();
  const bool native = nc && nc->canWrite();
  if (!native && tools().imageCopyCmd.empty())
    return ClipStatus::Unsupported;
  std::vector<uint8_t> png;
  if (!encodeClipboardPng(img, png))
    return ClipStatus::Error;
  if (native) {
    const ClipStatus st = nc->writePng(png);
    if (st != ClipStatus::Unsupported)
      return st;
  }
  return osWritePng(png); // Unsupported if there is no tool either
}

ClipStatus osReadImage(CanvasImage &out) {
  out = CanvasImage();
  std::vector<uint8_t> png;
  NativeClipboard *nc = nativeClipboard();
  const ClipStatus st =
      (nc && nc->canRead()) ? nc->readPng(png) : osReadPng(png);
  if (st != ClipStatus::Ok)
    return st;
  if (auto img = liteui_image::decodeMemory(png.data(), png.size())) {
    out = std::move(*img);
    return ClipStatus::Ok;
  }
  return ClipStatus::Error; // has the PNG signature but won't decode
}
} // namespace detail
} // namespace liteui_clipboard

namespace liteui_clipboard {
bool setText(const std::string &utf8) {
  // Native Wayland clipboard first (focused + recent input event); the tools
  // below are the fallback. See WlClipboard for the trade-offs.
  if (detail::NativeClipboard *nc = detail::nativeClipboard();
      nc && nc->canWrite() &&
      nc->writeText(utf8) == detail::ClipStatus::Ok)
    return true;
  const auto &t = detail::tools();
  if (t.copyCmd.empty())
    return false;
  FILE *pipe = popen((t.copyCmd + " 2>/dev/null").c_str(), "w");
  if (!pipe)
    return false;
  if (!utf8.empty())
    fwrite(utf8.data(), 1, utf8.size(), pipe);
  pclose(pipe); // wl-copy/xclip/xsel fork and detach to hold ownership,
                // so this returns promptly
  return true;
}

std::optional<std::string> getText() {
  // Native first. While focused the compositor's cached selection is
  // authoritative, so its answer is final: no text (or an unreadable source)
  // is "", not a reason to spawn a tool or use the fallback.
  if (detail::NativeClipboard *nc = detail::nativeClipboard();
      nc && nc->canRead()) {
    std::string text;
    return nc->readText(text) == detail::ClipStatus::Ok ? text : std::string();
  }
  const auto &t = detail::tools();
  if (t.pasteCmd.empty())
    return std::nullopt;
  FILE *pipe = popen((t.pasteCmd + " 2>/dev/null").c_str(), "r");
  if (!pipe)
    return std::nullopt;
  std::string result;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), pipe)) > 0)
    result.append(buf, n);
  pclose(pipe);
  return result;
}
} // namespace liteui_clipboard
