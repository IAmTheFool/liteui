// src/core/layout.cpp
//
// Flexbox layout.

#include "core/layout.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>
#include "liteui/core/dynamic.hpp"
#include "liteui/layout/style.hpp"
#include "liteui/layout/view.hpp"
#include "text/text_backend.hpp"

namespace liteui_layout {

float resolveAxis(const Size &s, float available, bool definite,
                         float fitValue) {
  switch (s.kind) {
  case Size::Kind::Fixed:
    return s.value;
  case Size::Kind::Percentage:
    return definite ? available * s.value / 100.0f : fitValue;
  case Size::Kind::Full:
    return definite ? available : fitValue;
  case Size::Kind::Fit:
    return fitValue;
  }
  return fitValue;
}

bool axisScrollbarVisible(Overflow ov, float content, float viewport) {
  if (ov == Overflow::Scroll)
    return true;
  if (ov == Overflow::Auto)
    return content > viewport + 0.5f;
  return false; // Visible, Hidden
}

Natural measureNatural(View &node, float availW, float availH,
                              bool wDefinite, bool hDefinite) {
  const Size &styleWidth =
      resolveDynamic(node.style.width, node.computed.resolvedWidth);
  const Size &styleHeight =
      resolveDynamic(node.style.height, node.computed.resolvedHeight);
  if (node.isText) {
    const EdgeInsets &pad =
        resolveDynamic(node.style.padding, node.computed.resolvedPadding);
    bool widthIsFit = styleWidth.kind == Size::Kind::Fit;
    bool widthIndefinitePercentage =
        styleWidth.kind == Size::Kind::Percentage && !wDefinite;
    float outerW = clampSize(resolveAxis(styleWidth, availW, wDefinite, 0),
                             node.style.minWidth, node.style.maxWidth);
    float measureWidth = (widthIsFit || widthIndefinitePercentage)
                             ? -1.0f
                             : std::max(0.0f, outerW - pad.left - pad.right);
    liteui_text::Measurement m = liteui_text::measure(
        resolveDynamic(node.text, node.computed.resolvedText), node.textStyle,
        resolveDynamic(node.textStyle.fontSize, node.computed.resolvedFontSize),
        resolveDynamic(node.textStyle.fontWeight,
                       node.computed.resolvedFontWeight),
        resolveDynamic(node.textStyle.fontStyle,
                       node.computed.resolvedFontStyle),
        measureWidth);
    float w = (widthIsFit || widthIndefinitePercentage)
                  ? clampSize(m.width + pad.left + pad.right,
                              node.style.minWidth, node.style.maxWidth)
                  : outerW;
    float naturalH = m.height + pad.top + pad.bottom;
    float h =
        clampSize(styleHeight.kind == Size::Kind::Fit
                      ? naturalH
                      : resolveAxis(styleHeight, availH, hDefinite, naturalH),
                  node.style.minHeight, node.style.maxHeight);
    return {w, h};
  }
  bool horizontal = node.style.direction == FlexDirection::Row;
  const EdgeInsets &pad =
      resolveDynamic(node.style.padding, node.computed.resolvedPadding);
  bool needW = styleWidth.kind == Size::Kind::Fit;
  bool needH = styleHeight.kind == Size::Kind::Fit;
  bool scrollX = node.scrollsX();
  bool scrollY = node.scrollsY();

  float w = clampSize(resolveAxis(styleWidth, availW, wDefinite, 0),
                      node.style.minWidth, node.style.maxWidth);
  float h = clampSize(resolveAxis(styleHeight, availH, hDefinite, 0),
                      node.style.minHeight, node.style.maxHeight);
  // A scroll container must still visit its children even when neither
  // axis is Fit (e.g. a fixed-size scrollable box) — that's the whole
  // point: we need to know how big the content *wants* to be so we know
  // how far it can scroll, even though the container's own box size
  // doesn't depend on that at all.
  if ((!needW && !needH && !scrollX && !scrollY) || node.children.empty())
    return {w, h};

  // Along an axis this node scrolls, children are measured against
  // effectively unbounded space so they report their true desired size
  // instead of being squeezed into the viewport — that natural total is
  // exactly the "scrollable extent". Along a non-scrolling axis, sizing is
  // unchanged from before (children measured against the resolved inner
  // box, or against availW/availH while this node's own size is still
  // being figured out).
  constexpr float kUnbounded = std::numeric_limits<float>::max() / 4;
  float innerW = scrollX ? kUnbounded
                 : (wDefinite && !needW)
                     ? std::max(0.0f, w - pad.left - pad.right)
                     : availW;
  float innerH = scrollY ? kUnbounded
                 : (hDefinite && !needH)
                     ? std::max(0.0f, h - pad.top - pad.bottom)
                     : availH;

  float mainTotal = 0, crossMax = 0;
  bool firstFlow = true;
  for (size_t i = 0; i < node.children.size(); ++i) {
    View &c = node.children[i];
    if (c.style.position == Position::Absolute ||
        resolveDynamic(c.style.display, c.computed.resolvedDisplay) ==
            Display::None)
      continue;
    Natural cn = measureNatural(c, innerW, innerH,
                                scrollX ? false : (wDefinite || !needW),
                                scrollY ? false : (hDefinite || !needH));
    const EdgeInsets &cMargin =
        resolveDynamic(c.style.margin, c.computed.resolvedMargin);
    float mm = cMargin.left + cMargin.right;
    float mv = cMargin.top + cMargin.bottom;
    float childMain = horizontal ? cn.w + mm : cn.h + mv;
    float childCross = horizontal ? cn.h + mv : cn.w + mm;
    if (!firstFlow)
      mainTotal += node.style.gap;
    mainTotal += childMain;
    crossMax = std::max(crossMax, childCross);
    firstFlow = false;
  }
  if (needW)
    w = clampSize((horizontal ? mainTotal : crossMax) + pad.left + pad.right,
                  node.style.minWidth, node.style.maxWidth);

  if (needH)
    h = clampSize((horizontal ? crossMax : mainTotal) + pad.top + pad.bottom,
                  node.style.minHeight, node.style.maxHeight);

  // Content extent is deliberately NOT run through clampSize/min-max: a
  // container's max-width doesn't shrink its *content*, only its own box
  // (that's the entire reason overflow is a thing).
  if (scrollX)
    node.computed.contentW =
        (horizontal ? mainTotal : crossMax) + pad.left + pad.right;
  if (scrollY)
    node.computed.contentH =
        (horizontal ? crossMax : mainTotal) + pad.top + pad.bottom;
  return {w, h};
}

void placeNode(View &node, float x, float y, float w, float h) {
  // contentW/contentH here already existed as "content's natural size" on
  // node.computed before this call, set by the measureNatural() pass that
  // ran over this same node earlier (either from the parent's per-child
  // loop, or from layoutRoot() for the root). We're about to overwrite
  // x/y/w/h with the final viewport box; contentW/contentH and
  // scrollX/scrollY are left untouched by this assignment.
  node.computed.x = x;
  node.computed.y = y;
  node.computed.w = w;
  node.computed.h = h;
  if (node.onLayout)
    node.onLayout(x, y, w, h);

  if (node.children.empty()) {
    // No children means nothing to scroll regardless of overflow setting;
    // pin the offset at 0 so a container that briefly had children (and
    // therefore a scroll offset) doesn't leave a stale one behind if it's
    // ever emptied out.
    node.computed.scrollX = node.computed.scrollY = 0;
    return;
  }

  bool horizontal = node.style.direction == FlexDirection::Row;
  const EdgeInsets &pad =
      resolveDynamic(node.style.padding, node.computed.resolvedPadding);
  float contentW = std::max(0.0f, w - pad.left - pad.right);
  float contentH = std::max(0.0f, h - pad.top - pad.bottom);

  // ---- Scrolling: gutter reservation, offset clamping, content origin ----
  // Whether each axis's scrollbar is actually showing determines whether it
  // eats into the space available for children — same rule CSS uses (a
  // visible scrollbar shrinks the content box on the OTHER axis; the
  // scrolling axis itself is unbounded so its own bar doesn't need to
  // "make room" against itself).
  bool showVBar =
      node.scrollsY() &&
      axisScrollbarVisible(node.style.overflowY, node.computed.contentH, h);
  bool showHBar =
      node.scrollsX() &&
      axisScrollbarVisible(node.style.overflowX, node.computed.contentW, w);
  if (showVBar)
    contentW = std::max(0.0f, contentW - kScrollbarThickness);
  if (showHBar)
    contentH = std::max(0.0f, contentH - kScrollbarThickness);

  // Scroll offsets are user/input-driven state that can go stale the
  // instant content size or viewport size changes (a window resize, or
  // content shrinking), so every relayout re-clamps them into range rather
  // than trusting whatever a previous frame left behind.
  if (node.scrollsX())
    node.computed.scrollX =
        std::clamp(node.computed.scrollX, 0.0f, node.maxScrollX());
  else
    node.computed.scrollX = 0;
  if (node.scrollsY())
    node.computed.scrollY =
        std::clamp(node.computed.scrollY, 0.0f, node.maxScrollY());
  else
    node.computed.scrollY = 0;

  // The content origin simply shifts by the (clamped) scroll offset —
  // children are positioned exactly as they would be at scroll (0,0), then
  // this single subtraction slides the whole subtree. Clipping (handled by
  // the renderers/hit-testers, not here) is what actually hides the part
  // that scrolls out of view.
  float contentX = x + pad.left - node.computed.scrollX;
  float contentY = y + pad.top - node.computed.scrollY;

  float mainAvail = horizontal ? contentW : contentH;
  float crossAvail = horizontal ? contentH : contentW;
  // A scrolling main axis must never let flexShrink squeeze children below
  // their natural size just because the viewport is smaller than the
  // content — that's the entire point of scrolling instead of shrinking.
  // Widening mainAvail to at least the natural content total makes
  // "leftover" in the flex-resolution pass below >= 0, which keeps every
  // shrink factor's candidate at-or-above its unclamped basis.
  if (horizontal && node.scrollsX())
    mainAvail =
        std::max(mainAvail, node.computed.contentW - pad.left - pad.right);
  if (!horizontal && node.scrollsY())
    mainAvail =
        std::max(mainAvail, node.computed.contentH - pad.top - pad.bottom);

  size_t n = node.children.size();
  bool wrap = node.style.flexWrap == FlexWrap::Wrap;
  std::vector<size_t> flowIdx;
  flowIdx.reserve(node.children.size());
  for (size_t i = 0; i < node.children.size(); ++i) {
    const Style &cs = node.children[i].style;
    if (cs.position != Position::Absolute &&
        resolveDynamic(cs.display, node.children[i].computed.resolvedDisplay) !=
            Display::None)
      flowIdx.push_back(i);
  }
  n = flowIdx.size();
  std::vector<float> basis(n), cross(n), mMainS(n), mMainE(n), mCrossS(n),
      mCrossE(n), minMain(n), maxMain(n), marginMain(n);

  for (size_t k = 0; k < n; ++k) {
    View &c = node.children[flowIdx[k]];
    Natural cn = measureNatural(c, contentW, contentH, true, true);
    const EdgeInsets &cMargin =
        resolveDynamic(c.style.margin, c.computed.resolvedMargin);
    basis[k] = horizontal ? cn.w : cn.h;
    cross[k] = horizontal ? cn.h : cn.w;
    mMainS[k] = horizontal ? cMargin.left : cMargin.top;
    mMainE[k] = horizontal ? cMargin.right : cMargin.bottom;
    mCrossS[k] = horizontal ? cMargin.top : cMargin.left;
    mCrossE[k] = horizontal ? cMargin.bottom : cMargin.right;
    minMain[k] = horizontal ? c.style.minWidth : c.style.minHeight;
    maxMain[k] = horizontal ? c.style.maxWidth : c.style.maxHeight;
    marginMain[k] = mMainS[k] + mMainE[k];
  }

  // ---- Line breaking ----
  // With wrap disabled this is always one line spanning every child (the
  // original single-line behavior, byte-for-byte). With wrap enabled,
  // children are greedily packed onto a line until the next child's basis
  // would overflow mainAvail, at which point a new line starts. A line
  // always takes at least one child, even an oversized one, so a single
  // giant child can't stall the packer.
  struct Line {
    size_t begin, end; // half-open [begin, end) into node.children
  };
  std::vector<Line> lines;
  if (!wrap) {
    lines.push_back({0, n});
  } else {
    size_t start = 0;
    float used = 0;
    for (size_t i = 0; i < n; ++i) {
      float itemMain = basis[i] + marginMain[i];
      float withGap = (i > start) ? node.style.gap : 0.0f;
      if (i > start && used + withGap + itemMain > mainAvail) {
        lines.push_back({start, i});
        start = i;
        used = itemMain;
      } else {
        used += withGap + itemMain;
      }
    }
    lines.push_back({start, n});
  }

  // ---- Per-line main-axis flex resolution ----
  // Resolve flexGrow/flexShrink into final main-axis sizes, honoring each
  // child's own min/max — this is CSS flexbox's "resolve flexible lengths"
  // algorithm, scoped to one line's children at a time. A single pass
  // (basis + share of leftover, then clamp) would silently drop whatever a
  // clamped child couldn't absorb; instead, any item whose share would
  // violate its own bound gets frozen at that bound and removed from the
  // pool, and the remaining free space is recalculated and redistributed
  // among the still-flexible siblings. Repeats until nothing new freezes
  // (at most one extra item freezes per pass, so ln+1 passes always
  // suffices). Also tracks each line's cross size (max child cross extent)
  // for the cross-axis distribution pass below.
  std::vector<float> finalMain(n);
  std::vector<float> lineCross(lines.size());
  for (size_t li = 0; li < lines.size(); ++li) {
    size_t lb = lines[li].begin, le = lines[li].end;
    size_t ln = le - lb;
    std::vector<bool> frozen(ln, false);
    std::vector<float> lineFinal(ln);
    float gapTotal = ln > 1 ? node.style.gap * (ln - 1) : 0.0f;

    for (size_t pass = 0; pass <= ln; ++pass) {
      float used = gapTotal, gsum = 0, ssum = 0;
      for (size_t k = 0; k < ln; ++k) {
        size_t i = lb + k;
        used += (frozen[k] ? lineFinal[k] : basis[i]) + marginMain[i];
        if (!frozen[k]) {
          gsum += node.children[flowIdx[i]].style.flexGrow;
          ssum += node.children[flowIdx[i]].style.flexShrink;
        }
      }
      float leftover = mainAvail - used;
      if (leftover == 0 || (leftover > 0 && gsum <= 0) ||
          (leftover < 0 && ssum <= 0)) {
        for (size_t k = 0; k < ln; ++k)
          if (!frozen[k])
            lineFinal[k] =
                clampSize(basis[lb + k], minMain[lb + k], maxMain[lb + k]);
        break;
      }
      bool frozeAny = false;
      for (size_t k = 0; k < ln; ++k) {
        if (frozen[k])
          continue;
        size_t i = lb + k;
        const Style &cs = node.children[flowIdx[i]].style;
        float extra = leftover > 0 ? leftover * (cs.flexGrow / gsum)
                                   : leftover * (cs.flexShrink / ssum);
        float candidate = std::max(0.0f, basis[i] + extra);
        float clamped = clampSize(candidate, minMain[i], maxMain[i]);
        lineFinal[k] = clamped;
        if (clamped != candidate) {
          frozen[k] = true;
          frozeAny = true;
        }
      }
      if (!frozeAny)
        break; // this pass's candidates all satisfied their bounds — done
    }

    float maxCross = 0;
    for (size_t k = 0; k < ln; ++k) {
      size_t i = lb + k;
      finalMain[i] = lineFinal[k];
      maxCross = std::max(maxCross, cross[i] + mCrossS[i] + mCrossE[i]);
    }
    lineCross[li] = maxCross;
  }

  // ---- Distribute lines along the cross axis (align-content) ----
  // With exactly one line this collapses to the old behavior: Stretch
  // grows that line to fill crossAvail (matching the previous unconditional
  // stretch-to-container-cross-size), everything else just packs the one
  // line at the start.
  size_t numLines = lines.size();
  float lineGapTotal = numLines > 1 ? node.style.gap * (numLines - 1) : 0.0f;
  float linesTotal = lineGapTotal;
  for (float lc : lineCross)
    linesTotal += lc;
  float crossFree = std::max(0.0f, crossAvail - linesTotal);

  std::vector<float> lineOffset(numLines), lineSize(numLines);
  float crossStart = 0, crossBetween = node.style.gap;
  switch (node.style.alignContent) {
  case AlignContent::Start:
    lineSize = lineCross;
    break;
  case AlignContent::End:
    crossStart = crossFree;
    lineSize = lineCross;
    break;
  case AlignContent::Center:
    crossStart = crossFree / 2;
    lineSize = lineCross;
    break;
  case AlignContent::SpaceBetween:
    if (numLines > 1)
      crossBetween += crossFree / (numLines - 1);
    lineSize = lineCross;
    break;
  case AlignContent::SpaceAround: {
    float each = numLines ? crossFree / numLines : 0;
    crossStart = each / 2;
    crossBetween += each;
    lineSize = lineCross;
    break;
  }
  case AlignContent::SpaceEvenly: {
    float each = crossFree / (numLines + 1);
    crossStart = each;
    crossBetween += each;
    lineSize = lineCross;
    break;
  }
  case AlignContent::Stretch: {
    float extra = numLines ? crossFree / numLines : 0;
    for (size_t li = 0; li < numLines; ++li)
      lineSize[li] = lineCross[li] + extra;
    break;
  }
  }
  {
    float pos = crossStart;
    for (size_t li = 0; li < numLines; ++li) {
      lineOffset[li] = pos;
      pos += lineSize[li] + crossBetween;
    }
  }

  // ---- Per-line: justify main axis, align children within the line's
  // cross extent, then recurse ----
  for (size_t li = 0; li < numLines; ++li) {
    size_t lb = lines[li].begin, le = lines[li].end;
    size_t ln = le - lb;
    float lineCrossAvail = lineSize[li];
    float lineCrossPos = (horizontal ? contentY : contentX) + lineOffset[li];

    float totalUsed = 0;
    for (size_t k = 0; k < ln; ++k) {
      size_t i = lb + k;
      totalUsed += finalMain[i] + mMainS[i] + mMainE[i];
      if (k + 1 < ln)
        totalUsed += node.style.gap;
    }
    float freeSpace = std::max(0.0f, mainAvail - totalUsed);
    float startOffset = 0, between = node.style.gap;
    switch (node.style.justifyContent) {
    case Justify::Start:
      break;
    case Justify::End:
      startOffset = freeSpace;
      break;
    case Justify::Center:
      startOffset = freeSpace / 2;
      break;
    case Justify::SpaceBetween:
      if (ln > 1)
        between += freeSpace / (ln - 1);
      break;
    case Justify::SpaceAround: {
      float each = ln ? freeSpace / ln : 0;
      startOffset = each / 2;
      between += each;
      break;
    }
    case Justify::SpaceEvenly: {
      float each = freeSpace / (ln + 1);
      startOffset = each;
      between += each;
      break;
    }
    }

    float cursor = (horizontal ? contentX : contentY) + startOffset;
    for (size_t k = 0; k < ln; ++k) {
      size_t i = lb + k;
      View &ch = node.children[flowIdx[i]];
      cursor += mMainS[i];

      bool explicitCross =
          horizontal
              ? resolveDynamic(ch.style.height, ch.computed.resolvedHeight)
                        .kind != Size::Kind::Fit
              : resolveDynamic(ch.style.width, ch.computed.resolvedWidth)
                        .kind != Size::Kind::Fit;
      float finalCross = cross[i];
      if (node.style.alignItems == Align::Stretch && !explicitCross)
        finalCross = std::max(0.0f, lineCrossAvail - mCrossS[i] - mCrossE[i]);

      float minCross = horizontal ? ch.style.minHeight : ch.style.minWidth;
      float maxCross = horizontal ? ch.style.maxHeight : ch.style.maxWidth;
      finalCross = clampSize(finalCross, minCross, maxCross);

      float crossOffset;
      switch (node.style.alignItems) {
      case Align::End:
        crossOffset = lineCrossAvail - finalCross - mCrossE[i];
        break;
      case Align::Center:
        crossOffset = (lineCrossAvail - finalCross) / 2;
        break;
      default:
        crossOffset = mCrossS[i];
        break; // Start & Stretch
      }

      float cx = horizontal ? cursor : lineCrossPos + crossOffset;
      float cy = horizontal ? lineCrossPos + crossOffset : cursor;
      float cw = horizontal ? finalMain[i] : finalCross;
      float chh = horizontal ? finalCross : finalMain[i];

      placeNode(ch, cx, cy, cw, chh);
      cursor += finalMain[i] + mMainE[i] + between;
    }
  }

  // ---- Position::Absolute children ----
  // Placed against this node's content box, entirely independent of the
  // flex distribution above. Sizing reuses measureNatural: Fixed/
  // Percentage/Full resolve normally against contentW/contentH (always
  // definite here, since this node's own box is already finalized);
  // Fit falls back to natural content size unless both opposing edges
  // are set, in which case size is derived from them (CSS's "left+right
  // implies width" rule).
  for (auto &ch : node.children) {
    if (ch.style.position != Position::Absolute ||
        resolveDynamic(ch.style.display, ch.computed.resolvedDisplay) ==
            Display::None)
      continue;
    const Style &cs = ch.style;
    const Size &csWidth = resolveDynamic(cs.width, ch.computed.resolvedWidth);
    const Size &csHeight =
        resolveDynamic(cs.height, ch.computed.resolvedHeight);
    const EdgeInsets &csMargin =
        resolveDynamic(cs.margin, ch.computed.resolvedMargin);
    float csLeft = resolveDynamic(cs.left, ch.computed.resolvedLeft);
    float csTop = resolveDynamic(cs.top, ch.computed.resolvedTop);
    float csRight = resolveDynamic(cs.right, ch.computed.resolvedRight);
    float csBottom = resolveDynamic(cs.bottom, ch.computed.resolvedBottom);
    bool hasL = !std::isnan(csLeft), hasR = !std::isnan(csRight);
    bool hasT = !std::isnan(csTop), hasB = !std::isnan(csBottom);

    Natural probe = measureNatural(ch, contentW, contentH, true, true);
    float aw = (csWidth.kind == Size::Kind::Fit && hasL && hasR)
                   ? contentW - csLeft - csRight
                   : probe.w;
    float ah = (csHeight.kind == Size::Kind::Fit && hasT && hasB)
                   ? contentH - csTop - csBottom
                   : probe.h;
    aw = clampSize(aw, cs.minWidth, cs.maxWidth);
    ah = clampSize(ah, cs.minHeight, cs.maxHeight);

    float ax = hasL   ? contentX + csLeft + csMargin.left
               : hasR ? contentX + contentW - csRight - csMargin.right - aw
                      : contentX + csMargin.left;
    float ay = hasT   ? contentY + csTop + csMargin.top
               : hasB ? contentY + contentH - csBottom - csMargin.bottom - ah
                      : contentY + csMargin.top;

    placeNode(ch, ax, ay, aw, ah);
  }
}

} // namespace liteui_layout
