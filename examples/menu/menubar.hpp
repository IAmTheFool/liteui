// menubar.hpp — pull-down menus (File, Edit, Selection, ...) for a top bar.
//
// LiteUI only gives us Views, so a menu bar is built here, in the app layer,
// out of ordinary Views:
//
//   * headers  [File][Edit][Selection]   live inside the top bar (in flow)
//   * a dimmed-nothing "backdrop"        swallows the click that dismisses a menu
//   * one dropdown panel per menu        absolute, positioned under its header
//
// Usage (see main.cpp):
//
//   std::vector<Menu> menus = { {"File", {...}}, {"Edit", {...}} };
//   auto st = std::make_shared<MenuState>(menus.size());
//
//   root.addChild(makeTopBar("My App", makeMenuHeaders(menus, st),
//                            [st] { st->close(); }));
//   ...your content...
//   addMenuOverlay(root, menus, st);        // LAST, so it draws on top
//
//   LiteUI ui("My App", 800, 500);
//   installMenuShortcuts(ui, menus, st);    // accelerators + Esc to close
//
// Behaviour: press a header to open it, press it again to close it; while one
// is open, hovering another header switches to it. Click an item to run it,
// click anywhere else (or press Esc) to dismiss.
#pragma once

#include <liteui/liteui.hpp>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct MenuItem {
  std::string label;
  // Optional accelerator. When key != Key::Unknown it is shown right-aligned
  // in the menu AND bound as a global shortcut by installMenuShortcuts().
  Key key = Key::Unknown;
  KeyModifiers mods{};
  std::function<void()> action;
  std::function<bool()> enabled; // empty = always enabled
  std::function<bool()> checked; // empty = no check mark column content
  bool separator = false;

  MenuItem() = default;
  MenuItem(std::string label_, Key key_ = Key::Unknown, KeyModifiers mods_ = {},
           std::function<void()> action_ = {},
           std::function<bool()> enabled_ = {},
           std::function<bool()> checked_ = {})
      : label(std::move(label_)), key(key_), mods(mods_),
        action(std::move(action_)), enabled(std::move(enabled_)),
        checked(std::move(checked_)) {}

  static MenuItem sep() {
    MenuItem m;
    m.separator = true;
    return m;
  }
};

struct Menu {
  std::string title;
  std::vector<MenuItem> items;
};

// Shared by every handler (Views are copied by addChild, so state lives in a
// shared_ptr that each lambda captures).
struct MenuState {
  int open = -1;                        // index of the open menu, -1 = none
  std::vector<float> x, y, h;           // header boxes in window coordinates
  explicit MenuState(size_t menuCount)
      : x(menuCount, 0.f), y(menuCount, 0.f), h(menuCount, 0.f) {}
  void close() { open = -1; }
};

