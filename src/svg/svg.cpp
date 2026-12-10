// src/svg/svg.cpp
//
// SVG parser.

#include "svg/svg.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "liteui/core/color.hpp"
#include "svg/xml.hpp"

namespace liteui_svg {

bool scanNumber(const std::string &s, size_t &i, float &out) {
  skipSep(s, i);
  size_t start = i;
  if (i < s.size() && (s[i] == '+' || s[i] == '-'))
    ++i;
  bool any = false;
  while (i < s.size() && isdigit((unsigned char)s[i])) {
    ++i;
    any = true;
  }
  if (i < s.size() && s[i] == '.') {
    ++i;
    while (i < s.size() && isdigit((unsigned char)s[i])) {
      ++i;
      any = true;
    }
  }
  if (!any) {
    i = start;
    return false;
  }
  if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
    size_t save = i;
    ++i;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
      ++i;
    bool expDigits = false;
    while (i < s.size() && isdigit((unsigned char)s[i])) {
      ++i;
      expDigits = true;
    }
    if (!expDigits)
      i = save;
  }
  out = std::strtof(s.c_str() + start, nullptr);
  return true;
}

Mat2x3 parseTransform(const std::string &str) {
  Mat2x3 m = Mat2x3::identity();
  size_t i = 0;
  while (i < str.size()) {
    skipSep(str, i);
    size_t nameStart = i;
    while (i < str.size() && isalpha((unsigned char)str[i]))
      ++i;
    std::string fn = str.substr(nameStart, i - nameStart);
    if (fn.empty())
      break;
    skipSep(str, i);
    if (i >= str.size() || str[i] != '(')
      break;
    ++i;
    std::vector<float> args;
    float v;
    while (scanNumber(str, i, v))
      args.push_back(v);
    skipSep(str, i);
    if (i < str.size() && str[i] == ')')
      ++i;
    constexpr float kDeg2Rad = std::numbers::pi_v<float> / 180.0f;
    if (fn == "translate" && !args.empty())
      m = m.multiply(Mat2x3::translate(args[0], args.size() > 1 ? args[1] : 0));
    else if (fn == "scale" && !args.empty())
      m = m.multiply(
          Mat2x3::scaleM(args[0], args.size() > 1 ? args[1] : args[0]));
    else if (fn == "rotate" && !args.empty()) {
      float rad = args[0] * kDeg2Rad;
      if (args.size() >= 3) {
        m = m.multiply(Mat2x3::translate(args[1], args[2]));
        m = m.multiply(Mat2x3::rotate(rad));
        m = m.multiply(Mat2x3::translate(-args[1], -args[2]));
      } else
        m = m.multiply(Mat2x3::rotate(rad));
    } else if (fn == "skewX" && !args.empty())
      m = m.multiply(Mat2x3::skewX(args[0] * kDeg2Rad));
    else if (fn == "skewY" && !args.empty())
      m = m.multiply(Mat2x3::skewY(args[0] * kDeg2Rad));
    else if (fn == "matrix" && args.size() >= 6)
      m = m.multiply(
          Mat2x3{args[0], args[1], args[2], args[3], args[4], args[5]});
  }
  return m;
}

bool parseHexColor(const std::string &s, Color &out) {
  auto hex1 = [](char c) -> int {
    if (c >= '0' && c <= '9')
      return c - '0';
    if (c >= 'a' && c <= 'f')
      return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
      return c - 'A' + 10;
    return -1;
  };
  if (s.size() == 4) {
    int r = hex1(s[1]), g = hex1(s[2]), b = hex1(s[3]);
    if (r < 0 || g < 0 || b < 0)
      return false;
    out = {(uint8_t)(r * 17), (uint8_t)(g * 17), (uint8_t)(b * 17), 255};
    return true;
  }
  if (s.size() == 7 || s.size() == 9) {
    int vals[4] = {255, 255, 255, 255};
    for (size_t k = 0; k * 2 + 1 < s.size() - 1; ++k) {
      int hi = hex1(s[1 + k * 2]), lo = hex1(s[2 + k * 2]);
      if (hi < 0 || lo < 0)
        return false;
      vals[k] = hi * 16 + lo;
    }
    out = {(uint8_t)vals[0], (uint8_t)vals[1], (uint8_t)vals[2],
           (uint8_t)vals[3]};
    return true;
  }
  return false;
}

