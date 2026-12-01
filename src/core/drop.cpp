// src/core/drop.cpp
//
// Drag-and-drop helpers and dispatcher.

#include "core/drop.hpp"
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "liteui/core/events.hpp"
#include "liteui/layout/view.hpp"

namespace liteui_drop {

int hexVal(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

std::string percentDecode(const std::string &s) {
  std::string r;
  r.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size() && hexVal(s[i + 1]) >= 0 &&
        hexVal(s[i + 2]) >= 0) {
      r.push_back(static_cast<char>(hexVal(s[i + 1]) * 16 + hexVal(s[i + 2])));
      i += 2;
    } else {
      r.push_back(s[i]);
    }
  }
  return r;
}

bool startsWithNoCase(const std::string &s, const char *prefix) {
  for (size_t i = 0; prefix[i]; ++i) {
    if (i >= s.size() ||
        std::tolower(static_cast<unsigned char>(s[i])) != prefix[i])
      return false;
  }
  return true;
}

std::vector<std::string>
parseUriList(const std::string &data, std::vector<std::string> *other) {
  std::vector<std::string> paths;
  size_t pos = 0;
  while (pos <= data.size()) {
    size_t end = data.find('\n', pos);
    if (end == std::string::npos)
      end = data.size();
    std::string line = data.substr(pos, end - pos);
    pos = end + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' ||
                             line.back() == '\t'))
      line.pop_back();
    if (line.empty() || line[0] == '#')
      continue;
    if (!startsWithNoCase(line, "file:")) {
      if (other)
        other->push_back(line);
      continue;
    }
    std::string rest = line.substr(5);
    std::string path;
    if (rest.rfind("//", 0) == 0) {
      const size_t slash = rest.find('/', 2);
      const std::string host =
          rest.substr(2, slash == std::string::npos ? std::string::npos : slash - 2);
      if (slash == std::string::npos)
        continue;
      if (!host.empty() && host != "localhost")
        continue; // a file on another machine
      path = rest.substr(slash);
    } else {
      path = rest; // file:/path
    }
    // Drop a query/fragment (not part of a local path).
    const size_t cut = path.find_first_of("?#");
    if (cut != std::string::npos)
      path.resize(cut);
    path = percentDecode(path);
    if (path.empty() || path[0] != '/' || path.find('\0') != std::string::npos)
      continue;
    paths.push_back(std::move(path));
  }
  return paths;
}

