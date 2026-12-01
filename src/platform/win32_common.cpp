// src/platform/win32_common.cpp

#include "platform/win32_common.hpp"


std::wstring toWide(const std::string &s) {
  int wlen = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(wlen, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), wlen);
  return w;
}

Key vkToKey(WPARAM vk) {
  if (vk >= 'A' && vk <= 'Z')
    return static_cast<Key>(static_cast<int>(Key::A) + (vk - 'A'));
  if (vk >= '0' && vk <= '9')
    return static_cast<Key>(static_cast<int>(Key::N0) + (vk - '0'));
  if (vk >= VK_F1 && vk <= VK_F12)
    return static_cast<Key>(static_cast<int>(Key::F1) + (vk - VK_F1));
  switch (vk) {
  case VK_RETURN:
    return Key::Enter;
  case VK_ESCAPE:
    return Key::Escape;
  case VK_BACK:
    return Key::Backspace;
  case VK_TAB:
    return Key::Tab;
  case VK_SPACE:
    return Key::Space;
  case VK_DELETE:
    return Key::Delete;
  case VK_LEFT:
    return Key::Left;
  case VK_RIGHT:
    return Key::Right;
  case VK_UP:
    return Key::Up;
  case VK_DOWN:
    return Key::Down;
  case VK_HOME:
    return Key::Home;
  case VK_END:
    return Key::End;
  case VK_PRIOR:
    return Key::PageUp;
  case VK_NEXT:
    return Key::PageDown;
  case VK_SHIFT:
    return Key::Shift;
  case VK_CONTROL:
    return Key::Control;
  case VK_MENU:
    return Key::Alt;
  case VK_LWIN:
  case VK_RWIN:
    return Key::Super;
  case VK_OEM_MINUS:
    return Key::Minus;
  case VK_OEM_PLUS:
    return Key::Equal;
  case VK_OEM_4:
    return Key::LeftBracket;
  case VK_OEM_6:
    return Key::RightBracket;
  case VK_OEM_5:
    return Key::Backslash;
  case VK_OEM_1:
    return Key::Semicolon;
  case VK_OEM_7:
    return Key::Quote;
  case VK_OEM_COMMA:
    return Key::Comma;
  case VK_OEM_PERIOD:
    return Key::Period;
  case VK_OEM_2:
    return Key::Slash;
  case VK_OEM_3:
    return Key::Grave;
  default:
    return Key::Unknown;
  }
}

KeyModifiers currentModifiers() {
  KeyModifiers m;
  m.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
  m.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
  m.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
  m.super = (GetKeyState(VK_LWIN) & 0x8000) != 0 ||
            (GetKeyState(VK_RWIN) & 0x8000) != 0;
  return m;
}