bool namedColor(const std::string &name, Color &out) {
  static const std::unordered_map<std::string, Color> kNames = {
      {"black", {0, 0, 0, 255}},      {"white", {255, 255, 255, 255}},
      {"red", {255, 0, 0, 255}},      {"green", {0, 128, 0, 255}},
      {"blue", {0, 0, 255, 255}},     {"yellow", {255, 255, 0, 255}},
      {"gray", {128, 128, 128, 255}}, {"grey", {128, 128, 128, 255}},
      {"orange", {255, 165, 0, 255}}, {"purple", {128, 0, 128, 255}},
      {"cyan", {0, 255, 255, 255}},   {"magenta", {255, 0, 255, 255}},
      {"lime", {0, 255, 0, 255}},     {"navy", {0, 0, 128, 255}},
      {"transparent", {0, 0, 0, 0}},
  };
  auto it = kNames.find(name);
  if (it == kNames.end())
    return false;
  out = it->second;
  return true;
}

bool parsePaint(const std::string &raw, Color &out) {
  std::string s = raw;
  size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
  if (b == std::string::npos)
    return false;
  s = s.substr(b, e - b + 1);
  if (s == "none" || s.empty())
    return false;
  if (s[0] == '#')
    return parseHexColor(s, out);
  if (s.starts_with("rgb(") || s.starts_with("rgba(")) {
    size_t p = s.find('(');
    std::string inner = s.substr(p + 1, s.size() - p - 2);
    std::vector<float> vals;
    size_t i = 0;
    float v;
    while (scanNumber(inner, i, v)) {
      skipSep(inner, i);
      if (i < inner.size() && inner[i] == '%') {
        v = v * 255.0f / 100.0f;
        ++i;
      }
      vals.push_back(v);
      skipSep(inner, i);
    }
    if (vals.size() < 3)
      return false;
    out = {(uint8_t)std::clamp(vals[0], 0.0f, 255.0f),
           (uint8_t)std::clamp(vals[1], 0.0f, 255.0f),
           (uint8_t)std::clamp(vals[2], 0.0f, 255.0f),
           (uint8_t)std::clamp(vals.size() > 3 ? vals[3] * 255.0f : 255.0f,
                               0.0f, 255.0f)};
    return true;
  }
  return namedColor(s, out);
}

float parseOpacity(const std::string &s) {
  if (s.empty())
    return 1.0f;
  float v = std::strtof(s.c_str(), nullptr);
  if (s.back() == '%')
    v /= 100.0f;
  return std::clamp(v, 0.0f, 1.0f);
}

