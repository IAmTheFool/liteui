#pragma once

#include <limits>
#include <optional>

#include "liteui/core/color.hpp"
#include "liteui/core/dynamic.hpp"
#include "liteui/core/events.hpp"

// Width (vertical bar) / height (horizontal bar) of a scrollbar's track, in
// pixels. Shared between the layout engine (which reserves this much space
// out of a scroll container's content box on whichever edges show a bar)
// and both renderers (which draw the track/thumb at exactly this size) —
// keeping it in one place means layout and painting can never disagree
// about how much room a bar takes up.
constexpr float kScrollbarThickness = 12.0f;

// A size along one axis. Fixed/Percentage are self-explanatory; Fit sizes
// to the sum/max of children (like CSS's "auto" on a flex item); Full fills
// whatever space the parent gives along that axis (like width: 100%, but
// resolved from available space rather than the parent's own size).
struct Size {
  enum class Kind { Fixed, Percentage, Fit, Full };
  Kind kind = Kind::Fit;
  float value = 0; // pixels for Fixed, 0-100 for Percentage; unused otherwise

  static Size pixel(float v) { return {Kind::Fixed, v}; }
  static Size percentage(float v) { return {Kind::Percentage, v}; }
  static Size fit() { return {Kind::Fit, 0}; }
  static Size full() { return {Kind::Full, 0}; }
};

enum class FlexDirection { Row, Column };
enum class Justify {
  Start,
  End,
  Center,
  SpaceBetween,
  SpaceAround,
  SpaceEvenly
};

enum class Align { Start, End, Center, Stretch };

// Whether children that overflow the main axis wrap onto additional lines.
enum class FlexWrap { NoWrap, Wrap };

// How multiple flex lines are distributed along the cross axis. Only
// meaningful when FlexWrap::Wrap actually produces more than one line;
// with a single line this reduces to Stretch filling crossAvail (matching
// the old un-wrapped behavior) or the others packing that one line at the
// start.
enum class AlignContent {
  Start,
  End,
  Center,
  SpaceBetween,
  SpaceAround,
  SpaceEvenly,
  Stretch
};

struct EdgeInsets {
  float top = 0, right = 0, bottom = 0, left = 0;
  static EdgeInsets all(float v) { return {v, v, v, v}; }
  bool operator==(const EdgeInsets &) const = default;
};

enum class Position { Static, Absolute };

// display:none analog — a false-y node is skipped entirely by layout,
// paint, and hit-testing, everywhere Position::Absolute is already
// skipped for being "out of flow". Space is NOT reserved.
enum class Display { Flex, None };

// visibility:hidden analog — layout still reserves the node's space and
// siblings flow around it normally; only paint/hit-test/hover skip it.
enum class Visibility { Visible, Hidden };

// CSS-style overflow behavior for one axis of a container. Visible (the
// default) behavior: children are never clipped and never
// scroll, regardless of how big they get. Hidden clips children to the
// container's box but offers no scrollbar/interaction. Scroll always
// clips *and* always shows that axis's scrollbar, even if content
// currently fits. Auto clips and shows the scrollbar only when content
// actually exceeds the viewport on that axis.
enum class Overflow { Visible, Hidden, Scroll, Auto };

struct Style {
  Dynamic<Size> width = Size::fit();
  Dynamic<Size> height = Size::fit();

  // Clamp bounds applied (in pixels) after width/height above are resolved.
  // Defaults impose no constraint. maxWidth < minWidth (or the height
  // equivalent) is treated as maxWidth == minWidth rather than producing a
  // negative range.
  float minWidth = 0;
  float maxWidth = std::numeric_limits<float>::infinity();
  float minHeight = 0;
  float maxHeight = std::numeric_limits<float>::infinity();

  Dynamic<EdgeInsets> margin;
  Dynamic<EdgeInsets> padding;

  FlexDirection direction = FlexDirection::Row;
  Justify justifyContent = Justify::Start;
  Align alignItems = Align::Stretch;
  float gap = 0;
  FlexWrap flexWrap = FlexWrap::NoWrap;
  AlignContent alignContent = AlignContent::Stretch;

  float flexGrow = 0;
  float flexShrink = 1;

  Dynamic<Color> backgroundColor = Color{0, 0, 0, 0};
  Dynamic<float> borderWidth = 0.0f;
  Dynamic<Color> borderColor = Color{0, 0, 0};
  Dynamic<float> borderRadius = 0.0f;

  // Applied instead of backgroundColor while the pointer is over this
  // view. Set directly by the app; isHovered itself is derived
  // automatically by LiteUI::updateHover from pointer position, never
  // app-sourced.
  std::optional<Color> hoverColor;

  // The mouse cursor while the pointer is over this view. Inherited: a view
  // with Cursor::Inherit (the default) shows its parent's cursor, so setting
  // it once on a container covers everything inside. While a view holds
  // pointer capture (a press with an onPointerDown) the
  // capture target's cursor is shown wherever the pointer goes, so a drag
  // keeps its "grabbing"/resize cursor outside the view. A window-edge resize
  // handle still wins over this. Accepts a plain value or a callback, like
  // the other Dynamic<> style fields:
  //   v.style.cursor = Cursor::Pointer;
  //   v.style.cursor = [&] { return tool == Tool::Brush ? Cursor::Crosshair
  //                                                      : Cursor::Default; };
  Dynamic<Cursor> cursor = Cursor::Inherit;

  // Absolute children are pulled out of flex distribution entirely and
  // placed against the parent's content box using left/top/right/bottom.
  // NaN means "unset" for each edge. If width/height is Fit and both
  // opposing edges are set, size is derived from them (contentW - left -
  // right); otherwise size resolves normally (Fixed/Percentage/Fit/Full)
  // against the containing block, same as an in-flow child would.
  Position position = Position::Static;
  Dynamic<float> left = std::numeric_limits<float>::quiet_NaN();
  Dynamic<float> top = std::numeric_limits<float>::quiet_NaN();
  Dynamic<float> right = std::numeric_limits<float>::quiet_NaN();
  Dynamic<float> bottom = std::numeric_limits<float>::quiet_NaN();
  Dynamic<int> zIndex = 0;

  // When either axis is non-Visible, this view becomes a scroll container:
  // its children are measured at their natural size (not squeezed to fit)
  // and clipped+offset by the view's live scroll position. See
  // View::Computed::scrollX/scrollY and the "Scrolling" section of the
  // layout engine below for how the two axes are handled independently.
  Overflow overflowX = Overflow::Visible;
  Overflow overflowY = Overflow::Visible;
  bool contentPanEnabled = true;
  bool wheelScrollEnabled = true;

  Dynamic<std::optional<Color>> scrollTrackColor;
  Dynamic<std::optional<Color>> scrollThumbColor;
  bool scrollbarAutoHide = false;
  Dynamic<Display> display = Display::Flex;
  Dynamic<Visibility> visibility = Visibility::Visible;
  bool escapeClip = false; // absolute: ignore scrollable ancestors' clip
};
