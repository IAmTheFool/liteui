#pragma once

#include <functional>
#include <string>

#include "liteui/core/color.hpp"
#include "liteui/core/events.hpp"
#include "liteui/core/input.hpp"
#include "liteui/layout/view.hpp"

// The application window. Declared here as a thin handle; the platform
// implementation (Win32 / Wayland) lives in the compiled library (src/).
class LiteUIImpl;
class LiteUI {
public:
  // hideTitlebar (default true): the library draws NO window chrome, so the
  // app builds its own top bar from the Views and the request* calls below
  // (requestMove / requestMinimize / requestMaximize / requestClose, plus
  // setOnCloseRequest / forceClose). On Linux there is never a built-in
  // titlebar and the flag is ignored. On Windows pass false to get the native
  // caption and borders back instead. Frameless windows keep their edge
  // resize handles on both platforms.
  explicit LiteUI(const std::string &title = "Window", int width = -1,
                  int height = -1, bool hideTitlebar = true);
  ~LiteUI();
  LiteUI(const LiteUI &) = delete;
  LiteUI &operator=(const LiteUI &) = delete;

  // Blocks the calling thread and pumps the platform's event loop.
  void run();
  // Sets (or replaces) the root of the layout tree, lays it out immediately,
  // and triggers a repaint.
  void setRoot(View view);

  void requestClose();
  void requestMinimize();
  // Toggles: maximizes if the window is normal, restores it if maximized.
  void requestMaximize();
  void requestMove();
  // Whether the window is currently maximized (for a maximize/restore icon
  // on an app-drawn top bar). Poll it from a Text label source.
  bool isMaximized() const;
  // Handler invoked when the user asks to close the window; it must call
  // forceClose() itself. With no handler, close requests close immediately.
  void setOnCloseRequest(std::function<void()> fn);
  // Closes the window immediately, bypassing onCloseRequest.
  void forceClose();
  KeyModifiers modifiers() const;

  // Runs fn every `ms` milliseconds until removeInterval() is called with the
  // returned handle. Each tick polls Dynamic<> sources and repaints.
  int addInterval(int ms, std::function<void()> fn);
  void removeInterval(int handle);
  void setWindowBackground(Color c);
  // Window-wide default scrollbar colors (a view's own Style colors override).
  void setScrollbarColors(Color track, Color thumb);
  // App-global shortcut, checked before the focused view's onKeyDown.
  void addShortcut(KeyModifiers mods, Key key, std::function<void()> fn);
  void requestRepaint();
  static LiteUI *current();

  // Wakes the event loop from ANY thread (the one call that is safe off the
  // UI thread). Wakes coalesce; the caller must join all threads that can
  // still call wake() before this LiteUI is destroyed.
  void wake();
  // Handler run on the UI thread once per coalesced wake, before the repaint.
  void setWakeHandler(std::function<void()> fn);

  // Device pixels per logical unit of this window: 1.0 on a 96-dpi display,
  // 2.0 on a 200% one, fractional values (1.25, 1.5, ...) are common. Layout,
  // events and all drawing coordinates are logical; use this to size things
  // that are measured in real pixels (a "100%" zoom, 1:1 bitmaps, @2x assets).
  float contentScale() const;
  // Runs on the UI thread, before the relayout, whenever contentScale()
  // changes (the window moved to a monitor with another scale, or the user
  // changed the display scale). The window is laid out and repainted
  // afterwards. Set it from the UI thread.
  void setScaleChangedHandler(std::function<void()> fn);
  // Window-level file / text drop. Called, on the UI thread, for a drop that
  // lands where no view has an onDrop handler (see DropEvent); with one set,
  // the whole window accepts drags. Set it from the UI thread.
  void setFileDropHandler(std::function<void(DropEvent &)> fn);

private:
  LiteUIImpl *p_;
};
