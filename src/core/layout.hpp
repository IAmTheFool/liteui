#pragma once

#include <algorithm>
#include "liteui/layout/style.hpp"
#include "liteui/layout/view.hpp"

// ---------------- Layout algorithm (flexbox subset) ----------------
//
// Two passes per subtree:
//  Pass 1. measureNatural() — bottom-up. Resolves a node's own border-box size:
//     Fixed/Percentage/Full resolve directly against the parent's available
//     space; Fit sums/maxes its children's own natural sizes.
//  Pass 2. placeNode() — top-down. Given a node's already-decided final box
//  (from
//     pass 1 at the root, or from the parent's flex distribution below it),
//     computes each child's basis size, distributes leftover space via
//     flexGrow/flexShrink, positions via justifyContent/alignItems, and
//     recurses.

// Known limitations (fine for v1, revisit if needed): percentages resolve to
// 0 when an ancestor's size is itself Fit (indefinite). flex-wrap only
// affects placeNode's placement pass — measureNatural's Fit sizing still
// assumes a single line, since a Fit main axis has no definite width to
// wrap against in the first place; give the container a definite/Full main
// size if you want Fit-height wrapping content to actually wrap.
namespace liteui_layout {

struct Natural {
  float w, h;
};

float resolveAxis(const Size &s, float available, bool definite,
                         float fitValue);

// Clamps a resolved axis size into [minV, maxV], guarding against a
// misconfigured maxV < minV by falling back to minV.
inline float clampSize(float v, float minV, float maxV) {
  return std::clamp(v, minV, std::max(minV, maxV));
}

// Whether a given axis's scrollbar should actually be drawn/interactive:
// Scroll always shows it, Auto shows it only once content overflows the
// viewport (the "+ 0.5" is just slack against float rounding so a
// perfectly-fitting container doesn't flicker a bar on and off), and
// Hidden/Visible never do. Used by both placeNode (to decide whether to
// reserve gutter space for it) and every renderer/hit-tester (to decide
// whether to draw/click it) — kept as one function so those two places
// can never disagree about whether a bar is showing.
bool axisScrollbarVisible(Overflow ov, float content, float viewport);

// Takes node by non-const reference (unlike the rest of this "measure"
// pass, which is conceptually read-only) for exactly one reason: a scroll
// container's natural content size — the scrollable extent — needs to be
// recorded somewhere for later use by placeNode() (to offset/clip
// children), by the scrollbar-thumb sizing code, and by input handling
// (to know how far a drag/wheel event is allowed to move the scroll
// offset). node.computed.contentW/contentH is that somewhere. Everything
// else this function does is still the same bottom-up size query it always
// was.
Natural measureNatural(View &node, float availW, float availH,
                              bool wDefinite, bool hDefinite);

void placeNode(View &node, float x, float y, float w, float h);

// originX/originY let a caller reserve space above/left of the root. The
// window currently always passes the defaults of (0, 0): there is no built-in
// titlebar strip to keep content out of.
inline void layoutRoot(View &root, float windowW, float windowH,
                       float originX = 0, float originY = 0) {
  Natural n = measureNatural(root, windowW, windowH, true, true);
  placeNode(root, originX, originY, n.w, n.h);
}

} // namespace liteui_layout