void arcToCubics(std::vector<PathOp> &out, float x0, float y0, float rx,
                        float ry, float xAxisRotDeg, bool largeArc, bool sweep,
                        float x1, float y1) {
  if (rx == 0 || ry == 0) {
    out.push_back({PathOp::Kind::Line, x1, y1});
    return;
  }
  rx = std::abs(rx);
  ry = std::abs(ry);
  float phi = xAxisRotDeg * std::numbers::pi_v<float> / 180.0f;
  float cosPhi = std::cos(phi), sinPhi = std::sin(phi);
  float dx2 = (x0 - x1) / 2.0f, dy2 = (y0 - y1) / 2.0f;
  float x1p = cosPhi * dx2 + sinPhi * dy2, y1p = -sinPhi * dx2 + cosPhi * dy2;
  float rxsq = rx * rx, rysq = ry * ry, x1psq = x1p * x1p, y1psq = y1p * y1p;
  float lambda = x1psq / rxsq + y1psq / rysq;
  if (lambda > 1.0f) {
    float s = std::sqrt(lambda);
    rx *= s;
    ry *= s;
    rxsq = rx * rx;
    rysq = ry * ry;
  }
  float sign = (largeArc != sweep) ? 1.0f : -1.0f;
  float num = rxsq * rysq - rxsq * y1psq - rysq * x1psq;
  float den = rxsq * y1psq + rysq * x1psq;
  float coef = den > 1e-9f ? sign * std::sqrt(std::max(0.0f, num / den)) : 0.0f;
  float cxp = coef * (rx * y1p / ry), cyp = coef * -(ry * x1p / rx);
  float cx = cosPhi * cxp - sinPhi * cyp + (x0 + x1) / 2.0f;
  float cy = sinPhi * cxp + cosPhi * cyp + (y0 + y1) / 2.0f;
  auto angle = [](float ux, float uy, float vx, float vy) {
    float dot = ux * vx + uy * vy,
          len = std::sqrt((ux * ux + uy * uy) * (vx * vx + vy * vy));
    float a = std::acos(std::clamp(dot / len, -1.0f, 1.0f));
    return (ux * vy - uy * vx) < 0 ? -a : a;
  };
  float theta1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
  float dtheta = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx,
                       (-y1p - cyp) / ry);
  if (!sweep && dtheta > 0)
    dtheta -= 6.28318530718f;
  if (sweep && dtheta < 0)
    dtheta += 6.28318530718f;
  int segCount =
      std::max(1, (int)std::ceil(std::abs(dtheta) / (std::numbers::pi_v<float> / 2)));
  float segAngle = dtheta / segCount, t = theta1;
  for (int i = 0; i < segCount; ++i) {
    float t2 = t + segAngle;
    float alpha = std::sin(segAngle) *
                  (std::sqrt(4.0f + 3.0f * std::tan(segAngle / 4.0f) *
                                        std::tan(segAngle / 4.0f)) -
                   1.0f) /
                  3.0f;
    auto ellipsePt = [&](float ang, float &px, float &py) {
      float ex = rx * std::cos(ang), ey = ry * std::sin(ang);
      px = cx + ex * cosPhi - ey * sinPhi;
      py = cy + ex * sinPhi + ey * cosPhi;
    };
    auto ellipseDeriv = [&](float ang, float &dx, float &dy) {
      float ex = -rx * std::sin(ang), ey = ry * std::cos(ang);
      dx = ex * cosPhi - ey * sinPhi;
      dy = ex * sinPhi + ey * cosPhi;
    };
    float p1x, p1y, p2x, p2y, d1x, d1y, d2x, d2y;
    ellipsePt(t, p1x, p1y);
    ellipsePt(t2, p2x, p2y);
    ellipseDeriv(t, d1x, d1y);
    ellipseDeriv(t2, d2x, d2y);
    out.push_back({PathOp::Kind::Cubic, p2x, p2y, p1x + alpha * d1x,
                   p1y + alpha * d1y, p2x - alpha * d2x, p2y - alpha * d2y});
    t = t2;
  }
}

