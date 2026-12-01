// src/svg/xml.cpp
//
// XML parser.

#include "svg/xml.hpp"
#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace liteui_xml {

void appendUtf8(std::string &out, unsigned long cp) {
  if (cp <= 0x7F) {
    out += (char)cp;
  } else if (cp <= 0x7FF) {
    out += (char)(0xC0 | (cp >> 6));
    out += (char)(0x80 | (cp & 0x3F));
  } else if (cp <= 0xFFFF) {
    out += (char)(0xE0 | (cp >> 12));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  } else {
    out += (char)(0xF0 | (cp >> 18));
    out += (char)(0x80 | ((cp >> 12) & 0x3F));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  }
}

std::string decodeEntities(const std::string &in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size();) {
    if (in[i] == '&') {
      size_t semi = in.find(';', i);
      if (semi != std::string::npos && semi - i <= 12) {
        std::string ent = in.substr(i + 1, semi - i - 1);
        if (ent == "amp") {
          out += '&';
          i = semi + 1;
          continue;
        }
        if (ent == "lt") {
          out += '<';
          i = semi + 1;
          continue;
        }
        if (ent == "gt") {
          out += '>';
          i = semi + 1;
          continue;
        }
        if (ent == "quot") {
          out += '"';
          i = semi + 1;
          continue;
        }
        if (ent == "apos") {
          out += '\'';
          i = semi + 1;
          continue;
        }
        if (ent.size() > 1 && ent[0] == '#') {
          bool hex = ent.size() > 2 && (ent[1] == 'x' || ent[1] == 'X');
          const char *numStart = ent.c_str() + (hex ? 2 : 1);
          char *end = nullptr;
          unsigned long cp = std::strtoul(numStart, &end, hex ? 16 : 10);
          if (end && *end == '\0') {
            appendUtf8(out, cp);
            i = semi + 1;
            continue;
          }
        }
      }
    }
    out += in[i++];
  }
  return out;
}

std::string parseAttrValue(const std::string &s, size_t &i) {
  char q = s[i++];
  size_t start = i;
  while (i < s.size() && s[i] != q)
    ++i;
  std::string raw = s.substr(start, i - start);
  if (i < s.size())
    ++i;
  return decodeEntities(raw);
}

void parseAttrs(const std::string &s, size_t &i, Node &node) {
  while (true) {
    skipWs(s, i);
    if (i >= s.size() || s[i] == '>' || s[i] == '/' || s[i] == '?')
      break;
    size_t nameStart = i;
    while (i < s.size() && s[i] != '=' && (unsigned char)s[i] > ' ' &&
           s[i] != '>' && s[i] != '/')
      ++i;
    std::string name = s.substr(nameStart, i - nameStart);
    skipWs(s, i);
    std::string value;
    if (i < s.size() && s[i] == '=') {
      ++i;
      skipWs(s, i);
      if (i < s.size() && (s[i] == '"' || s[i] == '\''))
        value = parseAttrValue(s, i);
      else {
        // Unquoted attribute value (invalid XML, but tolerate it — common
        // in hand-written or HTML-ish markup).
        size_t vs = i;
        while (i < s.size() && (unsigned char)s[i] > ' ' && s[i] != '>' &&
               s[i] != '/')
          ++i;
        value = decodeEntities(s.substr(vs, i - vs));
      }
    }
    if (!name.empty())
      node.attrs[name] = value;
  }
}

bool skipMisc(const std::string &s, size_t &i) {
  if (s.compare(i, 4, "<!--") == 0) {
    size_t end = s.find("-->", i);
    i = (end == std::string::npos) ? s.size() : end + 3;
    return true;
  }
  if (s.compare(i, 2, "<?") == 0) {
    size_t end = s.find("?>", i);
    i = (end == std::string::npos) ? s.size() : end + 2;
    return true;
  }
  if (s.compare(i, 9, "<![CDATA[") != 0 && s.compare(i, 2, "<!") == 0) {
    size_t j = i + 2;
    int depth = 0;
    while (j < s.size()) {
      if (s[j] == '[')
        ++depth;
      else if (s[j] == ']')
        --depth;
      else if (s[j] == '>' && depth <= 0) {
        ++j;
        break;
      }
      ++j;
    }
    i = j;
    return true;
  }
  return false;
}

bool parseElement(const std::string &s, size_t &i, Node &out) {
  skipWs(s, i);
  while (i < s.size() && s[i] == '<' && skipMisc(s, i))
    skipWs(s, i);
  if (i >= s.size() || s[i] != '<')
    return false;
  ++i;
  size_t nameStart = i;
  while (i < s.size() && (unsigned char)s[i] > ' ' && s[i] != '>' &&
         s[i] != '/')
    ++i;
  out.tag = s.substr(nameStart, i - nameStart);
  parseAttrs(s, i, out);
  skipWs(s, i);
  if (i < s.size() && s[i] == '/') {
    ++i;
    if (i < s.size() && s[i] == '>')
      ++i;
    return true;
  }
  if (i < s.size() && s[i] == '>')
    ++i;
  while (true) {
    if (i >= s.size())
      break;
    if (s.compare(i, 2, "</") == 0) {
      size_t end = s.find('>', i);
      i = (end == std::string::npos) ? s.size() : end + 1;
      break;
    }
    if (s.compare(i, 9, "<![CDATA[") == 0) {
      size_t start = i + 9;
      size_t end = s.find("]]>", start);
      size_t stop = (end == std::string::npos) ? s.size() : end;
      out.text += s.substr(start, stop - start); // raw, no entity decoding
      i = (end == std::string::npos) ? s.size() : end + 3;
      continue;
    }
    if (s[i] == '<') {
      if (skipMisc(s, i))
        continue;
      Node child;
      if (!parseElement(s, i, child))
        break;
      out.children.push_back(std::move(child));
      continue;
    }
    size_t next = s.find('<', i);
    size_t stop = (next == std::string::npos) ? s.size() : next;
    out.text += decodeEntities(s.substr(i, stop - i));
    i = stop;
  }
  return true;
}

std::optional<Node> parse(const std::string &xml) {
  size_t i = 0;
  Node root;
  if (!parseElement(xml, i, root))
    return std::nullopt;
  return root;
}

} // namespace liteui_xml