namespace menubar_detail {
inline const Color kPanelBg{37, 37, 41};
inline const Color kPanelBorder{72, 72, 78};
inline const Color kHeaderHover{70, 70, 75};
inline const Color kItemHover{9, 71, 113};
inline const Color kText{225, 225, 225};
inline const Color kTextDim{120, 120, 125};
inline const Color kShortcut{150, 150, 155};

inline std::string keyName(Key k) {
  if (k >= Key::A && k <= Key::Z)
    return std::string(1, char('A' + (int(k) - int(Key::A))));
  if (k >= Key::N0 && k <= Key::N9)
    return std::string(1, char('0' + (int(k) - int(Key::N0))));
  if (k >= Key::F1 && k <= Key::F12)
    return "F" + std::to_string(1 + int(k) - int(Key::F1));
  switch (k) {
  case Key::Enter: return "Enter";
  case Key::Escape: return "Esc";
  case Key::Backspace: return "Backspace";
  case Key::Tab: return "Tab";
  case Key::Space: return "Space";
  case Key::Delete: return "Del";
  case Key::Left: return "Left";
  case Key::Right: return "Right";
  case Key::Up: return "Up";
  case Key::Down: return "Down";
  case Key::Home: return "Home";
  case Key::End: return "End";
  case Key::PageUp: return "PgUp";
  case Key::PageDown: return "PgDn";
  case Key::Minus: return "-";
  case Key::Equal: return "=";
  case Key::Comma: return ",";
  case Key::Period: return ".";
  case Key::Slash: return "/";
  default: return "";
  }
}

inline std::string shortcutText(const MenuItem &it) {
  if (it.key == Key::Unknown)
    return "";
  std::string s;
  if (it.mods.ctrl) s += "Ctrl+";
  if (it.mods.alt) s += "Alt+";
  if (it.mods.shift) s += "Shift+";
  if (it.mods.super) s += "Super+";
  return s + keyName(it.key);
}

inline bool isEnabled(const MenuItem &it) { return !it.enabled || it.enabled(); }

inline View makeSeparator() {
  View line;
  line.style.height = Size::pixel(1);
  line.style.flexShrink = 0;
  line.style.margin = EdgeInsets{4, 6, 4, 6};
  line.style.backgroundColor = kPanelBorder;
  return line;
}

inline View makeItem(const MenuItem &it, std::shared_ptr<MenuState> st) {
  if (it.separator)
    return makeSeparator();

  // Check-mark column, kept even when empty so labels line up.
  Text mark;
  mark.fontSize = 13;
  mark.label = std::function<std::string()>([chk = it.checked] {
    return (chk && chk()) ? std::string("\u2713") : std::string();
  });
  mark.color = kText;
  View markBox;
  markBox.style.width = Size::pixel(18);
  markBox.style.flexShrink = 0;
  markBox.addChild(mark);

  Text label;
  label.label = std::function<std::string()>([s = it.label] { return s; });
  label.fontSize = 13;
  label.color = std::function<Color()>(
      [it] { return isEnabled(it) ? kText : kTextDim; });

  View left;
  left.style.direction = FlexDirection::Row;
  left.style.alignItems = Align::Center;
  left.addChild(std::move(markBox));
  left.addChild(std::move(label));

  Text accel;
  accel.label = std::function<std::string()>(
      [s = shortcutText(it)] { return s; });
  accel.fontSize = 12;
  accel.color = kShortcut;

  View row;
  row.style.direction = FlexDirection::Row;
  row.style.alignItems = Align::Center;
  row.style.justifyContent = Justify::SpaceBetween;
  row.style.gap = 28;
  row.style.height = Size::pixel(28);
  row.style.flexShrink = 0;
  row.style.padding = EdgeInsets{0, 12, 0, 6};
  row.style.borderRadius = 4.0f;
  row.style.hoverColor = kItemHover;
  row.addChild(std::move(left));
  row.addChild(std::move(accel));

  // A disabled view is transparent to pointer events, so a click on it falls
  // through to the panel (which swallows it) and the menu simply stays open.
  row.disabled = std::function<bool()>([it] { return !isEnabled(it); });
  // The press must be ours so the release lands on the same view -> onClick.
  row.onPointerDown = [](PointerEvent &e) { e.stopPropagation(); };
  row.onClick = [st, action = it.action] {
    st->close();
    if (action)
      action();
  };
  return row;
}
} // namespace menubar_detail

// The row of headers. Pass it to makeTopBar(). Each header records its
// window-space box so the dropdown can sit right under it.
inline View makeMenuHeaders(const std::vector<Menu> &menus,
                            std::shared_ptr<MenuState> st) {
  using namespace menubar_detail;
  View row;
  row.style.direction = FlexDirection::Row;
  row.style.alignItems = Align::Center;
  row.style.height = Size::full();
  row.style.flexShrink = 0;

  for (size_t i = 0; i < menus.size(); ++i) {
    const int idx = static_cast<int>(i);

    Text t;
    t.label = std::function<std::string()>([s = menus[i].title] { return s; });
    t.fontSize = 13;
    t.color = kText;

    View head;
    head.style.direction = FlexDirection::Row;
    head.style.alignItems = Align::Center;
    head.style.height = Size::full();
    head.style.flexShrink = 0;
    head.style.padding = EdgeInsets{0, 10, 0, 10};
    head.style.borderRadius = 4.0f;
    head.style.hoverColor = kHeaderHover;
    head.style.backgroundColor = std::function<Color()>([st, idx] {
      return st->open == idx ? kHeaderHover : Color{0, 0, 0, 0};
    });
    head.addChild(t);

    head.onLayout = [st, i](float x, float y, float, float h) {
      st->x[i] = x;
      st->y[i] = y;
      st->h[i] = h;
    };
    // Open on press, like desktop menu bars; stopPropagation keeps the press
    // from reaching the window-drag area behind.
    head.onPointerDown = [st, idx](PointerEvent &e) {
      if (e.button != MouseButton::Left)
        return;
      e.stopPropagation();
      st->open = (st->open == idx) ? -1 : idx;
    };
    // While a menu is open, sliding onto a neighbour switches to it.
    head.onPointerEnter = [st, idx](PointerEvent &) {
      if (st->open >= 0)
        st->open = idx;
    };
    row.addChild(std::move(head));
  }
  return row;
}

