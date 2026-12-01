#pragma once

#include <optional>
#include <string>
#include <vector>
#include "liteui/platform/file_dialog.hpp"

#if defined(_WIN32)
#include "platform/win32_common.hpp"
#else
#include "platform/linux_common.hpp"
#endif

namespace liteui_filepicker {

enum class Mode {
  OpenFile,
  OpenFiles,
  SaveFile,
  Folder,    // pick an existing folder
  SaveFolder // same, but "Save"/"Select" framing where the platform has it
};

struct Request {
  Mode mode;
  std::string title;
  std::vector<FileFilter> filters;
  std::string defaultName; // SaveFile only
  std::string defaultExt;  // SaveFile only
};

std::optional<std::string> first(std::vector<std::string> &&v);

#if defined(_WIN32)
std::vector<std::string> pick(const Request &r);
#endif // _WIN32

#if !defined(_WIN32)
bool commandExists(const char *name);

std::vector<std::string> pick(const Request &r);
#endif // !_WIN32

} // namespace liteui_filepicker
