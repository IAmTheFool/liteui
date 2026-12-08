// inputs.hpp — form controls for liteui, built from plain Views.
//
// LiteUI has no widget set (it is just the View primitive), so these live in
// the app layer: checkbox, radio group, toggle, stepper, slider, select
// (dropdown), tabs, text field, button and a confirm dialog.
//
// Conventions used throughout:
//   * State lives in a std::shared_ptr<T> that the caller keeps (or just
//     reads through): addChild copies Views, so every lambda captures the
//     shared_ptr instead of a reference to a local.
//   * Dynamic fields (colors, left, display, label...) are assigned an
//     explicit std::function, so they are re-read after every event.
//   * Pointer handlers use the pointer-event model: a control that wants the
//     press for itself calls e.stopPropagation() in onPointerDown.
//   * Things that float above the page (the select's click-away backdrop,
//     the confirm dialog) are collected in an Overlays object; add it to the
//     root as the LAST children, after your content.
#pragma once

#include <liteui/liteui.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace inputs {

// ---- palette (dark, to match the top bar) ----
inline const Color kText{225, 225, 225};
inline const Color kTextDim{150, 150, 155};
inline const Color kAccent{0, 120, 212};
inline const Color kAccentHover{9, 71, 113};
inline const Color kControlBg{45, 45, 50};
inline const Color kControlHover{58, 58, 64};
inline const Color kBorder{85, 85, 92};
inline const Color kPanelBg{37, 37, 41};
inline const Color kTrack{75, 75, 82};
inline const Color kDanger{192, 57, 43};
inline const Color kDangerHover{168, 47, 35};
inline const Color kClear{0, 0, 0, 0};

// Floating pieces that must be children of the root. Add with addTo() after
// all page content (and after the menu overlay is fine, z-index decides).
struct Overlays {
  std::vector<View> views;
  std::vector<std::function<void()>> closers; // run by closeAll() (e.g. on Esc)
  void addTo(View &root) {
    for (View &v : views)
      root.addChild(v);
  }
  void closeAll() {
    for (auto &c : closers)
      c();
  }
};

// ---- small text helpers ----
inline Text makeLabel(std::string s, float size = 14, Color c = kText) {
  Text t;
  t.label = std::move(s);
  t.fontSize = size;
  t.color = c;
  return t;
}
inline Text makeDynLabel(std::function<std::string()> f, float size = 14,
                         Color c = kText) {
  Text t;
  t.label = std::move(f);
  t.fontSize = size;
  t.color = c;
  return t;
}

// A small gray heading above a control.
inline View makeSection(const std::string &heading, View control) {
  View s;
  s.style.direction = FlexDirection::Column;
  s.style.gap = 6;
  s.style.flexShrink = 0;
  s.addChild(makeLabel(heading, 12, kTextDim));
  s.addChild(std::move(control));
  return s;
}

// ============================ checkbox ============================
inline View makeCheckbox(std::shared_ptr<bool> checked, std::string label) {
  Text mark = makeDynLabel(
      [checked] { return *checked ? std::string("\u2713") : std::string(); },
      12, Color{255, 255, 255});

  View box;
  box.style.width = Size::pixel(18);
  box.style.height = Size::pixel(18);
  box.style.flexShrink = 0;
  box.style.borderWidth = 1.5f;
  box.style.borderRadius = 4.0f;
  box.style.alignItems = Align::Center;
  box.style.justifyContent = Justify::Center;
  box.style.borderColor = std::function<Color()>(
      [checked] { return *checked ? kAccent : kBorder; });
  box.style.backgroundColor = std::function<Color()>(
      [checked] { return *checked ? kAccent : kControlBg; });
  box.addChild(std::move(mark));

  View row;
  row.style.direction = FlexDirection::Row;
  row.style.alignItems = Align::Center;
  row.style.gap = 10;
  row.style.cursor = Cursor::Pointer;
  row.onClick = [checked] { *checked = !*checked; };
  row.addChild(std::move(box));
  row.addChild(makeLabel(std::move(label)));
  return row;
}