// Adds the backdrop and the dropdown panels to `root` as its last children.
// `barHeight` is the top bar's height; the backdrop starts below it so the
// headers stay hoverable while a menu is open. `root` must have no padding.
inline void addMenuOverlay(View &root, const std::vector<Menu> &menus,
                           std::shared_ptr<MenuState> st,
                           float barHeight = 36.0f) {
  using namespace menubar_detail;

  View backdrop;
  backdrop.style.position = Position::Absolute;
  backdrop.style.zIndex = 90;
  backdrop.style.left = 0.0f;
  backdrop.style.right = 0.0f;
  backdrop.style.top = barHeight;
  backdrop.style.bottom = 0.0f;
  backdrop.style.display = std::function<Display()>(
      [st] { return st->open >= 0 ? Display::Flex : Display::None; });
  backdrop.onPointerDown = [st](PointerEvent &e) {
    e.stopPropagation(); // the dismissing click is not passed on
    st->close();
  };
  root.addChild(std::move(backdrop));

  for (size_t i = 0; i < menus.size(); ++i) {
    const int idx = static_cast<int>(i);

    View panel;
    panel.style.position = Position::Absolute;
    panel.style.zIndex = 100;
    panel.style.direction = FlexDirection::Column;
    panel.style.minWidth = 220;
    panel.style.padding = EdgeInsets::all(4);
    panel.style.backgroundColor = kPanelBg;
    panel.style.borderColor = kPanelBorder;
    panel.style.borderWidth = 1.0f;
    panel.style.borderRadius = 6.0f;
    panel.style.left = std::function<float()>([st, i] { return st->x[i]; });
    panel.style.top =
        std::function<float()>([st, i] { return st->y[i] + st->h[i]; });
    panel.style.display = std::function<Display()>(
        [st, idx] { return st->open == idx ? Display::Flex : Display::None; });
    // Presses on the panel's padding must not fall through to the backdrop.
    panel.onPointerDown = [](PointerEvent &e) { e.stopPropagation(); };

    for (const MenuItem &it : menus[i].items)
      panel.addChild(makeItem(it, st));
    root.addChild(std::move(panel));
  }
}

// Binds every item's accelerator as a global shortcut, plus Esc to close an
// open menu (and run `onEscape`, if given). Esc is consumed even when no menu
// is open (shortcuts run before the focused view's onKeyDown), so skip this
// call if you need Esc elsewhere.
inline void installMenuShortcuts(LiteUI &ui, const std::vector<Menu> &menus,
                                 std::shared_ptr<MenuState> st,
                                 std::function<void()> onEscape = {}) {
  // Only one shortcut can own Esc, so `onEscape` lets the app dismiss its
  // own popups (selects, dialogs) in the same press.
  ui.addShortcut(KeyModifiers{}, Key::Escape, [st, onEscape] {
    st->close();
    if (onEscape)
      onEscape();
  });
  for (const Menu &m : menus)
    for (const MenuItem &it : m.items) {
      if (it.key == Key::Unknown || !it.action)
        continue;
      ui.addShortcut(it.mods, it.key, [st, it] {
        if (!menubar_detail::isEnabled(it))
          return;
        st->close();
        it.action();
      });
    }
}
