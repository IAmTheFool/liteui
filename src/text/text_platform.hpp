#pragma once

#include <string>
#include "liteui/widgets/text.hpp"

#if defined(_WIN32)
#include "platform/win32_common.hpp"
#else
#include "platform/linux_common.hpp"
#endif

#include "text/text_backend.hpp"

namespace liteui_text {

#if defined(_WIN32)
// Lazily-created, process-wide DirectWrite factory. DirectWrite objects
// aren't tied to any particular HWND/render target, so one factory serves
// every LiteUI window in the process.
IDWriteFactory *factory();

// Builds a ready-to-measure-or-draw layout. `availWidth`/`availHeight`
// bound wrapping/trimming — pass a huge value for "unbounded" (used when
// measuring a Fit-width node's intrinsic single-line size). Caller owns
// the returned pointer.
IDWriteTextLayout *makeLayout(const std::string &text,
                                     const TextStyle &style, float fontSize,
                                     FontWeight fontWeight,
                                     FontStyle fontStyleVal, float availWidth,
                                     float availHeight);
#endif // _WIN32

#if !defined(_WIN32)
PangoLayout *makeLayout(const std::string &text, const TextStyle &style,
                               float fontSize, FontWeight fontWeight,
                               FontStyle fontStyleVal, float availWidth,
                               cairo_t *cr);
#endif // !_WIN32

} // namespace liteui_text
