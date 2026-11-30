#pragma once

#include <cstdint>

// Which button an event refers to (a pen tip or finger counts as Left). Keys
// the per-button press tracking in the pointer router and selects which of a
// View's onClick / onAuxClick / onContextMenu gets fired.
//
// `None` is what PointerEvent::button holds on events where no button
// changed state (moves, wheel, enter/leave). It is deliberately LAST so the
// numeric values of Left/Middle/Right (used as array indices) are unchanged.
enum class MouseButton { Left, Middle, Right, None };

// Bit for a button in PointerEvent::buttons (Left = 1, Middle = 2, Right = 4;
// None = 0). Note this is NOT the DOM's `buttons` bit order (which puts
// right before middle) — it simply follows the enum order.
constexpr uint8_t buttonBit(MouseButton b) {
  return b == MouseButton::None
             ? uint8_t{0}
             : static_cast<uint8_t>(1u << static_cast<int>(b));
}

// Logical key identity, independent of platform scancode/VK. Extend as
// needed — this covers what a typical text field / shortcut system wants.
enum class Key {
  Unknown = 0,
  A,
  B,
  C,
  D,
  E,
  F,
  G,
  H,
  I,
  J,
  K,
  L,
  M,
  N,
  O,
  P,
  Q,
  R,
  S,
  T,
  U,
  V,
  W,
  X,
  Y,
  Z,
  N0,
  N1,
  N2,
  N3,
  N4,
  N5,
  N6,
  N7,
  N8,
  N9,
  F1,
  F2,
  F3,
  F4,
  F5,
  F6,
  F7,
  F8,
  F9,
  F10,
  F11,
  F12,
  Enter,
  Escape,
  Backspace,
  Tab,
  Space,
  Delete,
  Left,
  Right,
  Up,
  Down,
  Home,
  End,
  PageUp,
  PageDown,
  Shift,
  Control,
  Alt,
  Super,
  Minus,
  Equal,
  LeftBracket,
  RightBracket,
  Backslash,
  Semicolon,
  Quote,
  Comma,
  Period,
  Slash,
  Grave,
};

struct KeyModifiers {
  bool shift = false, ctrl = false, alt = false, super = false;
  bool operator==(const KeyModifiers &) const = default;
};

struct KeyEvent {
  Key key = Key::Unknown;
  KeyModifiers mods;
};
