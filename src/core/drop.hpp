#pragma once

#include "core/pointer_router.hpp"
#include "liteui/core/events.hpp"
#include "liteui/core/input.hpp"
#include "liteui/layout/view.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// File / text drop: what the platform backends call into (Hooks), the
// portable payload parsers, and the Dispatcher that turns hooks into View
// handlers.
namespace liteui_drop {

// What a platform backend calls into. Coordinates are LOGICAL window
// coordinates. enter/over return whether a drop here would be accepted;
// drop returns whether something took it.
struct Hooks {
  std::function<bool(float x, float y, bool files, bool text)> enter;
  std::function<bool(float x, float y)> over;
  std::function<void()> leave;
  std::function<bool(float x, float y, std::vector<std::string> paths,
                     std::string text)>
      drop;
};

int hexVal(char c);

// "%20" -> " ". A '%' not followed by two hex digits is kept as it is.
std::string percentDecode(const std::string &s);

bool startsWithNoCase(const std::string &s, const char *prefix);

// Parses a text/uri-list (RFC 2483): one URI per line, "#" lines are
// comments. file: URIs (file:///p, file://localhost/p, file:/p) become
// decoded absolute paths; a file: URI naming another host, a relative path or
// one with an embedded NUL is dropped. Every other URI is appended to `other`
// (when given), verbatim.
std::vector<std::string>
parseUriList(const std::string &data,
             std::vector<std::string> *other = nullptr);

// UTF-16 (LE) code units -> UTF-8. A lone surrogate becomes U+FFFD.
std::string utf16ToUtf8(const char16_t *u, size_t n);

// Latin-1 bytes -> UTF-8 (the legacy X11 "STRING" type).
std::string latin1ToUtf8(const std::string &in);

// Reads the paths out of a Windows CF_HDROP block (a DROPFILES header, then
// NUL-separated names ended by an empty one). Bounds-checked; garbage yields
// an empty list. A non-wide (ANSI) list is returned byte-for-byte, which is
// exact for ASCII names; Windows has sent wide lists since NT.
std::vector<std::string> parseDropFiles(const uint8_t *p, size_t n);

// Turns a platform's enter/over/leave/drop calls (Hooks) into the View
// handlers of the tree behind `router`: picks the deepest enabled onDrop view,
// fires onDragEnter / onDragOver / onDragLeave as the target changes, and
// falls back to `windowHandler`. Kept apart from LiteUIImpl so it can be
// driven without a window.
class Dispatcher {
public:
  explicit Dispatcher(liteui_pointer::Router &r) : router_(r) {}

  std::function<void(DropEvent &)> windowHandler;
  std::function<KeyModifiers()> modifiers; // optional
  // Runs after any app handler ran (apply Dynamic<> changes, repaint).
  std::function<void()> afterHandlers;

  Hooks hooks();

  // enter/over return whether a drop at (x, y) would be accepted.
  bool enter(float x, float y, bool files, bool text) {
    files_ = files;
    text_ = text;
    return move(x, y);
  }
  bool over(float x, float y) { return move(x, y); }
  void leave();
  // The drop itself. False when nothing took it.
  bool drop(float x, float y, std::vector<std::string> paths, std::string text);
  // The view tree was rebuilt: forget the target without calling it.
  void forget() { target_ = nullptr; }
  View *target() const { return target_; }

private:
  bool move(float x, float y);
  void fire(View &v, const DropHandler &h, float x, float y);
  void after() {
    if (afterHandlers)
      afterHandlers();
  }

  liteui_pointer::Router &router_;
  View *target_ = nullptr; // valid only while gen_ matches the router's
  uint64_t gen_ = 0;
  bool files_ = false, text_ = false;
  float lastX_ = 0, lastY_ = 0;
};

} // namespace liteui_drop