std::vector<PathOp> parsePathData(const std::string &d) {
  std::vector<PathOp> ops;
  size_t i = 0;
  float cx = 0, cy = 0, startX = 0, startY = 0, lastCtrlX = 0, lastCtrlY = 0;
  char lastCmd = 0;
  auto isCmd = [](char c) {
    return std::string_view("MmLlHhVvCcSsQqTtAaZz").contains(c);
  };
  while (i < d.size()) {
    skipSep(d, i);
    if (i >= d.size())
      break;
    char cmd = d[i];
    if (isCmd(cmd))
      ++i;
    else {
      cmd = lastCmd;
      if (cmd == 0)
        break;
      if (cmd == 'M')
        cmd = 'L';
      if (cmd == 'm')
        cmd = 'l';
    }
    bool rel = islower((unsigned char)cmd);
    char up = (char)toupper(cmd);
    float n[7];
    auto need = [&](int count) {
      for (int k = 0; k < count; ++k)
        if (!scanNumber(d, i, n[k]))
          return false;
      return true;
    };
    switch (up) {
    case 'M':
      if (!need(2)) {
        i = d.size();
        break;
      }
      cx = rel ? cx + n[0] : n[0];
      cy = rel ? cy + n[1] : n[1];
      startX = cx;
      startY = cy;
      ops.push_back({PathOp::Kind::Move, cx, cy});
      break;
    case 'L':
      if (!need(2)) {
        i = d.size();
        break;
      }
      cx = rel ? cx + n[0] : n[0];
      cy = rel ? cy + n[1] : n[1];
      ops.push_back({PathOp::Kind::Line, cx, cy});
      break;
    case 'H':
      if (!need(1)) {
        i = d.size();
        break;
      }
      cx = rel ? cx + n[0] : n[0];
      ops.push_back({PathOp::Kind::Line, cx, cy});
      break;
    case 'V':
      if (!need(1)) {
        i = d.size();
        break;
      }
      cy = rel ? cy + n[0] : n[0];
      ops.push_back({PathOp::Kind::Line, cx, cy});
      break;
    case 'C': {
      if (!need(6)) {
        i = d.size();
        break;
      }
      float c1x = rel ? cx + n[0] : n[0], c1y = rel ? cy + n[1] : n[1],
            c2x = rel ? cx + n[2] : n[2], c2y = rel ? cy + n[3] : n[3];
      float ex = rel ? cx + n[4] : n[4], ey = rel ? cy + n[5] : n[5];
      ops.push_back({PathOp::Kind::Cubic, ex, ey, c1x, c1y, c2x, c2y});
      lastCtrlX = c2x;
      lastCtrlY = c2y;
      cx = ex;
      cy = ey;
      break;
    }
    case 'S': {
      if (!need(4)) {
        i = d.size();
        break;
      }
      bool prevCubic =
          lastCmd == 'C' || lastCmd == 'c' || lastCmd == 'S' || lastCmd == 's';
      float c1x = prevCubic ? 2 * cx - lastCtrlX : cx,
            c1y = prevCubic ? 2 * cy - lastCtrlY : cy;
      float c2x = rel ? cx + n[0] : n[0], c2y = rel ? cy + n[1] : n[1];
      float ex = rel ? cx + n[2] : n[2], ey = rel ? cy + n[3] : n[3];
      ops.push_back({PathOp::Kind::Cubic, ex, ey, c1x, c1y, c2x, c2y});
      lastCtrlX = c2x;
      lastCtrlY = c2y;
      cx = ex;
      cy = ey;
      break;
    }
    case 'Q': {
      if (!need(4)) {
        i = d.size();
        break;
      }
      float qx = rel ? cx + n[0] : n[0], qy = rel ? cy + n[1] : n[1];
      float ex = rel ? cx + n[2] : n[2], ey = rel ? cy + n[3] : n[3];
      ops.push_back({PathOp::Kind::Quad, ex, ey, 0, 0, 0, 0, qx, qy});
      lastCtrlX = qx;
      lastCtrlY = qy;
      cx = ex;
      cy = ey;
      break;
    }
    case 'T': {
      if (!need(2)) {
        i = d.size();
        break;
      }
      bool prevQuad =
          lastCmd == 'Q' || lastCmd == 'q' || lastCmd == 'T' || lastCmd == 't';
      float qx = prevQuad ? 2 * cx - lastCtrlX : cx,
            qy = prevQuad ? 2 * cy - lastCtrlY : cy;
      float ex = rel ? cx + n[0] : n[0], ey = rel ? cy + n[1] : n[1];
      ops.push_back({PathOp::Kind::Quad, ex, ey, 0, 0, 0, 0, qx, qy});
      lastCtrlX = qx;
      lastCtrlY = qy;
      cx = ex;
      cy = ey;
      break;
    }
    case 'A': {
      if (!need(7)) {
        i = d.size();
        break;
      }
      float ex = rel ? cx + n[5] : n[5], ey = rel ? cy + n[6] : n[6];
      arcToCubics(ops, cx, cy, n[0], n[1], n[2], n[3] != 0, n[4] != 0, ex, ey);
      cx = ex;
      cy = ey;
      break;
    }
    case 'Z':
      ops.push_back({PathOp::Kind::Close});
      cx = startX;
      cy = startY;
      break;
    default:
      i = d.size();
      break;
    }
    lastCmd = cmd;
  }
  return ops;
}

