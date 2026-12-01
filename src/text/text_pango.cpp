// src/text/text_pango.cpp

#include "text/text_platform.hpp"
#include "platform/linux_common.hpp"
#include <cmath>
#include <cstddef>
#include <string>
#include "liteui/widgets/text.hpp"

namespace liteui_text {

namespace {
inline PangoFontDescription *makeFontDescription(const TextStyle &style,
                                                 float fontSize,
                                                 FontWeight fontWeight,
                                                 FontStyle fontStyleVal) {
  PangoFontDescription *desc = pango_font_description_new();
  pango_font_description_set_family(
      desc, style.fontFamily.empty() ? "Sans" : style.fontFamily.c_str());
  pango_font_description_set_weight(
      desc, static_cast<PangoWeight>(static_cast<int>(fontWeight)));
  pango_font_description_set_style(desc, fontStyleVal == FontStyle::Italic
                                             ? PANGO_STYLE_ITALIC
                                             : PANGO_STYLE_NORMAL);
  // Absolute pixel size sidesteps a DPI round-trip — everything else in
  // this file (layout, GL) already works in plain screen pixels.
  pango_font_description_set_absolute_size(desc, fontSize * PANGO_SCALE);
  return desc;
}

// One shared throwaway cairo context used only to create PangoLayouts for
// measurement — Pango requires *a* context to build a layout on, even one
// that's never painted to.
inline cairo_t *measureCr() {
  static cairo_surface_t *surf =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
  static cairo_t *cr = cairo_create(surf);
  return cr;
}

} // namespace

PangoLayout *makeLayout(const std::string &text, const TextStyle &style,
                               float fontSize, FontWeight fontWeight,
                               FontStyle fontStyleVal, float availWidth,
                               cairo_t *cr) {
  PangoLayout *layout = pango_cairo_create_layout(cr);
  pango_layout_set_text(layout, text.c_str(), -1);
  PangoFontDescription *desc =
      makeFontDescription(style, fontSize, fontWeight, fontStyleVal);
  pango_layout_set_font_description(layout, desc);
  pango_font_description_free(desc);
  pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
  pango_layout_set_width(layout,
                         (style.wrap == TextWrap::Wrap && availWidth >= 0)
                             ? static_cast<int>(availWidth * PANGO_SCALE)
                             : -1);
  if (style.maxLines > 0) {
    pango_layout_set_height(
        layout, -style.maxLines); // Pango idiom: negative = max line count
    pango_layout_set_ellipsize(layout, style.overflow == TextOverflow::Ellipsis
                                           ? PANGO_ELLIPSIZE_END
                                           : PANGO_ELLIPSIZE_NONE);
  } else if (style.overflow == TextOverflow::Ellipsis) {
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
  }
  switch (style.align) {
  case TextAlign::Center:
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    break;
  case TextAlign::End:
    pango_layout_set_alignment(layout, PANGO_ALIGN_RIGHT);
    break;
  case TextAlign::Justify:
    pango_layout_set_alignment(layout, PANGO_ALIGN_LEFT);
    pango_layout_set_justify(layout, TRUE);
    break;
  default:
    pango_layout_set_alignment(layout, PANGO_ALIGN_LEFT);
    break;
  }
  // Underline/strikethrough/letter-spacing are all plain PangoAttrList
  // entries — collected into one list and applied once.
  if (style.letterSpacing != 0 || style.underline || style.strikethrough) {
    PangoAttrList *attrs = pango_attr_list_new();
    if (style.letterSpacing != 0)
      pango_attr_list_insert(
          attrs, pango_attr_letter_spacing_new(
                     static_cast<int>(style.letterSpacing * PANGO_SCALE)));
    if (style.underline)
      pango_attr_list_insert(attrs,
                             pango_attr_underline_new(PANGO_UNDERLINE_SINGLE));
    if (style.strikethrough)
      pango_attr_list_insert(attrs, pango_attr_strikethrough_new(TRUE));
    pango_layout_set_attributes(layout, attrs);
    pango_attr_list_unref(attrs);
  }
  if (style.lineHeight > 0) {
    PangoContext *ctx = pango_layout_get_context(layout);
    PangoFontMetrics *metrics = pango_context_get_metrics(
        ctx, pango_layout_get_font_description(layout), nullptr);
    double natural =
        pango_font_metrics_get_height(metrics) / (double)PANGO_SCALE;
    pango_font_metrics_unref(metrics);
    if (natural > 0)
      pango_layout_set_line_spacing(
          layout, static_cast<float>(style.lineHeight / natural));
  }
  return layout;
}

Measurement measure(const std::string &text, const TextStyle &style,
                           float fontSize, FontWeight fontWeight,
                           FontStyle fontStyleVal, float availWidth) {
  PangoLayout *layout = makeLayout(text, style, fontSize, fontWeight,
                                   fontStyleVal, availWidth, measureCr());
  int w, h;
  pango_layout_get_pixel_size(layout, &w, &h);
  Measurement result{static_cast<float>(w), static_cast<float>(h)};
  g_object_unref(layout);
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
