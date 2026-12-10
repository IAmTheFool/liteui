#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// ---------------- Minimal XML parser (general-purpose subset) -----------
// Supports: elements, attributes, nested content, comments, PIs, DOCTYPE
// (with bracketed internal subset), CDATA sections, named + numeric
// character references, and concatenated text content per element.
// Still not a full XML implementation: no external entities, no DTD
// validation, no namespace resolution (prefixes are kept as plain name
// text, e.g. "xlink:href"), and mixed content order (interleaved text vs.
// child elements) is not preserved — all text at a given level is
// concatenated into that node's `text`, in document order, regardless of
// where child elements fall between the runs. That's sufficient for
// SVG (which never relies on interleaving) and most simple config/markup
// use; a caller needing faithful mixed-content order would need a
// different Node design (e.g. a single ordered vector of variant
// text/element children).
namespace liteui_xml {
struct Node { // NOLINT(bugprone-exception-escape)
  std::string tag;
  std::unordered_map<std::string, std::string> attrs;
  std::vector<Node> children;
  std::string text; // concatenated character data (CDATA + decoded entities)
};

inline void skipWs(const std::string &s, size_t &i) {
  while (i < s.size() && (unsigned char)s[i] <= ' ')
    ++i;
}

void appendUtf8(std::string &out, unsigned long cp);

std::string decodeEntities(const std::string &in);

std::string parseAttrValue(const std::string &s, size_t &i);

void parseAttrs(const std::string &s, size_t &i, Node &node);

// Skips a comment, processing instruction, or DOCTYPE (including a
// bracketed internal subset, which may itself contain '>' characters
// before the subset's closing ']'). Returns true if it consumed something.
bool skipMisc(const std::string &s, size_t &i);

bool parseElement(const std::string &s, size_t &i, Node &out);

std::optional<Node> parse(const std::string &xml);

} // namespace liteui_xml