std::vector<PathOp> rectToOps(float x, float y, float w, float h,
                                     float rx, float ry) {
  std::vector<PathOp> ops;
  if (w <= 0 || h <= 0)
    return ops;
  rx = std::clamp(rx, 0.0f, w / 2.0f);
  ry = std::clamp(ry, 0.0f, h / 2.0f);
  if (rx <= 0 || ry <= 0) {
    ops = {{PathOp::Kind::Move, x, y},
           {PathOp::Kind::Line, x + w, y},
           {PathOp::Kind::Line, x + w, y + h},
           {PathOp::Kind::Line, x, y + h},
           {PathOp::Kind::Close}};
    return ops;
  }
  constexpr float k = 0.5522847498f;
  ops.push_back({PathOp::Kind::Move, x + rx, y});
  ops.push_back({PathOp::Kind::Line, x + w - rx, y});
  ops.push_back({PathOp::Kind::Cubic, x + w, y + ry, x + w - rx + k * rx, y,
                 x + w, y + ry - k * ry});
  ops.push_back({PathOp::Kind::Line, x + w, y + h - ry});
  ops.push_back({PathOp::Kind::Cubic, x + w - rx, y + h, x + w,
                 y + h - ry + k * ry, x + w - rx + k * rx, y + h});
  ops.push_back({PathOp::Kind::Line, x + rx, y + h});
  ops.push_back({PathOp::Kind::Cubic, x, y + h - ry, x + rx - k * rx, y + h, x,
                 y + h - ry + k * ry});
  ops.push_back({PathOp::Kind::Line, x, y + ry});
  ops.push_back(
      {PathOp::Kind::Cubic, x + rx, y, x, y + ry - k * ry, x + rx - k * rx, y});
  ops.push_back({PathOp::Kind::Close});
  return ops;
}

std::vector<PathOp> ellipseToOps(float cx, float cy, float rx,
                                        float ry) {
  std::vector<PathOp> ops;
  if (rx <= 0 || ry <= 0)
    return ops;
  constexpr float k = 0.5522847498f;
  ops.push_back({PathOp::Kind::Move, cx + rx, cy});
  ops.push_back({PathOp::Kind::Cubic, cx, cy + ry, cx + rx, cy + k * ry,
                 cx + k * rx, cy + ry});
  ops.push_back({PathOp::Kind::Cubic, cx - rx, cy, cx - k * rx, cy + ry,
                 cx - rx, cy + k * ry});
  ops.push_back({PathOp::Kind::Cubic, cx, cy - ry, cx - rx, cy - k * ry,
                 cx - k * rx, cy - ry});
  ops.push_back({PathOp::Kind::Cubic, cx + rx, cy, cx + k * rx, cy - ry,
                 cx + rx, cy - k * ry});
  ops.push_back({PathOp::Kind::Close});
  return ops;
}

std::vector<PathOp> polyToOps(const std::string &pts, bool close) {
  std::vector<PathOp> ops;
  size_t i = 0;
  bool first = true;
  float x, y;
  while (scanNumber(pts, i, x) && scanNumber(pts, i, y)) {
    ops.push_back({first ? PathOp::Kind::Move : PathOp::Kind::Line, x, y});
    first = false;
  }
  if (close && !ops.empty())
    ops.push_back({PathOp::Kind::Close});
  return ops;
}

std::vector<float> parseDashArray(const std::string &val) {
  std::vector<float> out;
  if (val.empty() || val == "none")
    return out;
  size_t i = 0;
  float v;
  while (scanNumber(val, i, v)) {
    skipSep(val, i);
    if (i < val.size() &&
        val[i] == '%') // percentages unsupported; skip the sign
      ++i;
    out.push_back(v);
    skipSep(val, i);
  }
  return out;
}

std::vector<std::pair<std::string, std::string>>
parseDeclarations(const std::string &block) {
  std::vector<std::pair<std::string, std::string>> out;
  size_t i = 0;
  while (i < block.size()) {
    size_t semi = block.find(';', i);
    std::string decl = block.substr(
        i, semi == std::string::npos ? std::string::npos : semi - i);
    size_t colon = decl.find(':');
    if (colon != std::string::npos) {
      std::string k = decl.substr(0, colon), v = decl.substr(colon + 1);
      auto trim = [](std::string &x) {
        size_t b = x.find_first_not_of(" \t\r\n"),
               e = x.find_last_not_of(" \t\r\n");
        x = b == std::string::npos ? "" : x.substr(b, e - b + 1);
      };
      trim(k);
      trim(v);
      if (!k.empty())
        out.emplace_back(k, v);
    }
    if (semi == std::string::npos)
      break;
    i = semi + 1;
  }
  return out;
}

void collectStyleText(const liteui_xml::Node &node, std::string &out) {
  if (node.tag == "style") {
    out += node.text;
    out += '\n';
  }
  for (auto &child : node.children)
    collectStyleText(child, out);
}

