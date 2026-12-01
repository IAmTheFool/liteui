// liteui/liteui.hpp
//
// Cross-platform (Windows / Linux-Wayland) window and UI library.
// This is the umbrella header: it includes the whole public API.
//
// USAGE
//   Link the compiled library and include this header:
//
//       #include <liteui/liteui.hpp>
//
//   With CMake:
//
//       add_subdirectory(path/to/liteui)          # or FetchContent
//       target_link_libraries(app PRIVATE liteui::liteui)
//
//   The platform backend (Win32 / Wayland+Cairo+Pango+EGL) is compiled into
//   the library; the public headers never include platform SDK headers.
//   Individual headers (liteui/layout/view.hpp, liteui/gfx/image_codec.hpp,
//   ...) can be included on their own for faster builds.
//
// Everything is in the global namespace (for now).

#pragma once

#include "liteui/version.hpp"

#include "liteui/core/color.hpp"
#include "liteui/core/dynamic.hpp"
#include "liteui/core/events.hpp"
#include "liteui/core/input.hpp"

#include "liteui/layout/style.hpp"

#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_damage.hpp"
#include "liteui/gfx/canvas_image.hpp"
#include "liteui/gfx/canvas_sampling.hpp"
#include "liteui/gfx/canvas_texture.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/gfx/image_buffer.hpp"
#include "liteui/gfx/image_codec.hpp"
#include "liteui/gfx/image_display.hpp"
#include "liteui/gfx/pixel_format.hpp"

#include "liteui/widgets/canvas.hpp"
#include "liteui/widgets/image.hpp"
#include "liteui/widgets/svg.hpp"
#include "liteui/widgets/text.hpp"
#include "liteui/widgets/text_input.hpp"

#include "liteui/layout/view.hpp"

#include "liteui/platform/clipboard.hpp"
#include "liteui/platform/file_dialog.hpp"

#include "liteui/window.hpp"
