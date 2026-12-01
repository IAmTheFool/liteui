#pragma once

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include "platform/win32_common.hpp"
#endif

#include "core/drop.hpp"

namespace liteui_drop {

#if defined(_WIN32)
// The window's OLE drop target: enter/over/leave/drop from IDropTarget become
// liteui_drop::Hooks calls. Used on the UI thread (OLE calls it there).
// Reads CF_HDROP (files) and CF_UNICODETEXT (text); always answers "copy"
// (or "link" when only that is allowed), never "move".
class OleDropTarget final : public IDropTarget {
public:
  using Convert = std::function<void(POINTL screen, float &x, float &y)>;
  OleDropTarget(Hooks h, Convert c) : hooks_(std::move(h)), convert_(std::move(c)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override;
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&ref_));
  }
  ULONG STDMETHODCALLTYPE Release() override;

  HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *obj, DWORD, POINTL pt,
                                      DWORD *effect) override;
  HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL pt, DWORD *effect) override;
  HRESULT STDMETHODCALLTYPE DragLeave() override {
    if (hooks_.leave)
      hooks_.leave();
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Drop(IDataObject *obj, DWORD, POINTL pt,
                                 DWORD *effect) override;

private:
  static bool has(IDataObject *o, CLIPFORMAT cf) {
    FORMATETC fe{cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    return o && o->QueryGetData(&fe) == S_OK;
  }
  static bool read(IDataObject *o, CLIPFORMAT cf, std::vector<uint8_t> &out);
  DWORD pick(DWORD allowed) const;

  LONG ref_ = 1;
  Hooks hooks_;
  Convert convert_;
  bool files_ = false, text_ = false, accept_ = false;
};
#endif // _WIN32

} // namespace liteui_drop