// ============================ radio group ============================
// Options are plain strings; the selected one is stored in `selected`.
inline View makeRadioGroup(const std::vector<std::string> &options,
                           std::shared_ptr<std::string> selected) {
  View group;
  group.style.direction = FlexDirection::Column;
  group.style.gap = 8;

  for (const std::string &opt : options) {
    View dot;
    dot.style.width = Size::pixel(8);
    dot.style.height = Size::pixel(8);
    dot.style.borderRadius = 4.0f;
    dot.style.backgroundColor = kAccent;
    dot.style.display = std::function<Display()>(
        [selected, opt] { return *selected == opt ? Display::Flex : Display::None; });

    View ring;
    ring.style.width = Size::pixel(18);
    ring.style.height = Size::pixel(18);
    ring.style.flexShrink = 0;
    ring.style.borderRadius = 9.0f;
    ring.style.borderWidth = 1.5f;
    ring.style.alignItems = Align::Center;
    ring.style.justifyContent = Justify::Center;
    ring.style.backgroundColor = kControlBg;
    ring.style.borderColor = std::function<Color()>(
        [selected, opt] { return *selected == opt ? kAccent : kBorder; });
    ring.addChild(std::move(dot));

    View row;
    row.style.direction = FlexDirection::Row;
    row.style.alignItems = Align::Center;
    row.style.gap = 10;
    row.style.cursor = Cursor::Pointer;
    row.onClick = [selected, opt] { *selected = opt; };
    row.addChild(std::move(ring));
    row.addChild(makeLabel(opt));
    group.addChild(std::move(row));
  }
  return group;
}

// ============================ toggle switch ============================
inline View makeToggle(std::shared_ptr<bool> on) {
  constexpr float W = 40, H = 22, T = 16, PAD = (H - T) / 2;

  View thumb;
  thumb.style.position = Position::Absolute;
  thumb.style.top = PAD;
  thumb.style.width = Size::pixel(T);
  thumb.style.height = Size::pixel(T);
  thumb.style.borderRadius = T / 2;
  thumb.style.backgroundColor = Color{255, 255, 255};
  thumb.style.left =
      std::function<float()>([on] { return *on ? W - T - PAD : PAD; });

  View track;
  track.style.width = Size::pixel(W);
  track.style.height = Size::pixel(H);
  track.style.flexShrink = 0;
  track.style.borderRadius = H / 2;
  track.style.cursor = Cursor::Pointer;
  track.style.backgroundColor =
      std::function<Color()>([on] { return *on ? kAccent : kTrack; });
  track.onClick = [on] { *on = !*on; };
  track.addChild(std::move(thumb));
  return track;
}

// ============================ button ============================
inline View makeButton(std::string label, std::function<void()> onClick,
                       Color bg = kControlBg, Color hover = kControlHover,
                       float width = 0, Color textColor = kText) {
  View b;
  b.style.height = Size::pixel(30);
  if (width > 0)
    b.style.width = Size::pixel(width);
  b.style.flexShrink = 0;
  b.style.padding = EdgeInsets{0, 14, 0, 14};
  b.style.borderRadius = 5.0f;
  b.style.backgroundColor = bg;
  b.style.hoverColor = hover;
  b.style.cursor = Cursor::Pointer;
  b.style.alignItems = Align::Center;
  b.style.justifyContent = Justify::Center;
  // Own the press, so the release lands on this view and counts as a click.
  b.onPointerDown = [](PointerEvent &e) { e.stopPropagation(); };
  b.onClick = std::move(onClick);
  b.addChild(makeLabel(std::move(label), 13, textColor));
  return b;
}

// ============================ stepper ============================
inline View makeStepper(std::shared_ptr<int> value, int lo, int hi) {
  View row;
  row.style.direction = FlexDirection::Row;
  row.style.alignItems = Align::Center;
  row.style.gap = 6;

  auto square = [](const char *glyph, std::function<void()> fn) {
    View b = makeButton(glyph, std::move(fn), kControlBg, kControlHover, 30);
    b.style.padding = EdgeInsets{};
    return b;
  };

  View num;
  num.style.width = Size::pixel(40);
  num.style.alignItems = Align::Center;
  num.style.justifyContent = Justify::Center;
  num.addChild(makeDynLabel([value] { return std::to_string(*value); }, 15));

  row.addChild(square("\u2212", [value, lo] { *value = std::max(lo, *value - 1); }));
  row.addChild(std::move(num));
  row.addChild(square("+", [value, hi] { *value = std::min(hi, *value + 1); }));
  return row;
}

