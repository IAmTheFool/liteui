// platform/wayland/keymap.cpp

#include "platform/wayland/keymap.hpp"

Key xkbKeysymToKey(xkb_keysym_t sym) {
  if (sym >= XKB_KEY_a && sym <= XKB_KEY_z)
    return static_cast<Key>(static_cast<int>(Key::A) + (sym - XKB_KEY_a));
  if (sym >= XKB_KEY_A && sym <= XKB_KEY_Z)
    return static_cast<Key>(static_cast<int>(Key::A) + (sym - XKB_KEY_A));
  if (sym >= XKB_KEY_0 && sym <= XKB_KEY_9)
    return static_cast<Key>(static_cast<int>(Key::N0) + (sym - XKB_KEY_0));
  if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12)
    return static_cast<Key>(static_cast<int>(Key::F1) + (sym - XKB_KEY_F1));
  switch (sym) {
  case XKB_KEY_Return:
  case XKB_KEY_KP_Enter:
    return Key::Enter;
  case XKB_KEY_Escape:
    return Key::Escape;
  case XKB_KEY_BackSpace:
    return Key::Backspace;
  case XKB_KEY_Tab:
    return Key::Tab;
  case XKB_KEY_space:
    return Key::Space;
  case XKB_KEY_Delete:
    return Key::Delete;
  case XKB_KEY_Left:
    return Key::Left;
  case XKB_KEY_Right:
    return Key::Right;
  case XKB_KEY_Up:
    return Key::Up;
  case XKB_KEY_Down:
    return Key::Down;
  case XKB_KEY_Home:
    return Key::Home;
  case XKB_KEY_End:
    return Key::End;
  case XKB_KEY_Prior:
    return Key::PageUp;
  case XKB_KEY_Next:
    return Key::PageDown;
  case XKB_KEY_Shift_L:
  case XKB_KEY_Shift_R:
    return Key::Shift;
  case XKB_KEY_Control_L:
  case XKB_KEY_Control_R:
    return Key::Control;
  case XKB_KEY_Alt_L:
  case XKB_KEY_Alt_R:
    return Key::Alt;
  case XKB_KEY_Super_L:
  case XKB_KEY_Super_R:
    return Key::Super;
  case XKB_KEY_minus:
    return Key::Minus;
  case XKB_KEY_equal:
    return Key::Equal;
  case XKB_KEY_bracketleft:
    return Key::LeftBracket;
  case XKB_KEY_bracketright:
    return Key::RightBracket;
  case XKB_KEY_backslash:
    return Key::Backslash;
  case XKB_KEY_semicolon:
    return Key::Semicolon;
  case XKB_KEY_apostrophe:
    return Key::Quote;
  case XKB_KEY_comma:
    return Key::Comma;
  case XKB_KEY_period:
    return Key::Period;
  case XKB_KEY_slash:
    return Key::Slash;
  case XKB_KEY_grave:
    return Key::Grave;
  default:
    return Key::Unknown;
  }
}
