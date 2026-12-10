#pragma once

#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "liteui/core/color.hpp"
#include "svg/xml.hpp"

namespace liteui_svg {

struct Mat2x3 {
  float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
  static Mat2x3 identity() { return {}; }
  static Mat2x3 translate(float tx, float ty) { return {1, 0, 0, 1, tx, ty}; }
  static Mat2x3 scaleM(float sx, float sy) { return {sx, 0, 0, sy, 0, 0}; }
  static Mat2x3 rotate(float rad) {
    float c = std::cos(rad), s = std::sin(rad);
    return {c, s, -s, c, 0, 0};
  }
  static Mat2x3 skewX(float rad) { return {1, 0, std::tan(rad), 1, 0, 0}; }
  static Mat2x3 skewY(float rad) { return {1, std::tan(rad), 0, 1, 0, 0}; }
  Mat2x3 multiply(const Mat2x3 &r) const {
    return {a * r.a + c * r.b, b * r.a + d * r.b,     a * r.c + c * r.d,
            b * r.c + d * r.d, a * r.e + c * r.f + e, b * r.e + d * r.f + f};
  }
};

inline void skipSep(const std::string &s, size_t &i) {
  while (i < s.size() && (s[i] == ',' || (unsigned char)s[i] <= ' '))
    ++i;
}
bool scanNumber(const std::string &s, size_t &i, float &out);

Mat2x3 parseTransform(const std::string &str);

bool parseHexColor(const std::string &s, Color &out);

// Extend as needed — small deliberately.
bool namedColor(const std::string &name, Color &out);

bool parsePaint(const std::string &raw, Color &out);

float parseOpacity(const std::string &s);

struct PathOp {
  enum class Kind { Move, Line, Cubic, Quad, Close } kind;
  float x = 0, y = 0;
  float c1x = 0, c1y = 0, c2x = 0, c2y = 0; // Cubic
  float qx = 0, qy = 0;                     // Quad control point
};

// SVG-1.1 Appendix-F endpoint->center arc conversion, then split into
// <=90-degree cubic segments (same kappa approach CanvasContext's own
// appendArc uses for arc()/ellipse()) — kept independent of that internal
// helper since path parsing only talks to CanvasContext's public API.
void arcToCubics(std::vector<PathOp> &out, float x0, float y0, float rx,
                        float ry, float xAxisRotDeg, bool largeArc, bool sweep,
                        float x1, float y1);

std::vector<PathOp> parsePathData(const std::string &d);

std::vector<PathOp> rectToOps(float x, float y, float w, float h,
                                     float rx, float ry);

std::vector<PathOp> ellipseToOps(float cx, float cy, float rx,
                                        float ry);

std::vector<PathOp> polyToOps(const std::string &pts, bool close);

struct Shape {
  std::vector<PathOp> ops;
  Mat2x3 transform;
  bool hasFill = false;
  Color fill{0, 0, 0, 255};
  bool hasStroke = false;
  Color stroke{0, 0, 0, 255};
  float strokeWidth = 1.0f;
  bool evenOdd = false;
  int lineCap = 0;
  int lineJoin = 0;
  float miterLimit = 4.0f;
  std::vector<float> dashArray;
  float dashOffset = 0.0f;
};

struct Document {
  std::vector<Shape> shapes;
  float width = 0, height = 0;
  float viewBoxX = 0, viewBoxY = 0;
};

struct InheritedStyle {
  bool hasFill = true;
  Color fill{0, 0, 0, 255};
  float fillOpacity = 1.0f;
  bool hasStroke = false;
  Color stroke{0, 0, 0, 255};
  float strokeOpacity = 1.0f;
  float strokeWidth = 1.0f;
  float opacity = 1.0f;
  bool evenOdd = false;
  int lineCap = 0;         // 0=butt, 1=round, 2=square (SVG default: butt)
  int lineJoin = 0;        // 0=miter, 1=round, 2=bevel (SVG default: miter)
  float miterLimit = 4.0f; // SVG default
  std::vector<float> dashArray; // empty = solid (SVG default: none)
  float dashOffset = 0.0f;
};

std::vector<float> parseDashArray(const std::string &val);

// selector ("." + class name) -> raw declaration-block text (same
// syntax as an inline style="" attribute, e.g. "fill:none;stroke:#000").
using Stylesheet = std::unordered_map<std::string, std::string>;

// Splits a semicolon-separated "prop:value;prop:value" block into pairs,
// trimmed. Shared by both style="" attributes and stylesheet rules so
// there's exactly one place that knows this syntax.
std::vector<std::pair<std::string, std::string>>
parseDeclarations(const std::string &block);

// Concatenates the text content of every <style> element anywhere in
// the tree (there's normally just one, inside <defs>, but nothing stops
// an author from writing more than one).
void collectStyleText(const liteui_xml::Node &node, std::string &out);

// Deliberately minimal: only ".class { decl: value; ... }" rules are
// recognized (comma-separated selector lists are split, and each class
// gets its own entry) — covers the overwhelmingly common case of SVG
// exporters (Illustrator, Figma, Inkscape, etc.) emitting
// "<style>.cls-1{fill:none;...}</style>". Tag/id/attribute/descendant
// selectors, @media, and specificity rules are all out of scope for v1
// and are silently ignored. A class redefined by a later rule has its
// declarations appended after the earlier ones, so parseDeclarations'
// last-one-wins iteration order approximates ordinary CSS cascade
// behavior for that (extremely common) case.
Stylesheet parseStylesheet(const std::string &css);

InheritedStyle
applyStyle(const std::unordered_map<std::string, std::string> &attrs,
           const InheritedStyle &inherited,
           const Stylesheet *stylesheet = nullptr);

inline std::string attrOr(const std::unordered_map<std::string, std::string> &a,
                          const std::string &k, const std::string &def = "") {
  auto it = a.find(k);
  return it == a.end() ? def : it->second;
}
float attrF(const std::unordered_map<std::string, std::string> &a,
                   const std::string &k, float def = 0);

// Builds an id -> node index over the whole tree (including inside <defs>,
// which is exactly where <use> targets usually live). Called once per
// document before walking; the returned pointers stay valid for the
// lifetime of the root Node they point into, which parseString keeps
// alive for the whole parse — Document itself stores no tree pointers.
void
collectIds(const liteui_xml::Node &node,
           std::unordered_map<std::string, const liteui_xml::Node *> &idMap);

// Threaded through every walk() call. idMap resolves <use href="#id">
// targets; useStack guards against reference cycles (A uses B uses A) and
// caps total nesting depth so a pathological file can't recurse unbounded.
struct WalkContext {
  const std::unordered_map<std::string, const liteui_xml::Node *> *idMap;
  std::vector<const liteui_xml::Node *> useStack;
  const Stylesheet *stylesheet = nullptr;
};

void walk(const liteui_xml::Node &node, Mat2x3 parentTransform,
                 const InheritedStyle &inherited, Document &doc,
                 WalkContext &ctx, bool isUseTarget = false);

std::optional<Document> parseString(const std::string &xml);

std::optional<Document> parseFile(const std::string &path,
                                         std::string *errorOut = nullptr);

} // namespace liteui_svg
