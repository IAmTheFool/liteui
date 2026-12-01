#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/widgets/image.hpp"
#include "liteui/widgets/text.hpp"
#include "core/drop.hpp"
#include "liteui/platform/clipboard.hpp"
#include "core/drop.hpp"

#if defined(_WIN32)
#include "platform/win32_common.hpp"
#else
#include "platform/linux_common.hpp"
#endif

namespace liteui_clipboard {
namespace detail {
// Outcome of one platform image-clipboard operation.
enum class ClipStatus {
  Ok,          // done / an image is present
  Unsupported, // this backend cannot carry images (no tool, xsel, not built)
  None,        // the clipboard works but holds no image
  Error,       // the backend failed, or the data was not what it claimed
  Unreachable  // the clipboard exists but could not be reached at all (a tool
               // that would not start, a Windows clipboard another process
               // holds open): the in-process fallback applies, like getText's
               // nullopt
};

// Upper bound on the PNG bytes we will write to or read from the clipboard.
// Stops a runaway/hostile selection owner from exhausting memory.
inline constexpr size_t kMaxImageBytes = size_t(256) << 20;
// Same idea for text read from a native Wayland selection.
inline constexpr size_t kMaxTextBytes = size_t(64) << 20;

// Whether a clipboard this process still owns at teardown is handed to an
// external tool so it outlives us (see WlClipboard::persist). Only Wayland's
// native path needs it; the setting exists on every platform.
bool &persistOnExit();

bool hasPngSignature(const std::vector<uint8_t> &b);

// True when `img` is a well-formed, non-empty RGBA8 image: positive size and
// pixels.size() == w*h*4 (checked without overflow).
bool validCanvasImage(const CanvasImage &img);

// CanvasImage -> PNG bytes. CanvasImage is RGBA8 straight-alpha, already what
// the encoder wants, so this is a plain copy into an ImageBuffer, no colour
// conversion. False if the image is malformed, encoding fails, or the result
// exceeds kMaxImageBytes.
bool encodeClipboardPng(const CanvasImage &img,
                               std::vector<uint8_t> &png);

// ---- DIB (device-independent bitmap) <-> CanvasImage ----------------------
// Plain byte-offset code with no Win32 types, so it is platform-neutral and
// unit-testable anywhere. Only Windows uses it. All fields are little-endian.
uint16_t dibGet16(const uint8_t *p);
uint32_t dibGet32(const uint8_t *p);
void dibPut16(uint8_t *p, uint16_t v);
void dibPut32(uint8_t *p, uint32_t v);

// Builds a packed CF_DIBV5 block: a 124-byte BITMAPV5HEADER followed by
// bottom-up 32-bit BGRA rows (BI_BITFIELDS, alpha mask 0xFF000000, sRGB).
// Alpha is STRAIGHT (not premultiplied). False if the image is malformed or
// the block would exceed kMaxImageBytes.
bool buildDibV5(const CanvasImage &img, std::vector<uint8_t> &out);

// Parses a packed DIB (the payload of CF_DIB or CF_DIBV5) into straight RGBA8.
// Supports 24-bit BI_RGB and 32-bit BI_RGB / BI_BITFIELDS / BI_ALPHABITFIELDS,
// bottom-up or top-down, with a BITMAPINFOHEADER or V4/V5 header. Anything
// else (palettised, 16-bit, RLE, JPEG/PNG-compressed, OS/2 core header) is
// refused, so the caller falls through to the next format.
//
// Alpha rules (a DIB cannot say whether alpha is premultiplied, so it is
// ALWAYS treated as straight; no un-premultiply is attempted because the two
// cases cannot be told apart reliably):
//   * 24-bit, or 32-bit BI_RGB with a plain header (CF_DIB): the 4th byte is
//     unused by the format and often 0, so the image is opaque.
//   * a non-zero alpha mask (bitfields, or a V4/V5 header's bV5AlphaMask):
//     alpha is read through it.
//   * a read alpha channel that is 0 in EVERY pixel is treated as "the source
//     did not fill alpha" and the image becomes opaque.
bool parseDib(const uint8_t *d, size_t size, CanvasImage &out);
} // namespace detail
} // namespace liteui_clipboard

