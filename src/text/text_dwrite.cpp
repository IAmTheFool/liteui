// src/text/text_dwrite.cpp

#include "text/text_platform.hpp"
#include "platform/win32_common.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include "liteui/widgets/text.hpp"

namespace liteui_text {

IDWriteFactory *factory() {
  static IDWriteFactory *f = [] {
    IDWriteFactory *p = nullptr;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                   __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown **>(&p))))
      throw std::runtime_error("DWriteCreateFactory failed");
    return p;
  }();
  return f;
}

namespace {

inline DWRITE_FONT_WEIGHT toDWriteWeight(FontWeight w) {
  return static_cast<DWRITE_FONT_WEIGHT>(static_cast<int>(w));
}
inline DWRITE_FONT_STYLE toDWriteStyle(FontStyle s) {
  return s == FontStyle::Italic ? DWRITE_FONT_STYLE_ITALIC
                                : DWRITE_FONT_STYLE_NORMAL;
}

} // namespace

IDWriteTextLayout *makeLayout(const std::string &text,
                                     const TextStyle &style, float fontSize,
                                     FontWeight fontWeight,
                                     FontStyle fontStyleVal, float availWidth,
                                     float availHeight) {
  std::wstring wfam =
      style.fontFamily.empty() ? L"Segoe UI" : toWide(style.fontFamily);
  IDWriteTextFormat *format = nullptr;
  factory()->CreateTextFormat(wfam.c_str(), nullptr, toDWriteWeight(fontWeight),
                              toDWriteStyle(fontStyleVal),
                              DWRITE_FONT_STRETCH_NORMAL, fontSize, L"",
                              &format);
  if (!format)
    throw std::runtime_error("CreateTextFormat failed");
  format->SetWordWrapping(style.wrap == TextWrap::Wrap
                              ? DWRITE_WORD_WRAPPING_WRAP
                              : DWRITE_WORD_WRAPPING_NO_WRAP);
  switch (style.align) {
  case TextAlign::Center:
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    break;
  case TextAlign::End:
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    break;
  case TextAlign::Justify:
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_JUSTIFIED);
    break;
  default:
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    break;
  }

  std::wstring wtext = toWide(text);
  IDWriteTextLayout *layout = nullptr;
  factory()->CreateTextLayout(wtext.c_str(), static_cast<UINT32>(wtext.size()),
                              format, availWidth, availHeight, &layout);
  format->Release(); // layout holds what it needs internally
  if (!layout)
    throw std::runtime_error("CreateTextLayout failed");

  DWRITE_TEXT_RANGE full{0, static_cast<UINT32>(wtext.size())};
  if (style.letterSpacing != 0) {
    // Character spacing is IDWriteTextLayout1 (Windows 8.1+); skip
    // silently if the interface isn't available rather than failing the
    // whole layout over a cosmetic feature.
    IDWriteTextLayout1 *layout1 = nullptr;
    if (SUCCEEDED(layout->QueryInterface(&layout1)) && layout1) {
      layout1->SetCharacterSpacing(0, style.letterSpacing, 0, full);
      layout1->Release();
    }
  }
  if (style.underline)
    layout->SetUnderline(TRUE, full);
  if (style.strikethrough)
    layout->SetStrikethrough(TRUE, full);
  if (style.overflow == TextOverflow::Ellipsis) {
    IDWriteInlineObject *ellipsis = nullptr;
    factory()->CreateEllipsisTrimmingSign(layout, &ellipsis);
    if (ellipsis) {
      DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
      layout->SetTrimming(&trimming, ellipsis);
      ellipsis->Release();
    }
  }
  if (style.maxLines > 0)
    layout->SetMaxHeight(availHeight);
  return layout;
}

Measurement measure(const std::string &text, const TextStyle &style,
                           float fontSize, FontWeight fontWeight,
                           FontStyle fontStyleVal, float availWidth) {
  float w =
      availWidth >= 0 ? availWidth : std::numeric_limits<float>::max() / 4;
  float h = std::numeric_limits<float>::max() / 4;
  IDWriteTextLayout *layout =
      makeLayout(text, style, fontSize, fontWeight, fontStyleVal, w, h);
  DWRITE_TEXT_METRICS m;
  layout->GetMetrics(&m);
  float outH = m.height;
  if (style.lineHeight > 0) {
    UINT32 lineCount = 0;
    layout->GetLineMetrics(nullptr, 0, &lineCount);
    outH = lineCount * style.lineHeight;
  }
  if (style.maxLines > 0 && style.lineHeight > 0)
    outH = std::min(outH, style.maxLines * style.lineHeight);
  Measurement result{m.widthIncludingTrailingWhitespace, outH};
  layout->Release();
  return result;
}

size_t caretIndexForX(const std::string &text, const TextStyle &style,
                      float fontSize, FontWeight fontWeight,
                      FontStyle fontStyleVal, float clickX) {
  float best = 1e9f;
  size_t bestIdx = 0;
  for (size_t i = 0; i <= text.size(); ++i) {
    Measurement m = measure(text.substr(0, i), style, fontSize, fontWeight,
                            fontStyleVal, -1);
    float d = std::abs(m.width - clickX);
    if (d < best) {
      best = d;
      bestIdx = i;
    }
  }
  return bestIdx;
}

} // namespace liteui_text
