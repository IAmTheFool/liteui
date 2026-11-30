#pragma once

#include <functional>
#include <string>

#include "liteui/core/color.hpp"
#include "liteui/gfx/image_display.hpp"
#include "liteui/layout/style.hpp"

// Author-facing leaf node, addChild(Svg)'d the same way Image is — parses
// and flattens into an isCanvas View whose onPaint replays the parsed
// vector shapes through CanvasContext (see View::toView(Svg)). Unlike
// Image, this stays fully vector: it re-renders at whatever pixel size the
// node's box resolves to, including across a window resize, so it never
// blurs the way a pre-rasterized bitmap would.
//
// Known limitations (fine for v1, revisit if needed): no gradients,
// patterns, clipPath/mask, text, or CSS stylesheets (<style> blocks /
// class selectors) — only presentation attributes and inline style="" on
// individual elements. <use> resolves both href and xlink:href, supports
// x/y offset and its own transform/style context, and is guarded against
// reference cycles and excessive nesting depth — but a referenced
// <symbol>'s own width/height/viewBox/preserveAspectRatio is not honored
// (it's rendered at its natural coordinates, un-rescaled, same as a plain
// <g>). Group opacity is approximated by folding into each descendant
// shape's own fill/stroke alpha rather than true isolated-layer
// compositing, so it won't look exactly right where a group's shapes
// overlap each other.
struct Svg {
  Style style;
  std::string path;   // exactly one of path / source should be set
  std::string source; // inline SVG XML text, used if path is empty
  ObjectFit fit = ObjectFit::Contain; // SVG's default "meet" == Contain
  Color backgroundColor = Color{0, 0, 0, 0};
  std::function<void()> onLoad;
  std::function<void(const std::string &error)> onError;
};