#if defined(_WIN32)
namespace liteui_clipboard {
namespace detail {
bool osImageSupported();

ClipStatus osWriteImage(const CanvasImage &img);

ClipStatus osReadImage(CanvasImage &out);

ClipStatus osHasImage();
} // namespace detail
} // namespace liteui_clipboard
#endif // _WIN32

#if !defined(_WIN32)
namespace liteui_clipboard {
namespace detail {
bool commandExists(const char *name);

struct Tools {
  std::string copyCmd, pasteCmd; // both empty = no usable clipboard tool
  // PNG variants. All empty when the chosen tool can't do images (xsel).
  // listCmd prints the offered MIME types / targets, one per line.
  std::string imageCopyCmd, imagePasteCmd, imageListCmd;
};

// Detected once and cached. A tool only counts if its display server is
// actually present: wl-copy installed inside a headless container is
// useless, and treating it as "available" would suppress the fallback.
const Tools &tools();

// Writing to a tool that died early raises SIGPIPE, which would kill the
// whole app. Ignore it for the duration of one write and restore after.
struct SigPipeGuard {
  using Handler = void (*)(int);
  Handler prev;
  SigPipeGuard() : prev(std::signal(SIGPIPE, SIG_IGN)) {}
  ~SigPipeGuard() {
    if (prev != SIG_ERR)
      std::signal(SIGPIPE, prev);
  }
  SigPipeGuard(const SigPipeGuard &) = delete;
  SigPipeGuard &operator=(const SigPipeGuard &) = delete;
};

// The compositor's own clipboard (wl_data_device), implemented by WlClipboard
// below and owned by the window. When present and usable it is preferred over
// spawning wl-copy / wl-paste / xclip: no process per call, no extra
// dependency, and it works on compositors that offer no such tool. UI thread
// only. The window registers itself here and clears the pointer on teardown.
struct NativeClipboard {
  // A data device exists, so the native path can ever work.
  virtual bool available() const = 0;
  // The window has keyboard focus: the compositor only sends `selection`
  // events to the focused client, so the cached offer is trustworthy.
  virtual bool canRead() const = 0;
  // Focused AND holding a recent input serial, which set_selection requires.
  virtual bool canWrite() const = 0;
  virtual ClipStatus hasPng() = 0;
  virtual ClipStatus readPng(std::vector<uint8_t> &png) = 0;
  virtual ClipStatus writePng(const std::vector<uint8_t> &png) = 0;
  // UTF-8 text. readText: Ok = text in `utf8`; None = the clipboard holds no
  // text (or an empty string); Error = the source stalled / was unreadable.
  virtual ClipStatus readText(std::string &utf8) = 0;
  virtual ClipStatus writeText(const std::string &utf8) = 0;

protected:
  ~NativeClipboard() = default;
};
NativeClipboard *&nativeClipboard();

bool osImageSupported();

// Native first (when the window has focus / a fresh input serial), tools as
// the fallback. A native answer of "no image" is final: the cached selection
// is authoritative while focused, so we do not also spawn a tool to ask.
ClipStatus osHasImage();

ClipStatus osWriteImage(const CanvasImage &img);

ClipStatus osReadImage(CanvasImage &out);
} // namespace detail
} // namespace liteui_clipboard
#endif // !_WIN32