// ============================ slider ============================
// Press or drag anywhere on the track. A press captures the pointer, so the
// drag keeps working outside the control. When lo < 0 < hi the fill grows
// from the zero point instead of from the left edge.
inline View makeSlider(std::shared_ptr<float> value, float lo, float hi,
                       float width = 260) {
  constexpr float T = 16;  // thumb diameter
  constexpr float R = 4;   // rail thickness
  constexpr float H = 24;  // hit-area height (easier to grab than the rail)

  auto frac = [value, lo, hi] {
    return std::clamp((*value - lo) / (hi - lo), 0.0f, 1.0f);
  };
  // Center of the thumb for a fraction, in rail coordinates.
  auto centerX = [width](float f) { return f * (width - T) + T / 2; };
  const bool bipolar = lo < 0.0f && hi > 0.0f;
  const float zeroFrac = bipolar ? (0.0f - lo) / (hi - lo) : 0.0f;

  View fill;
  fill.style.position = Position::Absolute;
  fill.style.top = 0.0f;
  fill.style.height = Size::pixel(R);
  fill.style.borderRadius = R / 2;
  fill.style.backgroundColor = kAccent;
  auto fillStart = [=] { return bipolar ? centerX(zeroFrac) : 0.0f; };
  fill.style.left = std::function<float()>(
      [=] { return std::min(fillStart(), centerX(frac())); });
  fill.style.width = std::function<Size()>(
      [=] { return Size::pixel(std::abs(centerX(frac()) - fillStart())); });

  View thumb; // no handlers: presses go to the hit area underneath
  thumb.style.position = Position::Absolute;
  thumb.style.top = -(T - R) / 2;
  thumb.style.width = Size::pixel(T);
  thumb.style.height = Size::pixel(T);
  thumb.style.borderRadius = T / 2;
  thumb.style.backgroundColor = Color{255, 255, 255};
  thumb.style.borderWidth = 2.0f;
  thumb.style.borderColor = kAccent;
  thumb.style.left = std::function<float()>([=] { return frac() * (width - T); });

  View rail;
  rail.style.width = Size::full();
  rail.style.height = Size::pixel(R);
  rail.style.borderRadius = R / 2;
  rail.style.backgroundColor = kTrack;
  rail.addChild(std::move(fill));
  rail.addChild(std::move(thumb));

  auto setFromX = [=](float x) {
    const float f = std::clamp((x - T / 2) / (width - T), 0.0f, 1.0f);
    *value = lo + f * (hi - lo);
  };

  View hit;
  hit.style.width = Size::pixel(width);
  hit.style.height = Size::pixel(H);
  hit.style.flexShrink = 0;
  hit.style.alignItems = Align::Center;
  hit.style.cursor = Cursor::Pointer;
  hit.addChild(std::move(rail));
  hit.onPointerDown = [setFromX](PointerEvent &e) {
    if (e.button != MouseButton::Left)
      return;
    e.stopPropagation(); // capture: moves keep coming while the button is held
    setFromX(e.x);       // e.x is local to `hit`
  };
  hit.onPointerMove = [setFromX](PointerEvent &e) {
    if (e.held(MouseButton::Left))
      setFromX(e.x);
  };
  return hit;
}