Stylesheet parseStylesheet(const std::string &css) {
  Stylesheet sheet;
  std::string text;
  text.reserve(css.size());
  for (size_t i = 0; i < css.size();) {
    if (css.compare(i, 2, "/*") == 0) {
      size_t end = css.find("*/", i + 2);
      i = (end == std::string::npos) ? css.size() : end + 2;
    } else {
      text += css[i++];
    }
  }
  size_t i = 0;
  while (i < text.size()) {
    size_t open = text.find('{', i);
    if (open == std::string::npos)
      break;
    size_t close = text.find('}', open);
    if (close == std::string::npos)
      break;
    std::string selectors = text.substr(i, open - i);
    std::string decls = text.substr(open + 1, close - open - 1);
    size_t s = 0;
    while (s <= selectors.size()) {
      size_t comma = selectors.find(',', s);
      std::string sel = selectors.substr(
          s, comma == std::string::npos ? std::string::npos : comma - s);
      size_t b = sel.find_first_not_of(" \t\r\n");
      size_t e = sel.find_last_not_of(" \t\r\n");
      if (b != std::string::npos) {
        sel = sel.substr(b, e - b + 1);
        if (!sel.empty() && sel[0] == '.') {
          std::string &existing = sheet[sel];
          if (!existing.empty() && existing.back() != ';')
            existing += ';';
          existing += decls;
        }
      }
      if (comma == std::string::npos)
        break;
      s = comma + 1;
    }
    i = close + 1;
  }
  return sheet;
}

InheritedStyle
applyStyle(const std::unordered_map<std::string, std::string> &attrs,
           const InheritedStyle &inherited,
           const Stylesheet *stylesheet) {
  InheritedStyle s = inherited;
  auto apply = [&](const std::string &key, const std::string &val) {
    Color c;
    if (key == "fill") {
      if (val == "none")
        s.hasFill = false;
      else if (parsePaint(val, c)) {
        s.hasFill = true;
        s.fill = c;
      }
    } else if (key == "stroke") {
      if (val == "none")
        s.hasStroke = false;
      else if (parsePaint(val, c)) {
        s.hasStroke = true;
        s.stroke = c;
      }
    } else if (key == "fill-opacity")
      s.fillOpacity = parseOpacity(val);
    else if (key == "stroke-opacity")
      s.strokeOpacity = parseOpacity(val);
    else if (key == "opacity")
      s.opacity = parseOpacity(val);
    else if (key == "stroke-width")
      s.strokeWidth = std::strtof(val.c_str(), nullptr);
    else if (key == "fill-rule")
      s.evenOdd = (val == "evenodd");
    else if (key == "stroke-linecap")
      s.lineCap = val == "round" ? 1 : val == "square" ? 2 : 0;
    else if (key == "stroke-linejoin")
      s.lineJoin = val == "round"   ? 1
                   : val == "bevel" ? 2
                                    : 0; // miter,
                                         // miter-clip,
                                         // arcs all
                                         // fall back
                                         // to miter
    else if (key == "stroke-miterlimit")
      s.miterLimit = std::strtof(val.c_str(), nullptr);
    else if (key == "stroke-dasharray")
      s.dashArray = parseDashArray(val);
    else if (key == "stroke-dashoffset")
      s.dashOffset = std::strtof(val.c_str(), nullptr);
  };
  auto tryAttr = [&](const char *key) {
    auto it = attrs.find(key);
    if (it != attrs.end())
      apply(key, it->second);
  };
  tryAttr("fill");
  tryAttr("stroke");
  tryAttr("fill-opacity");
  tryAttr("stroke-opacity");
  tryAttr("opacity");
  tryAttr("stroke-width");
  tryAttr("fill-rule");
  tryAttr("stroke-linecap");
  tryAttr("stroke-linejoin");
  tryAttr("stroke-miterlimit");
  tryAttr("stroke-dasharray");
  tryAttr("stroke-dashoffset");

  // Stylesheet class rules override presentation attributes but are
  // themselves overridden by an inline style="" — same precedence
  // order CSS gives inline style over a stylesheet, approximated.
  if (stylesheet && !stylesheet->empty()) {
    auto classIt = attrs.find("class");
    if (classIt != attrs.end()) {
      const std::string &cls = classIt->second;
      size_t i = 0;
      while (i < cls.size()) {
        while (i < cls.size() && (unsigned char)cls[i] <= ' ')
          ++i;
        size_t start = i;
        while (i < cls.size() && (unsigned char)cls[i] > ' ')
          ++i;
        if (i > start) {
          std::string name = cls.substr(start, i - start);
          auto sit = stylesheet->find("." + name);
          if (sit != stylesheet->end())
            for (auto &decl : parseDeclarations(sit->second))
              apply(decl.first, decl.second);
        }
      }
    }
  }

  auto styleIt = attrs.find("style");
  if (styleIt != attrs.end())
    for (auto &decl : parseDeclarations(styleIt->second))
      apply(decl.first, decl.second);

  return s;
}