#if !defined(_WIN32)
namespace liteui_clipboard {
namespace detail {
// ---- Native Wayland clipboard (wl_data_device) ----------------------------
// Owned by the window; UI thread only. Uses only core wayland-client, so no
// extra protocol files are needed.
//
// Reading: the compositor announces the current selection as a wl_data_offer
// (data_offer + offer events, then `selection`). We cache its MIME list, so
// hasPng() costs nothing, and read it with a pipe: offer.receive(mime, fd).
// The compositor only sends `selection` to the keyboard-focused client, which
// is why reading is gated on focus (the caller falls back to the tools).
//
// Writing: create a wl_data_source offering image/png and set_selection it
// with a recent input serial. The source (and the PNG bytes) stay alive until
// the compositor reports `cancelled`, i.e. someone else took the clipboard.
// Each `send` request hands us a pipe; the bytes are written WITHOUT blocking
// the UI thread: as much as fits now, the rest from the window's poll() loop
// (appendPollFds / servicePolled). No threads.
//
// Drag-and-drop IN (files / text dropped on the window) shares this device,
// because a wl_data_device takes exactly one listener. enter/motion/leave/drop
// are forwarded to liteui_drop::Hooks; on drop the offer is read through a
// non-blocking pipe polled from the window's loop (never the UI thread), then
// parsed (text/uri-list -> paths) and handed to hooks.drop.
//
// Limits worth knowing: the protocol gives no reply to set_selection, so a
// compositor that rejects the serial does so silently. canWrite() therefore
// requires a serial from an input event in the last few seconds, and
// otherwise the caller uses the tool path.
class WlClipboard final : public NativeClipboard {
  using Clock = std::chrono::steady_clock;
  static constexpr const char *kPng = "image/png";
  // How long an input serial is trusted for set_selection.
  static constexpr std::chrono::seconds kSerialMaxAge{5};
  // A source that stops sending for this long aborts a read; the whole read
  // is also capped (see readPng).
  static constexpr int kReadIdleMs = 3000;
  static constexpr int kReadTotalMs = 20000;

  // What our own source (the selection we own) carries. The data is opaque
  // bytes; the kind stops a PNG request being answered with text and back.
  enum class SrcKind { None, Image, Text };
  // Offered for text, in this order, all carrying the same UTF-8 bytes (what
  // wl-copy does). STRING/TEXT are legacy X11 names kept so old clients can
  // still paste; Xwayland bridges them.
  static const std::vector<std::string> & textMimes();

  struct OfferInfo {
    wl_data_offer *offer = nullptr;
    std::vector<std::string> mimes;
    bool dnd = false;  // arrived via drag-and-drop enter, not as the selection
    bool busy = false; // a drop read is in flight: keep the offer alive
  };
  // The drag currently over the window (between enter and leave/drop).
  struct DndSession {
    bool active = false;
    wl_data_offer *offer = nullptr;
    uint32_t serial = 0;
    uint32_t action = 0;     // last wl_data_offer.action (copy / none / ...)
    bool files = false;      // offers text/uri-list
    bool text = false;       // offers a text type we understand
    bool latin1 = false;     // the text type is the legacy Latin-1 "STRING"
    bool accepted = false;   // what we last told the compositor
    bool sentOnce = false;
    std::string mime;        // the type we'd read (offer's own spelling)
    float lastX = 0, lastY = 0; // last pointer position (logical)
  };
  // A drop whose data is still arriving.
  struct DropReader {
    int fd = -1;
    wl_data_offer *offer = nullptr;
    bool files = false;
    bool latin1 = false;
    float x = 0, y = 0;
    std::string buf;
    Clock::time_point start{}, last{};
  };
  // Caps on dropped data (a misbehaving source must not eat memory).
  static constexpr size_t kMaxDropBytes = 4u << 20;
  struct Writer {
    int fd = -1;
    std::shared_ptr<const std::vector<uint8_t>> data;
    size_t off = 0;
  };

public:
  WlClipboard() = default;
  WlClipboard(const WlClipboard &) = delete;
  WlClipboard &operator=(const WlClipboard &) = delete;
  ~WlClipboard() { shutdown(); }

