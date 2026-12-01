#pragma once

// Everything a Linux source of the library needs from the platform: the
// vendored Wayland protocol bindings and the system headers (Wayland, EGL/GLES,
// Cairo, Pango, libpng, libjpeg, xkbcommon, POSIX). Private; the public headers
// never include this.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "xdg-decoration-client-protocol.h" // Generated client bindings for the xdg-decoration protocol (server-side vs client-side decorations).
#include "xdg-shell-client-protocol.h" // Generated client bindings for the xdg-shell protocol (toplevel windows, configure events).
#include "tablet-client-protocol.h" // Generated client bindings for tablet-unstable-v2 (pen pressure/tilt/eraser/barrel buttons).
#include "viewporter-client-protocol.h" // Generated client bindings for wp_viewporter (decouples buffer size from surface size: HiDPI).
#include "fractional-scale-client-protocol.h" // Generated client bindings for wp-fractional-scale-v1 (the compositor's preferred, possibly fractional, scale).
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h> // OpenGL ES 3.0 (superset of the ES 2.0 entry points used so far)
#include <cairo/cairo.h>
#include <cstdio> // popen, pclose, fgets
#include <fcntl.h>
#include <jpeglib.h>
#include <pango/pangocairo.h> // Text shaping/layout + measurement; rendering still goes through GL (see ensureTextTexture)
#include <png.h>
#include <cctype> // tolower: case-insensitive MIME matching
#include <chrono> // steady_clock: input-serial age for the native clipboard
#include <csignal> // signal(SIGPIPE): the clipboard image writer
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <sys/wait.h> // WIFEXITED / WEXITSTATUS on popen's pclose status
#include <unistd.h>
#include <wayland-client.h> // Core Wayland client protocol: displays, registries, surfaces, shm.
#include <wayland-cursor.h> // wl_cursor_theme_load / wl_cursor_theme_get_cursor, for showing resize/arrow cursors.
#include <wayland-egl.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <xkbcommon/xkbcommon.h>
