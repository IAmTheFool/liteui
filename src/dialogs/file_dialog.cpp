// src/dialogs/file_dialog.cpp
//
// The public picker functions (liteui/platform/file_dialog.hpp): thin wrappers
// over the platform pick() in filepicker_win32.cpp / filepicker_linux.cpp.

#include <liteui/platform/file_dialog.hpp>

#include <utility>

#include "dialogs/filepicker.hpp"

namespace liteui_filepicker {
std::optional<std::string> first(std::vector<std::string> &&v) {
  if (v.empty())
    return std::nullopt;
  return std::move(v.front());
}

} // namespace liteui_filepicker

// ---- Public API: platform-independent wrappers over pick() ----

std::optional<std::string>
openFilePicker(const std::string &title,
               const std::vector<FileFilter> &filters) {
  return liteui_filepicker::first(liteui_filepicker::pick(
      {liteui_filepicker::Mode::OpenFile, title, filters, {}, {}}));
}

std::vector<std::string>
openFilesPicker(const std::string &title,
                const std::vector<FileFilter> &filters) {
  return liteui_filepicker::pick(
      {liteui_filepicker::Mode::OpenFiles, title, filters, {}, {}});
}

std::optional<std::string>
saveFilePicker(const std::string &title, const std::string &defaultName,
               const std::vector<FileFilter> &filters,
               const std::string &defaultExt) {
  return liteui_filepicker::first(
      liteui_filepicker::pick({liteui_filepicker::Mode::SaveFile, title,
                               filters, defaultName, defaultExt}));
}

std::optional<std::string> openFolderPicker(const std::string &title) {
  return liteui_filepicker::first(liteui_filepicker::pick(
      {liteui_filepicker::Mode::Folder, title, {}, {}, {}}));
}

std::optional<std::string> saveFolderPicker(const std::string &title) {
  return liteui_filepicker::first(liteui_filepicker::pick(
      {liteui_filepicker::Mode::SaveFolder, title, {}, {}, {}}));
}
