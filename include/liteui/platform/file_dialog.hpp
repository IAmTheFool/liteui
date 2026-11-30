#pragma once

#include <optional>
#include <string>
#include <vector>

// A single filter entry — Windows-style pattern syntax on both platforms
// ("*.png;*.jpg"), so one filter list works unmodified either way.
struct FileFilter {
  std::string name;
  std::string pattern; // ';'-separated globs, e.g. "*.png;*.jpg"
};

// Blocks until the user picks a file or cancels. Returns the chosen path,
// or std::nullopt on cancel/failure. Safe to call from an onClick handler —
// it's a modal, synchronous call on both platforms, matching how
// IFileOpenDialog::Show() already blocks.
std::optional<std::string>
openFilePicker(const std::string &title = "Open File",
               const std::vector<FileFilter> &filters = {});

// Like openFilePicker, but the user may select several files (Ctrl / Shift).
// Returns the chosen paths, or an empty vector on cancel/failure.
std::vector<std::string>
openFilesPicker(const std::string &title = "Open Files",
                const std::vector<FileFilter> &filters = {});

// Blocks until the user picks a save location or cancels. `defaultName` is
// the pre-filled filename (e.g. "export.png"); `defaultExt` (no leading
// dot, e.g. "png") gets appended if the user's typed name doesn't already
// end in a known extension from `filters`. Returns the chosen path, or
// std::nullopt on cancel/failure.
std::optional<std::string>
saveFilePicker(const std::string &title = "Save File",
               const std::string &defaultName = "",
               const std::vector<FileFilter> &filters = {},
               const std::string &defaultExt = "");

// Blocks until the user picks a folder or cancels. Unlike files, folders
// have no natural "open" vs "save" distinction — saveFolderPicker exists
// purely to offer a different default title/button framing (e.g. "Select
// Folder" for a save-destination use case). Returns the chosen path, or
// std::nullopt on cancel/failure.
std::optional<std::string>
openFolderPicker(const std::string &title = "Open Folder");

std::optional<std::string>
saveFolderPicker(const std::string &title = "Select Folder");
