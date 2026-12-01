// src/platform/win32_drop_target.cpp

#include "platform/win32_drop_target.hpp"
#include "platform/win32_common.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace liteui_drop {

HRESULT STDMETHODCALLTYPE OleDropTarget::QueryInterface(REFIID riid, void **ppv) {
    if (!ppv)
      return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDropTarget) {
      *ppv = static_cast<IDropTarget *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }

ULONG STDMETHODCALLTYPE OleDropTarget::Release() {
    const LONG r = InterlockedDecrement(&ref_);
    if (r == 0)
      delete this;
    return static_cast<ULONG>(r);
  }

HRESULT STDMETHODCALLTYPE OleDropTarget::DragEnter(IDataObject *obj, DWORD, POINTL pt,
                                      DWORD *effect) {
    files_ = has(obj, CF_HDROP);
    text_ = has(obj, CF_UNICODETEXT);
    float x = 0, y = 0;
    convert_(pt, x, y);
    accept_ = hooks_.enter && hooks_.enter(x, y, files_, text_);
    *effect = pick(*effect);
    return S_OK;
  }

HRESULT STDMETHODCALLTYPE OleDropTarget::DragOver(DWORD, POINTL pt, DWORD *effect) {
    float x = 0, y = 0;
    convert_(pt, x, y);
    accept_ = hooks_.over && hooks_.over(x, y);
    *effect = pick(*effect);
    return S_OK;
  }

HRESULT STDMETHODCALLTYPE OleDropTarget::Drop(IDataObject *obj, DWORD, POINTL pt,
                                 DWORD *effect) {
    float x = 0, y = 0;
    convert_(pt, x, y);
    std::vector<std::string> paths;
    std::string text;
    std::vector<uint8_t> blob;
    if (read(obj, CF_HDROP, blob))
      paths = parseDropFiles(blob.data(), blob.size());
    if (paths.empty() && read(obj, CF_UNICODETEXT, blob)) {
      const auto *u = reinterpret_cast<const char16_t *>(blob.data());
      size_t n = blob.size() / 2, len = 0;
      while (len < n && u[len] != 0)
        ++len;
      text = utf16ToUtf8(u, len);
    }
    bool handled = false;
    if (hooks_.drop && (!paths.empty() || !text.empty()))
      handled = hooks_.drop(x, y, std::move(paths), std::move(text));
    else if (hooks_.leave)
      hooks_.leave(); // nothing usable: clear the highlight
    accept_ = handled;
    *effect = pick(*effect);
    return S_OK;
  }

bool OleDropTarget::read(IDataObject *o, CLIPFORMAT cf, std::vector<uint8_t> &out) {
    out.clear();
    if (!o)
      return false;
    FORMATETC fe{cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM sm{};
    if (FAILED(o->GetData(&fe, &sm)))
      return false;
    bool ok = false;
    if (sm.tymed == TYMED_HGLOBAL && sm.hGlobal) {
      const SIZE_T sz = GlobalSize(sm.hGlobal);
      if (const void *p = GlobalLock(sm.hGlobal)) {
        out.assign(static_cast<const uint8_t *>(p),
                   static_cast<const uint8_t *>(p) + sz);
        GlobalUnlock(sm.hGlobal);
        ok = true;
      }
    }
    ReleaseStgMedium(&sm);
    return ok;
  }

DWORD OleDropTarget::pick(DWORD allowed) const {
    if (!accept_)
      return DROPEFFECT_NONE;
    if (allowed & DROPEFFECT_COPY)
      return DROPEFFECT_COPY;
    if (allowed & DROPEFFECT_LINK)
      return DROPEFFECT_LINK;
    return DROPEFFECT_NONE; // never "move": we do not delete the source
  }

} // namespace liteui_drop
