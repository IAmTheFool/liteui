// src/dialogs/filepicker_win32.cpp

#include "dialogs/filepicker.hpp"
#include "platform/win32_common.hpp"
#include <cstddef>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "liteui/platform/file_dialog.hpp"

namespace liteui_filepicker {

namespace {
// RAII CoInitializeEx/CoUninitialize. Only balances the call when WE were
// the ones to initialize COM (S_OK); S_FALSE / RPC_E_CHANGED_MODE mean the
// host app already did, and must not be uninitialized by us.
struct ComScope {
  bool owns;
  ComScope()
      : owns(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED |
                                         COINIT_DISABLE_OLE1DDE) == S_OK) {}
  ~ComScope() {
    if (owns)
      CoUninitialize();
  }
  ComScope(const ComScope &) = delete;
  ComScope &operator=(const ComScope &) = delete;
};

// COMDLG_FILTERSPEC just points at wide strings we own, so the backing
// wstrings must outlive SetFileTypes/Show — hence a struct held by caller.
struct FilterSpecs {
  std::vector<std::wstring> names, patterns;
  std::vector<COMDLG_FILTERSPEC> specs;

  explicit FilterSpecs(const std::vector<FileFilter> &filters) {
    names.reserve(filters.size());
    patterns.reserve(filters.size());
    for (auto &f : filters) {
      names.push_back(toWide(f.name));
      patterns.push_back(toWide(f.pattern));
    }
    for (size_t i = 0; i < filters.size(); ++i)
      specs.push_back({names[i].c_str(), patterns[i].c_str()});
  }
  void applyTo(IFileDialog *dlg) {
    if (!specs.empty())
      dlg->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
  }
};

// Appends the item's filesystem path (UTF-8) to `out`. Releases `item`.
inline void appendItemPath(IShellItem *item, std::vector<std::string> &out) {
  PWSTR path = nullptr;
  if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
    int len =
        WideCharToMultiByte(CP_UTF8, 0, path, -1, nullptr, 0, nullptr, nullptr);
    std::string s(len > 0 ? static_cast<size_t>(len - 1) : 0, '\0');
    if (len > 0)
      WideCharToMultiByte(CP_UTF8, 0, path, -1, s.data(), len, nullptr,
                          nullptr);
    out.push_back(std::move(s));
    CoTaskMemFree(path);
  }
  item->Release();
}

template <class Dlg> struct DialogClsid;
template <> struct DialogClsid<IFileOpenDialog> {
  static const CLSID &get() { return CLSID_FileOpenDialog; }
};
template <> struct DialogClsid<IFileSaveDialog> {
  static const CLSID &get() { return CLSID_FileSaveDialog; }
};

// The one place that creates, configures, shows and harvests an
// IFileOpenDialog / IFileSaveDialog. `extraOpts` are OR'd into FOS_*.
template <class Dlg>
std::vector<std::string> showDialog(const Request &r, DWORD extraOpts) {
  ComScope com;

  Dlg *dlg = nullptr;
  if (FAILED(CoCreateInstance(DialogClsid<Dlg>::get(), nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
    return {};

  dlg->SetTitle(toWide(r.title).c_str());
  if (extraOpts) {
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | extraOpts);
  }
  if (!r.defaultName.empty())
    dlg->SetFileName(toWide(r.defaultName).c_str());
  // Prompt-on-overwrite is IFileSaveDialog's default, so nothing to request.
  if (!r.defaultExt.empty())
    dlg->SetDefaultExtension(toWide(r.defaultExt).c_str());

  FilterSpecs filters(r.filters);
  filters.applyTo(dlg);

  std::vector<std::string> out;
  if (SUCCEEDED(dlg->Show(nullptr))) // blocks until closed
  {
    bool collected = false;
    if constexpr (std::is_same_v<Dlg, IFileOpenDialog>) {
      if (r.mode == Mode::OpenFiles) {
        collected = true;
        IShellItemArray *items = nullptr;
        if (SUCCEEDED(dlg->GetResults(&items))) {
          DWORD count = 0;
          items->GetCount(&count);
          for (DWORD i = 0; i < count; ++i) {
            IShellItem *item = nullptr;
            if (SUCCEEDED(items->GetItemAt(i, &item)))
              appendItemPath(item, out);
          }
          items->Release();
        }
      }
    }
    if (!collected) {
      IShellItem *item = nullptr;
      if (SUCCEEDED(dlg->GetResult(&item)))
        appendItemPath(item, out);
    }
  }
  dlg->Release();
  return out;
}

} // namespace

std::vector<std::string> pick(const Request &r) {
  switch (r.mode) {
  case Mode::OpenFile:
    return showDialog<IFileOpenDialog>(r, 0);
  case Mode::OpenFiles:
    return showDialog<IFileOpenDialog>(r, FOS_ALLOWMULTISELECT);
  case Mode::SaveFile:
    return showDialog<IFileSaveDialog>(r, 0);
  case Mode::Folder:
    return showDialog<IFileOpenDialog>(r, FOS_PICKFOLDERS);
  case Mode::SaveFolder:
    return showDialog<IFileSaveDialog>(r, FOS_PICKFOLDERS);
  }
  return {};
}

} // namespace liteui_filepicker