  // ---- wiring from the window ----
  void attach(wl_display *d) { display_ = d; }
  void bindManager(wl_registry *registry, uint32_t name, uint32_t version);
  void setSeat(wl_seat *seat) {
    seat_ = seat;
    createDevice();
  }
  // Call with the serial of a key press, button press, touch down, or
  // keyboard enter: the events set_selection accepts.
  void noteSerial(uint32_t serial) {
    serial_ = serial;
    haveSerial_ = true;
    serialAt_ = Clock::now();
  }
  void setFocused(bool focused) { focused_ = focused; }

  // Where drag-and-drop events go (see liteui_drop::Hooks). Without hooks
  // every drag is declined, as before.
  void setDropHooks(liteui_drop::Hooks h) { hooks_ = std::move(h); }

  // Destroys every protocol object. Idempotent; must run before the display
  // is disconnected.
  void shutdown();

  // ---- poll() integration ----
  // Appends one POLLOUT entry per in-flight write (a clipboard reader's pipe
  // was full) and one POLLIN entry per in-flight drop read; returns how many.
  size_t appendPollFds(std::vector<pollfd> &fds) const;
  // The poll() timeout to use: milliseconds until the earliest drop-read
  // deadline, or -1 (wait forever) when no drop is being read.
  int pollTimeoutMs() const;
  // `fds` points at the entries appendPollFds added (`n` of them). Writes that
  // started after that call (during this iteration's dispatch) are untouched
  // and join the next poll set.
  void servicePolled(const pollfd *fds, size_t n);

  // ---- NativeClipboard ----
  bool available() const override { return dev_ != nullptr; }
  bool canRead() const override { return dev_ && focused_; }
  bool canWrite() const override {
    return dev_ && mgr_ && focused_ && haveSerial_ &&
           Clock::now() - serialAt_ <= kSerialMaxAge;
  }

  ClipStatus hasPng() override;

  ClipStatus readPng(std::vector<uint8_t> &png) override;

  ClipStatus writePng(const std::vector<uint8_t> &png) override;

  // Preference when reading: UTF-8 named types first, then plain text (taken
  // as UTF-8, which is what GTK/Qt/wl-copy send), then legacy STRING, which
  // is Latin-1 by definition and is converted. Anything else (uri-list, html,
  // ...) is not text for our purposes.
  ClipStatus readText(std::string &utf8) override;

  ClipStatus writeText(const std::string &utf8) override {
    return setSelection(SrcKind::Text, textMimes(),
                        std::vector<uint8_t>(utf8.begin(), utf8.end()));
  }

private:
  void createDevice();

  // Becomes the clipboard owner: a fresh source offering `mimes`, all served
  // from `bytes`. Replaces our previous source; its in-flight writes keep
  // their own copy of the data.
  ClipStatus setSelection(SrcKind kind, const std::vector<std::string> &mimes,
                          std::vector<uint8_t> bytes);

  // Reads `mime` from the current selection offer through a pipe. Ok = bytes
  // in `out`; None = the source sent nothing; Error = it stalled, the read
  // failed, or it exceeded `limit`.
  ClipStatus receive(const std::string &mime, size_t limit,
                     std::vector<uint8_t> &out);

  // MIME names compare case-insensitively with spaces ignored, so
  // "text/plain; charset=UTF-8" matches "text/plain;charset=utf-8".
  static std::string normMime(const std::string &m);
  // The offer's own spelling of the best text type, or "" if it has none.
  std::string pickTextMime(wl_data_offer *o, bool &latin1);

  // Best-effort: pipe our still-owned selection into wl-copy / xclip, which
  // fork and keep serving it after we exit. Nothing is lost if none exists.
  void persist();

  bool srcOffers(const char *mime) const;

  // Sends our queued requests. A full socket (EAGAIN) is waited out briefly.
  void flush();

  OfferInfo * findOffer(wl_data_offer *o);
  bool offerHasPng(wl_data_offer *o);
  void dropOffer(wl_data_offer *o);
  // The protocol hands us an offer object per drag, which we must destroy
  // (except one a drop read still uses: that goes when the read ends).
  void dropDndOffers();

  // Writes as much as the pipe takes right now. True when finished (done, or
  // the reader went away); the fd is closed in that case.
  bool pumpWriter(Writer &w);