float attrF(const std::unordered_map<std::string, std::string> &a,
                   const std::string &k, float def) {
  auto it = a.find(k);
  return it == a.end() || it->second.empty()
             ? def
             : std::strtof(it->second.c_str(), nullptr);
}

void
collectIds(const liteui_xml::Node &node,
           std::unordered_map<std::string, const liteui_xml::Node *> &idMap) {
  auto it = node.attrs.find("id");
  if (it != node.attrs.end() && !it->second.empty())
    idMap.emplace(it->second, &node); // first occurrence wins on duplicate ids
  for (auto &child : node.children)
    collectIds(child, idMap);
}

void walk(const liteui_xml::Node &node, Mat2x3 parentTransform,
                 const InheritedStyle &inherited, Document &doc,
                 WalkContext &ctx, bool isUseTarget) {
  Mat2x3 transform = parentTransform;
  auto txIt = node.attrs.find("transform");
  if (txIt != node.attrs.end())
    transform = transform.multiply(parseTransform(txIt->second));
  InheritedStyle style = applyStyle(node.attrs, inherited, ctx.stylesheet);

  // <defs> and <symbol> are template containers — only rendered when
  // reached as the direct resolution target of a <use> (isUseTarget),
  // never when walked as ordinary document content.
  if (!isUseTarget && (node.tag == "defs" || node.tag == "symbol"))
    return;

  if (node.tag == "use") {
    std::string href = attrOr(node.attrs, "href");
    if (href.empty())
      href = attrOr(node.attrs, "xlink:href");
    if (!href.empty() && href[0] == '#' && ctx.idMap) {
      std::string id = href.substr(1);
      auto it = ctx.idMap->find(id);
      if (it != ctx.idMap->end()) {
        const liteui_xml::Node *target = it->second;
        bool cycle = false;
        for (auto *n : ctx.useStack)
          if (n == target) {
            cycle = true;
            break;
          }
        constexpr size_t kMaxUseDepth =
            32; // guards runaway/pathological nesting
        if (!cycle && ctx.useStack.size() < kMaxUseDepth) {
          // <use x="".."" y=""..""> is an implicit extra translate applied
          // on top of the <use> element's own transform="" (already folded
          // into `transform` above).
          float ux = attrF(node.attrs, "x"), uy = attrF(node.attrs, "y");
          Mat2x3 useTransform = transform.multiply(Mat2x3::translate(ux, uy));
          ctx.useStack.push_back(target);
          walk(*target, useTransform, style, doc, ctx, /*isUseTarget=*/true);
          ctx.useStack.pop_back();
        }
      }
    }
    return; // <use> has no children of its own to walk
  }

  auto emit = [&](std::vector<PathOp> ops) {
    if (ops.empty())
      return;
    Shape shape;
    shape.ops = std::move(ops);
    shape.transform = transform;
    shape.hasFill = style.hasFill;
    if (style.hasFill) {
      shape.fill = style.fill;
      shape.fill.a =
          (uint8_t)(shape.fill.a * style.fillOpacity * style.opacity);
    }
    shape.hasStroke = style.hasStroke;
    if (style.hasStroke) {
      shape.stroke = style.stroke;
      shape.stroke.a =
          (uint8_t)(shape.stroke.a * style.strokeOpacity * style.opacity);
      shape.strokeWidth = style.strokeWidth;
      shape.lineCap = style.lineCap;
      shape.lineJoin = style.lineJoin;
      shape.miterLimit = style.miterLimit;
      shape.dashArray = style.dashArray;
      shape.dashOffset = style.dashOffset;
    }
    shape.evenOdd = style.evenOdd;
    doc.shapes.push_back(std::move(shape));
  };

  bool isShape = true;
  if (node.tag == "path")
    emit(parsePathData(attrOr(node.attrs, "d")));
  else if (node.tag == "rect") {
    float rx = attrF(node.attrs, "rx"), ry = attrF(node.attrs, "ry", rx);
    if (node.attrs.contains("rx") && !node.attrs.contains("ry"))
      ry = rx;
    emit(rectToOps(attrF(node.attrs, "x"), attrF(node.attrs, "y"),
                   attrF(node.attrs, "width"), attrF(node.attrs, "height"), rx,
                   ry));
  } else if (node.tag == "circle")
    emit(ellipseToOps(attrF(node.attrs, "cx"), attrF(node.attrs, "cy"),
                      attrF(node.attrs, "r"), attrF(node.attrs, "r")));
  else if (node.tag == "ellipse")
    emit(ellipseToOps(attrF(node.attrs, "cx"), attrF(node.attrs, "cy"),
                      attrF(node.attrs, "rx"), attrF(node.attrs, "ry")));
  else if (node.tag == "line")
    emit(
        {{PathOp::Kind::Move, attrF(node.attrs, "x1"), attrF(node.attrs, "y1")},
         {PathOp::Kind::Line, attrF(node.attrs, "x2"),
          attrF(node.attrs, "y2")}});
  else if (node.tag == "polyline")
    emit(polyToOps(attrOr(node.attrs, "points"), false));
  else if (node.tag == "polygon")
    emit(polyToOps(attrOr(node.attrs, "points"), true));
  else
    isShape = false;

  // <g>, <symbol> (only reached here when isUseTarget was true above),
  // nested <svg>, and unsupported containers all just recurse with the
  // accumulated transform/style. Children recurse with isUseTarget reset
  // to false (the default) — a <defs> nested inside a used <symbol> still
  // shouldn't render on its own, only via its own <use>.
  if (!isShape)
    for (auto &child : node.children)
      walk(child, transform, style, doc, ctx);
}