std::string utf16ToUtf8(const char16_t *u, size_t n) {
  std::string r;
  r.reserve(n);
  auto put = [&r](uint32_t cp) {
    if (cp < 0x80) {
      r.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      r.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      r.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      r.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      r.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      r.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      r.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      r.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      r.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      r.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  };
  for (size_t i = 0; i < n; ++i) {
    const uint32_t c = u[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && u[i + 1] >= 0xDC00 &&
        u[i + 1] <= 0xDFFF) {
      put(0x10000 + ((c - 0xD800) << 10) + (u[i + 1] - 0xDC00));
      ++i;
    } else if (c >= 0xD800 && c <= 0xDFFF) {
      put(0xFFFD);
    } else {
      put(c);
    }
  }
  return r;
}

std::string latin1ToUtf8(const std::string &in) {
  std::string r;
  r.reserve(in.size());
  for (const char ch : in) {
    const auto c = static_cast<unsigned char>(ch);
    if (c < 0x80) {
      r.push_back(static_cast<char>(c));
    } else {
      r.push_back(static_cast<char>(0xC0 | (c >> 6)));
      r.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
  }
  return r;
}

std::vector<std::string> parseDropFiles(const uint8_t *p, size_t n) {
  std::vector<std::string> out;
  if (!p || n < 20)
    return out;
  uint32_t off = 0, wide = 0;
  std::memcpy(&off, p, 4);
  std::memcpy(&wide, p + 16, 4);
  if (off < 20 || off > n)
    return out;
  if (wide) {
    const size_t units = (n - off) / 2;
    std::vector<char16_t> u(units);
    if (units)
      std::memcpy(u.data(), p + off, units * 2);
    size_t i = 0;
    while (i < units && u[i] != 0) {
      size_t j = i;
      while (j < units && u[j] != 0)
        ++j;
      out.push_back(utf16ToUtf8(u.data() + i, j - i));
      i = j + 1;
    }
  } else {
    size_t i = off;
    while (i < n && p[i] != 0) {
      size_t j = i;
      while (j < n && p[j] != 0)
        ++j;
      out.emplace_back(reinterpret_cast<const char *>(p + i), j - i);
      i = j + 1;
    }
  }
  return out;
}

Hooks Dispatcher::hooks() {
    Hooks h;
    h.enter = [this](float x, float y, bool f, bool t) {
      return enter(x, y, f, t);
    };
    h.over = [this](float x, float y) { return over(x, y); };
    h.leave = [this] { leave(); };
    h.drop = [this](float x, float y, std::vector<std::string> p,
                    std::string t) { return drop(x, y, std::move(p), std::move(t)); };
    return h;
  }

void Dispatcher::leave() {
    bool ran = false;
    View *t = target_;
    target_ = nullptr;
    if (t && gen_ == router_.generation() && t->onDragLeave) {
      fire(*t, t->onDragLeave, lastX_, lastY_);
      ran = true;
    }
    if (ran)
      after();
  }

bool Dispatcher::drop(float x, float y, std::vector<std::string> paths, std::string text) {
    leave(); // clears any highlight first
    View *t = router_.dropTargetAt(x, y);
    DropEvent e;
    e.windowX = e.x = x;
    e.windowY = e.y = y;
    e.hasFiles = !paths.empty();
    e.hasText = !text.empty();
    e.paths = std::move(paths);
    e.text = std::move(text);
    if (modifiers)
      e.mods = modifiers();
    bool handled = false;
    if (t) {
      e.x = x - t->computed.x;
      e.y = y - t->computed.y;
      t->onDrop(e);
      handled = true;
    } else if (windowHandler) {
      windowHandler(e);
      handled = true;
    }
    if (handled)
      after();
    return handled;
  }

bool Dispatcher::move(float x, float y) {
    lastX_ = x;
    lastY_ = y;
    View *t = router_.dropTargetAt(x, y);
    uint64_t gen = router_.generation();
    bool ran = false;
    if (gen_ != gen)
      target_ = nullptr; // tree rebuilt: the old pointer may dangle
    if (t != target_) {
      View *old = target_;
      target_ = nullptr;
      if (old && old->onDragLeave) {
        fire(*old, old->onDragLeave, x, y);
        ran = true;
        if (router_.generation() != gen) { // the handler rebuilt the tree
          gen = router_.generation();
          t = router_.dropTargetAt(x, y);
        }
      }
      target_ = t;
      gen_ = gen;
      if (t && t->onDragEnter) {
        fire(*t, t->onDragEnter, x, y);
        ran = true;
        if (router_.generation() != gen) {
          gen = router_.generation();
          t = router_.dropTargetAt(x, y);
          target_ = t;
          gen_ = gen;
        }
      }
    }
    if (t && t->onDragOver) {
      fire(*t, t->onDragOver, x, y);
      ran = true;
      if (router_.generation() != gen) {
        target_ = nullptr; // re-resolved by the next motion
        t = router_.dropTargetAt(x, y);
      }
    }
    if (ran)
      after();
    return t != nullptr || (bool)windowHandler;
  }

void Dispatcher::fire(View &v, const DropHandler &h, float x, float y) {
    DropEvent e;
    e.windowX = x;
    e.windowY = y;
    e.x = x - v.computed.x;
    e.y = y - v.computed.y;
    e.hasFiles = files_;
    e.hasText = text_;
    if (modifiers)
      e.mods = modifiers();
    h(e);
  }

} // namespace liteui_drop