  // ---- drag-and-drop in ----
  static bool hasMimeNoCase(const OfferInfo &i, const char *want,
                            std::string *spelling = nullptr);
  // Tells the compositor whether we'd take a drop here (only on change).
  // accept() names the type we want; set_actions (v3) offers "copy" only —
  // we never move or delete the source.
  void applyAccept(bool ok);
  // Reads the dropped data from the poll() loop.
  void startDropRead(float x, float y);
  // A drop that cannot complete: release the offer, clear the highlight.
  void failDrop(wl_data_offer *o);
  enum class ReadState { Pending, Done, Failed };
  ReadState pumpReader(DropReader &r);
  void serviceReaders(const pollfd *fds, size_t n);
  void completeDrop(DropReader &r);

  // ---- wl_data_device events ----
  static void devDataOffer(void *d, wl_data_device *, wl_data_offer *o);
  static void devEnter(void *d, wl_data_device *, uint32_t serial,
                       wl_surface *, wl_fixed_t fx, wl_fixed_t fy,
                       wl_data_offer *o);
  static void devLeave(void *d, wl_data_device *);
  static void devMotion(void *d, wl_data_device *, uint32_t, wl_fixed_t fx,
                        wl_fixed_t fy);
  static void devDrop(void *d, wl_data_device *);
  static void devSelection(void *d, wl_data_device *, wl_data_offer *o);
  static constexpr wl_data_device_listener deviceListener = {
      devDataOffer, devEnter, devLeave, devMotion, devDrop, devSelection};

  // ---- wl_data_offer events ----
  static void offerMime(void *d, wl_data_offer *o, const char *mime) {
    auto *self = static_cast<WlClipboard *>(d);
    if (OfferInfo *i = self->findOffer(o))
      i->mimes.emplace_back(mime);
  }
  static void offerSourceActions(void *, wl_data_offer *, uint32_t) {}
  static void offerAction(void *d, wl_data_offer *o, uint32_t action) {
    auto *self = static_cast<WlClipboard *>(d);
    if (self->dnd_.active && self->dnd_.offer == o)
      self->dnd_.action = action;
  }
  static constexpr wl_data_offer_listener offerListener = {
      offerMime, offerSourceActions, offerAction};

  // ---- wl_data_source events (our own selection) ----
  static void srcTarget(void *, wl_data_source *, const char *) {}
  static void srcSend(void *d, wl_data_source *s, const char *mime,
                      int32_t fd);
  static void srcCancelled(void *d, wl_data_source *s);
  static void srcDndDropPerformed(void *, wl_data_source *) {}
  static void srcDndFinished(void *, wl_data_source *) {}
  static void srcAction(void *, wl_data_source *, uint32_t) {}
  static constexpr wl_data_source_listener sourceListener = {
      srcTarget,         srcSend,        srcCancelled,
      srcDndDropPerformed, srcDndFinished, srcAction};

  wl_display *display_ = nullptr;
  wl_data_device_manager *mgr_ = nullptr;
  wl_seat *seat_ = nullptr;
  wl_data_device *dev_ = nullptr;
  wl_data_offer *selOffer_ = nullptr; // current selection from the compositor
  std::vector<OfferInfo> offers_;
  wl_data_source *src_ = nullptr; // our selection, if we own it
  std::shared_ptr<const std::vector<uint8_t>> srcData_;
  SrcKind srcKind_ = SrcKind::None;
  std::vector<std::string> srcMimes_; // types our source offers
  std::vector<Writer> writers_;
  std::vector<DropReader> readers_;
  DndSession dnd_;
  liteui_drop::Hooks hooks_;
  mutable size_t polledWriters_ = 0, polledReaders_ = 0;
  uint32_t serial_ = 0;
  bool haveSerial_ = false;
  bool focused_ = false;
  Clock::time_point serialAt_{};
};
} // namespace detail
} // namespace liteui_clipboard
#endif // !_WIN32