std::optional<Document> parseString(const std::string &xml) {
  auto root = liteui_xml::parse(xml);
  if (!root || root->tag != "svg")
    return std::nullopt;
  Document doc;
  float vbX = 0, vbY = 0, vbW = 0, vbH = 0;
  bool hasViewBox = false;
  auto vbIt = root->attrs.find("viewBox");
  if (vbIt != root->attrs.end()) {
    size_t i = 0;
    float vals[4];
    int n = 0;
    while (n < 4 && scanNumber(vbIt->second, i, vals[n]))
      ++n;
    if (n == 4) {
      vbX = vals[0];
      vbY = vals[1];
      vbW = vals[2];
      vbH = vals[3];
      hasViewBox = true;
    }
  }
  float attrW = attrF(root->attrs, "width", 0),
        attrH = attrF(root->attrs, "height", 0);
  doc.width = hasViewBox ? vbW : (attrW > 0 ? attrW : 100.0f);
  doc.height = hasViewBox ? vbH : (attrH > 0 ? attrH : 100.0f);
  doc.viewBoxX = hasViewBox ? vbX : 0;
  doc.viewBoxY = hasViewBox ? vbY : 0;

  std::unordered_map<std::string, const liteui_xml::Node *> idMap;
  collectIds(*root, idMap);

  std::string cssText;
  collectStyleText(*root, cssText);
  Stylesheet stylesheet = parseStylesheet(cssText);

  WalkContext ctx{&idMap, {}, &stylesheet};

  InheritedStyle rootStyle =
      applyStyle(root->attrs, InheritedStyle(), &stylesheet);
  Mat2x3 rootTf = Mat2x3::translate(-doc.viewBoxX, -doc.viewBoxY);
  for (auto &child : root->children)
    walk(child, rootTf, rootStyle, doc, ctx);
  return doc;
}

std::optional<Document> parseFile(const std::string &path,
                                         std::string *errorOut) {
  FILE *fp = fopen(path.c_str(), "rb");
  if (!fp) {
    if (errorOut)
      *errorOut = "liteui_svg: failed to open " + path;
    return std::nullopt;
  }
  fseek(fp, 0, SEEK_END);
  long sz = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  std::string data((size_t)std::max(0L, sz), '\0');
  if (sz > 0) {
    size_t got = fread(data.data(), 1, (size_t)sz, fp);
    data.resize(got);
  }
  fclose(fp);
  auto doc = parseString(data);
  if (!doc && errorOut)
    *errorOut = "liteui_svg: failed to parse " + path;
  return doc;
}

} // namespace liteui_svg