// ============================ select (dropdown) ============================
// The list is an absolute child of the control (so it scrolls with the page
// and escapes the scroll container's clip). Clicking anywhere else closes it
// through a transparent backdrop that goes into `ov`.
inline View makeSelect(const std::vector<std::string> &options,
                       std::shared_ptr<std::string> selected, Overlays &ov,
                       float width = 200, float topInset = 36) {
  auto open = std::make_shared<bool>(false);

  View button;
  button.style.direction = FlexDirection::Row;
  button.style.alignItems = Align::Center;
  button.style.justifyContent = Justify::SpaceBetween;
  button.style.width = Size::full();
  button.style.height = Size::pixel(32);
  button.style.padding = EdgeInsets{0, 10, 0, 10};
  button.style.borderRadius = 6.0f;
  button.style.borderWidth = 1.0f;
  button.style.borderColor = std::function<Color()>(
      [open] { return *open ? kAccent : kBorder; });
  button.style.backgroundColor = kControlBg;
  button.style.hoverColor = kControlHover;
  button.style.cursor = Cursor::Pointer;
  button.onPointerDown = [](PointerEvent &e) { e.stopPropagation(); };
  button.onClick = [open] { *open = !*open; };
  button.addChild(makeDynLabel([selected] { return *selected; }));
  button.addChild(makeDynLabel(
      [open] { return std::string(*open ? "\u25B4" : "\u25BE"); }, 12, kTextDim));

  View list;
  list.style.position = Position::Absolute;
  list.style.escapeClip = true;
  list.style.zIndex = 60;
  list.style.left = 0.0f;
  list.style.top = 36.0f;
  list.style.width = Size::pixel(width);
  list.style.direction = FlexDirection::Column;
  list.style.padding = EdgeInsets::all(4);
  list.style.backgroundColor = kPanelBg;
  list.style.borderColor = kBorder;
  list.style.borderWidth = 1.0f;
  list.style.borderRadius = 6.0f;
  list.style.display = std::function<Display()>(
      [open] { return *open ? Display::Flex : Display::None; });
  list.onPointerDown = [](PointerEvent &e) { e.stopPropagation(); };

  for (const std::string &opt : options) {
    View item;
    item.style.direction = FlexDirection::Row;
    item.style.alignItems = Align::Center;
    item.style.height = Size::pixel(28);
    item.style.flexShrink = 0;
    item.style.padding = EdgeInsets{0, 10, 0, 10};
    item.style.borderRadius = 4.0f;
    item.style.hoverColor = kAccentHover;
    item.style.cursor = Cursor::Pointer;
    item.onPointerDown = [](PointerEvent &e) { e.stopPropagation(); };
    item.onClick = [open, selected, opt] {
      *selected = opt;
      *open = false;
    };
    Text t = makeLabel(opt);
    t.color = std::function<Color()>(
        [selected, opt] { return *selected == opt ? Color{255, 255, 255} : kText; });
    t.fontWeight = FontWeight::Regular;
    item.addChild(std::move(t));
    list.addChild(std::move(item));
  }

  View wrapper; // the containing block for `list`
  wrapper.style.direction = FlexDirection::Column;
  wrapper.style.width = Size::pixel(width);
  wrapper.style.flexShrink = 0;
  wrapper.addChild(std::move(button));
  wrapper.addChild(std::move(list));

  View backdrop;
  backdrop.style.position = Position::Absolute;
  backdrop.style.zIndex = 55;
  backdrop.style.left = 0.0f;
  backdrop.style.right = 0.0f;
  backdrop.style.top = topInset; // keep the top bar usable
  backdrop.style.bottom = 0.0f;
  backdrop.style.display = std::function<Display()>(
      [open] { return *open ? Display::Flex : Display::None; });
  backdrop.onPointerDown = [open](PointerEvent &e) {
    e.stopPropagation(); // the dismissing click is not passed on
    *open = false;
  };
  ov.views.push_back(std::move(backdrop));
  ov.closers.push_back([open] { *open = false; });
  return wrapper;
}

// ============================ tabs ============================
inline View makeTabs(const std::vector<std::string> &titles,
                     const std::vector<std::string> &bodies,
                     std::shared_ptr<int> active, float width = 300) {
  View bar;
  bar.style.direction = FlexDirection::Row;
  bar.style.gap = 4;

  View host;
  host.style.direction = FlexDirection::Column;
  host.style.padding = EdgeInsets::all(12);
  host.style.borderRadius = 6.0f;
  host.style.backgroundColor = kControlBg;

  for (size_t i = 0; i < titles.size(); ++i) {
    const int idx = static_cast<int>(i);

    View tab;
    tab.style.padding = EdgeInsets{6, 12, 6, 12};
    tab.style.borderRadius = 5.0f;
    tab.style.cursor = Cursor::Pointer;
    tab.style.hoverColor = kControlHover;
    tab.style.backgroundColor = std::function<Color()>(
        [active, idx] { return *active == idx ? kControlBg : kClear; });
    tab.onClick = [active, idx] { *active = idx; };
    Text t = makeLabel(titles[i], 13);
    t.color = std::function<Color()>(
        [active, idx] { return *active == idx ? kText : kTextDim; });
    tab.addChild(std::move(t));
    bar.addChild(std::move(tab));

    // Every panel exists; only the active one is displayed.
    View panel;
    panel.style.display = std::function<Display()>(
        [active, idx] { return *active == idx ? Display::Flex : Display::None; });
    Text body = makeLabel(i < bodies.size() ? bodies[i] : std::string(), 13);
    body.wrap = TextWrap::Wrap;
    body.style.width = Size::full();
    panel.addChild(std::move(body));
    host.addChild(std::move(panel));
  }

  View root;
  root.style.direction = FlexDirection::Column;
  root.style.width = Size::pixel(width);
  root.style.gap = 6;
  root.style.flexShrink = 0;
  root.addChild(std::move(bar));
  root.addChild(std::move(host));
  return root;
}

