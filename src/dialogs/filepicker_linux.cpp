// src/dialogs/filepicker_linux.cpp

#include "dialogs/filepicker.hpp"
#include "platform/linux_common.hpp"
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "liteui/platform/file_dialog.hpp"

namespace liteui_filepicker {

bool commandExists(const char *name) {
  std::string check = std::string("command -v ") + name + " >/dev/null 2>&1";
  return std::system(check.c_str()) == 0;
}

namespace {

// Very small shell-arg escaper: single-quote the whole thing, escaping any
// embedded single quotes. Titles/patterns here are app-supplied, but this
// keeps popen() safe regardless.
inline std::string shellQuote(const std::string &s) {
  std::string out = "'";
  for (char c : s)
    out += (c == '\'') ? "'\\''" : std::string(1, c);
  out += "'";
  return out;
}

// Our patterns are ';'-separated; zenity/kdialog want space-separated.
inline std::string spaceSeparated(const std::string &pattern) {
  std::string g = pattern;
  std::replace(g.begin(), g.end(), ';', ' ');
  return g;
}

// " --file-filter='Images | *.png *.jpg'" per filter (leading space each).
inline std::string zenityFilterArgs(const std::vector<FileFilter> &filters) {
  std::string args;
  for (auto &f : filters)
    args += " --file-filter=" +
            shellQuote(f.name + " | " + spaceSeparated(f.pattern));
  return args;
}

// kdialog wants one trailing arg: "*.png *.jpg|Images\n*.mp3|Audio".
// Returns " '<spec>'" (leading space), or "" when there are no filters.
inline std::string kdialogFilterArg(const std::vector<FileFilter> &filters) {
  if (filters.empty())
    return {};
  std::string spec;
  for (size_t i = 0; i < filters.size(); ++i) {
    if (i)
      spec += "\n";
    spec += spaceSeparated(filters[i].pattern) + "|" + filters[i].name;
  }
  return " " + shellQuote(spec);
}

// Runs whichever of the two commands matches an installed picker binary
// (zenity preferred). Returns the raw stdout, or nullopt if neither exists,
// the pipe failed, the user cancelled (non-zero exit), or output is empty.
inline std::optional<std::string> runPicker(const std::string &zenityCmd,
                                            const std::string &kdialogCmd) {
  std::string cmd;
  if (commandExists("zenity"))
    cmd = zenityCmd;
  else if (commandExists("kdialog"))
    cmd = kdialogCmd;
  else
    return std::nullopt; // no picker binary available
  cmd += " 2>/dev/null";

  FILE *pipe = popen(cmd.c_str(), "r");
  if (!pipe)
    return std::nullopt;
  std::string out;
  char buf[1024];
  while (fgets(buf, sizeof(buf), pipe))
    out += buf;
  int rc = pclose(pipe);
  if (rc != 0 || out.empty())
    return std::nullopt;
  return out;
}

inline void trimTrailingNewlines(std::string &s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
    s.pop_back();
}

inline std::vector<std::string> splitLines(const std::string &out) {
  std::vector<std::string> result;
  size_t start = 0;
  while (start <= out.size()) {
    size_t nl = out.find('\n', start);
    std::string line = out.substr(
        start, nl == std::string::npos ? std::string::npos : nl - start);
    while (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (!line.empty())
      result.push_back(std::move(line));
    if (nl == std::string::npos)
      break;
    start = nl + 1;
  }
  return result;
}

// Appends defaultExt to path if it doesn't already end in one of the
// extensions listed in `filters`' patterns. Keeps zenity/kdialog (which
// don't reliably force an extension the way Windows' dialog does) from
// producing "export" instead of "export.png".
inline std::string ensureExtension(std::string path,
                                   const std::string &defaultExt,
                                   const std::vector<FileFilter> &filters) {
  if (defaultExt.empty() || path.empty())
    return path;
  auto iequal = [](char a, char b) {
    return std::tolower(a) == std::tolower(b);
  };
  auto endsWithAny = [&](const std::string &p) {
    for (auto &f : filters) {
      size_t start = 0;
      while (start < f.pattern.size()) {
        size_t sep = f.pattern.find(';', start);
        std::string glob = f.pattern.substr(start, sep - start);
        // glob is like "*.png" — check the suffix after '*'
        size_t star = glob.find('*');
        if (star != std::string::npos) {
          std::string suffix = glob.substr(star + 1);
          if (suffix.size() <= p.size() &&
              std::equal(suffix.rbegin(), suffix.rend(), p.rbegin(), iequal))
            return true;
        }
        if (sep == std::string::npos)
          break;
        start = sep + 1;
      }
    }
    return false;
  };
  if (!filters.empty() && endsWithAny(path))
    return path;
  if (path.size() >= defaultExt.size() + 1 &&
      path[path.size() - defaultExt.size() - 1] == '.' &&
      std::equal(defaultExt.rbegin(), defaultExt.rend(), path.rbegin(), iequal))
    return path;
  return path + "." + defaultExt;
}

} // namespace

std::vector<std::string> pick(const Request &r) {
  const std::string t = shellQuote(r.title);
  const std::string zf = zenityFilterArgs(r.filters);
  const std::string kf = kdialogFilterArg(r.filters);
  std::string zen, kde;

  switch (r.mode) {
  case Mode::OpenFile:
    zen = "zenity --file-selection --title=" + t + zf;
    kde = "kdialog --getopenfilename . --title " + t + kf;
    break;
  case Mode::OpenFiles:
    zen = "zenity --file-selection --multiple --separator=" + shellQuote("\n") +
          " --title=" + t + zf;
    kde = "kdialog --getopenfilename . --multiple --separate-output "
          "--title " +
          t + kf;
    break;
  case Mode::SaveFile:
    zen = "zenity --file-selection --save --confirm-overwrite --title=" + t;
    if (!r.defaultName.empty())
      zen += " --filename=" + shellQuote(r.defaultName);
    zen += zf;
    // kdialog itself prompts on overwrite by default.
    kde = "kdialog --getsavefilename " +
          shellQuote(r.defaultName.empty() ? "." : r.defaultName) + kf +
          " --title " + t;
    break;
  case Mode::Folder:
  case Mode::SaveFolder:
    // zenity/kdialog have no separate "save" mode for directories; the
    // two modes differ only in the title the caller passes.
    zen = "zenity --file-selection --directory --title=" + t;
    kde = "kdialog --getexistingdirectory . --title " + t;
    break;
  }

  auto raw = runPicker(zen, kde);
  if (!raw)
    return {};

  if (r.mode == Mode::OpenFiles)
    return splitLines(*raw);

  trimTrailingNewlines(*raw);
  if (r.mode == Mode::SaveFile)
    *raw = ensureExtension(std::move(*raw), r.defaultExt, r.filters);
  return {std::move(*raw)};
}

} // namespace liteui_filepicker
