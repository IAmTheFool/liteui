#pragma once

#include <optional>
#include <string>

#include "liteui/gfx/canvas_image.hpp"

// ---------------- Clipboard / image decoding (implemented in the
// compiled library) ----------------
namespace liteui_clipboard {
std::string toLF(const std::string &in);
std::string toCRLF(const std::string &in);
bool setText(const std::string &utf8);
std::optional<std::string> getText();
void setTextWithFallback(const std::string &s);
std::string getTextWithFallback();

// Linux/Wayland: text uses the window's own wl_data_device whenever it can
// (reads: window focused; writes: focused and an input event in the last few
// seconds), and wl-copy / wl-paste / xclip / xsel otherwise. Native text is
// offered as text/plain;charset=utf-8, text/plain, UTF8_STRING, STRING and
// TEXT, all UTF-8. Reads accept those plus Latin-1 STRING (converted).
//
// A natively copied selection is served by this process, so it would vanish
// when the app exits. By default, if the window still owns the clipboard when
// it is torn down, the content is handed to wl-copy / xclip (when installed)
// so it survives, as tool-made copies always did. This is best-effort: it
// can lose a race if another app took the clipboard in the final moments.
// setPersistOnExit(false) turns it off; it has no effect on Windows, where
// the clipboard already outlives the process.
void setPersistOnExit(bool enable);

// ---- Image clipboard ----------------------------------------------------
// setImage / getImage / hasImage talk to the OS clipboard only. For the
// in-process fallback the text API has, use the *WithFallback functions below.
//
// Linux:   images travel as "image/png". On Wayland the window's own
//          wl_data_device is used when it can be: reads need keyboard focus
//          (the compositor only sends clipboard events to the focused client),
//          writes need focus and an input event (key press, button press, touch
//          or focus gain) in the last few seconds, because set_selection is
//          silently ignored without one. Otherwise, or if the compositor has
//          no data device, it falls back to wl-copy/wl-paste or xclip.
//          Call these from the UI thread.
// Windows: setImage writes the registered "PNG" format AND CF_DIBV5 (alpha
//          masks, bottom-up, straight alpha); Windows also synthesizes CF_DIB
//          and CF_BITMAP from it. getImage tries "PNG", then CF_DIBV5, then
//          CF_DIB (24- and 32-bit only; see parseDib for the alpha rules).
//
// imageSupported(): can this platform/tool combination carry an image at
//   all? False on Linux when only xsel is installed (it is text-only) or no
//   clipboard tool is usable; always true on Windows. Use it to tell
//   "unsupported" apart from "the clipboard holds no image".
// hasImage():  true if the clipboard currently offers an image (Linux: a PNG;
//   Windows: PNG, CF_DIBV5 or CF_DIB). It only checks what is OFFERED, so
//   getImage can still fail on data it cannot decode. On Linux this spawns a
//   helper process, so call it on demand, not every frame.
// setImage():  replaces the clipboard contents with the image (text is
//   dropped). `image` is RGBA8, straight alpha, so no colour conversion
//   happens. Returns false for an empty/malformed image, an encode failure,
//   no image support, or a backend that failed.
// getImage():  nullopt if there is no image, it can't be decoded, or the
//   clipboard can't be read. 16-bit PNGs are narrowed to 8-bit.
bool imageSupported();
bool hasImage();
bool setImage(const CanvasImage &image);
std::optional<CanvasImage> getImage();

// ---- Image clipboard with an in-process fallback (mirrors the text pair) ---
// Same rules as setTextWithFallback / getTextWithFallback:
//
// setImageWithFallback(): always stores a copy in the in-process fallback,
//   then tries the OS clipboard. Returns whether the OS accepted it (the copy
//   is kept either way, so a false here still lets this process paste it
//   back). Like any real clipboard the most recent copy wins: this drops the
//   text fallback, and setTextWithFallback drops the image fallback. False,
//   with nothing stored, for an empty/malformed image.
// getImageWithFallback() / hasImageWithFallback(): if the OS clipboard can be
//   asked, its answer is final, even "no image", so a stale in-process copy
//   never shadows something the user copied elsewhere. The fallback is used
//   only when the OS cannot be asked at all: no image mechanism (no tool, or
//   only text-only xsel), or the clipboard is unreachable (Windows clipboard
//   locked by another process; a Linux tool that would not start).
// clearImageFallback(): frees the stored copy. It can be as large as the image
//   (width*height*4 bytes) and otherwise lives until the next copy.
bool setImageWithFallback(const CanvasImage &image);
bool hasImageWithFallback();
std::optional<CanvasImage> getImageWithFallback();
void clearImageFallback();
} // namespace liteui_clipboard