// ============================ text field ============================
// Wraps TextInput (caret, typing, paste are built in). Read the live text
// through `onChange`, or keep the TextInput's `state` yourself if you need it.
inline View makeTextField(const std::string &initial,
                          const std::string &placeholder,
                          std::function<void(const std::string &)> onChange = {},
                          float width = 260) {
  TextInput f;
  f.style.width = Size::pixel(width);
  f.style.height = Size::pixel(32);
  f.style.borderWidth = 1.0f;
  f.style.borderRadius = 6.0f;
  f.style.backgroundColor = kControlBg;
  f.text = initial;
  f.placeholder = placeholder;
  f.fontSize = 14;
  f.leftPadding = 10;
  f.textColor = kText;
  f.placeholderColor = Color{120, 120, 126};
  f.caretColor = Color{235, 235, 235};
  f.borderColor = kBorder;
  f.focusedBorderColor = kAccent;
  f.onChange = std::move(onChange);

  View wrapper;
  wrapper.style.flexShrink = 0;
  wrapper.addChild(std::move(f));
  return wrapper;
}

// ============================ confirm dialog ============================
// Modal: a dimmed backdrop over the whole window (top bar included) with a
// centered box. Set *open = true to show it; backdrop click, Cancel, or
// ov.closeAll() dismiss it; Confirm runs onConfirm and then closes.
inline void addConfirmDialog(Overlays &ov, std::shared_ptr<bool> open,
                             const std::string &title,
                             const std::string &message,
                             const std::string &confirmLabel,
                             std::function<void()> onConfirm) {
  Text msg = makeLabel(message, 13, kTextDim);
  msg.wrap = TextWrap::Wrap;
  msg.style.width = Size::full();

  View buttons;
  buttons.style.direction = FlexDirection::Row;
  buttons.style.justifyContent = Justify::End;
  buttons.style.gap = 8;
  buttons.addChild(makeButton("Cancel", [open] { *open = false; },
                              kControlBg, kControlHover, 84));
  buttons.addChild(makeButton(
      confirmLabel,
      [open, onConfirm = std::move(onConfirm)] {
        *open = false;
        if (onConfirm)
          onConfirm();
      },
      kDanger, kDangerHover, 100, Color{255, 255, 255}));

  View box;
  box.style.direction = FlexDirection::Column;
  box.style.width = Size::pixel(340);
  box.style.padding = EdgeInsets::all(20);
  box.style.gap = 14;
  box.style.backgroundColor = kPanelBg;
  box.style.borderColor = kBorder;
  box.style.borderWidth = 1.0f;
  box.style.borderRadius = 8.0f;
  box.onPointerDown = [](PointerEvent &e) { e.stopPropagation(); };
  Text heading = makeLabel(title, 17);
  heading.fontWeight = FontWeight::SemiBold;
  box.addChild(std::move(heading));
  box.addChild(std::move(msg));
  box.addChild(std::move(buttons));

  View backdrop;
  backdrop.style.position = Position::Absolute;
  backdrop.style.zIndex = 200;
  backdrop.style.left = 0.0f;
  backdrop.style.right = 0.0f;
  backdrop.style.top = 0.0f;
  backdrop.style.bottom = 0.0f;
  backdrop.style.backgroundColor = Color{0, 0, 0, 130};
  backdrop.style.alignItems = Align::Center;
  backdrop.style.justifyContent = Justify::Center;
  backdrop.style.display = std::function<Display()>(
      [open] { return *open ? Display::Flex : Display::None; });
  backdrop.onPointerDown = [open](PointerEvent &e) {
    e.stopPropagation(); // click outside the box = cancel
    *open = false;
  };
  backdrop.addChild(std::move(box));
  ov.views.push_back(std::move(backdrop));
  ov.closers.push_back([open] { *open = false; });
}

} // namespace inputs
