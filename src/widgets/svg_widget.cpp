// widgets/svg_widget.cpp
//
// View::toView for the Svg widget.

#include <liteui/liteui.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include "liteui/core/color.hpp"
#include "liteui/gfx/canvas_context.hpp"
#include "liteui/gfx/canvas_types.hpp"
#include "liteui/gfx/image_display.hpp"
#include "liteui/layout/style.hpp"
#include "liteui/layout/view.hpp"
#include "liteui/widgets/svg.hpp"
#include "svg/svg.hpp"

View View::toView(Svg s) {
  std::string err;
  auto doc = std::make_shared<std::optional<liteui_svg::Document>>();
  *doc = s.path.empty() ? liteui_svg::parseString(s.source)
                        : liteui_svg::parseFile(s.path, &err);

  if (doc->has_value() && s.onLoad)
    s.onLoad();
  else if (!doc->has_value() && s.onError)
    s.onError(err.empty() ? "liteui: no SVG source given or failed to parse"
                          : err);

  View v;
  v.style = std::move(s.style);
  v.isCanvas = true;

  const std::optional<liteui_svg::Document> &parsed = *doc;
  if (parsed.has_value()) {
    const liteui_svg::Document &d = *parsed;
    if (std::get_if<Size>(&v.style.width) &&
        std::get<Size>(v.style.width).kind == Size::Kind::Fit)
      v.style.width = Size::pixel(d.width);
    if (std::get_if<Size>(&v.style.height) &&
        std::get<Size>(v.style.height).kind == Size::Kind::Fit)
      v.style.height = Size::pixel(d.height);
  }

  ObjectFit fit = s.fit;
  Color bg = s.backgroundColor;

  v.onPaint = [doc, fit, bg](CanvasContext &ctx) {
    if (bg.a > 0) {
      ctx.setFillColor(bg);
      ctx.fillRect(0, 0, ctx.width(), ctx.height());
    }
    if (!doc->has_value())
      return;
    const liteui_svg::Document &d = **doc;
    if (d.width <= 0 || d.height <= 0)
      return;
    float cw = ctx.width(), ch = ctx.height();
    float sx = cw / d.width, sy = ch / d.height, dx = 0, dy = 0;
    switch (fit) {
    case ObjectFit::Fill:
      break;
    case ObjectFit::None:
      sx = sy = 1.0f;
      dx = (cw - d.width) / 2.0f;
      dy = (ch - d.height) / 2.0f;
      break;
    case ObjectFit::Contain:
    case ObjectFit::ScaleDown: {
      float scale = std::min(sx, sy);
      if (fit == ObjectFit::ScaleDown)
        scale = std::min(scale, 1.0f);
      sx = sy = scale;
      dx = (cw - d.width * scale) / 2.0f;
      dy = (ch - d.height * scale) / 2.0f;
      break;
    }
    case ObjectFit::Cover: {
      float scale = std::max(sx, sy);
      sx = sy = scale;
      dx = (cw - d.width * scale) / 2.0f;
      dy = (ch - d.height * scale) / 2.0f;
      break;
    }
    }
    ctx.save();
    ctx.translate(dx, dy);
    ctx.scale(sx, sy);
    for (const auto &shape : d.shapes) {
      ctx.save();
      ctx.transformBy(shape.transform.a, shape.transform.b, shape.transform.c,
                      shape.transform.d, shape.transform.e, shape.transform.f);
      ctx.beginPath();
      for (const auto &op : shape.ops) {
        switch (op.kind) {
        case liteui_svg::PathOp::Kind::Move:
          ctx.moveTo(op.x, op.y);
          break;
        case liteui_svg::PathOp::Kind::Line:
          ctx.lineTo(op.x, op.y);
          break;
        case liteui_svg::PathOp::Kind::Cubic:
          ctx.bezierCurveTo(op.c1x, op.c1y, op.c2x, op.c2y, op.x, op.y);
          break;
        case liteui_svg::PathOp::Kind::Quad:
          ctx.quadraticCurveTo(op.qx, op.qy, op.x, op.y);
          break;
        case liteui_svg::PathOp::Kind::Close:
          ctx.closePath();
          break;
        }
      }
      if (shape.hasFill) {
        ctx.setFillColor(shape.fill);
        ctx.fill(shape.evenOdd ? FillRule::EvenOdd : FillRule::NonZero);
      }
      if (shape.hasStroke) {
        ctx.setStrokeColor(shape.stroke);
        ctx.setLineWidth(shape.strokeWidth);
        ctx.setLineCap(shape.lineCap == 1   ? LineCap::Round
                       : shape.lineCap == 2 ? LineCap::Square
                                            : LineCap::Butt);
        ctx.setLineJoin(shape.lineJoin == 1   ? LineJoin::Round
                        : shape.lineJoin == 2 ? LineJoin::Bevel
                                              : LineJoin::Miter);
        ctx.setMiterLimit(shape.miterLimit);
        ctx.setLineDash(shape.dashArray);
        ctx.setLineDashOffset(shape.dashOffset);
        ctx.stroke();
      }
      ctx.restore();
    }
    ctx.restore();
  };
  return v; // NOLINT(clang-analyzer-core.StackAddressEscape)
}
