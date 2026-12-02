// window/win32/win32_gpu.cpp
//
// LiteUIImpl, Win32 backend: DPI handling and the Direct3D/Direct2D device resources.

#include "window/window_impl.hpp"

UINT LiteUIImpl::dpiForWindow(HWND h) {
    using Fn = UINT(WINAPI *)(HWND);
    static Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void *>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    if (fn && h) {
      UINT d = fn(h);
      if (d)
        return d;
    }
    HDC dc = GetDC(nullptr); // system DPI (primary monitor once DPI-aware)
    int d = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc)
      ReleaseDC(nullptr, dc);
    return d > 0 ? static_cast<UINT>(d) : 96u;
  }

void LiteUIImpl::enablePerMonitorDpiAwareness() {
#if !defined(LITEUI_NO_DPI_AWARENESS)
    using Fn = BOOL(WINAPI *)(HANDLE);
    static Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void *>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"),
                       "SetProcessDpiAwarenessContext")));
    if (fn) // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
      fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));
#endif
  }

void LiteUIImpl::applyScale() {
    applyDpi();
    if (hasRoot_)
      root_.freeTextResources();
    if (scaleChanged_)
      scaleChanged_(); // the app re-derives its scale-dependent state
    RECT rc;
    if (hwnd_ && GetClientRect(hwnd_, &rc)) {
      const int pw = std::max<LONG>(1, rc.right - rc.left);
      const int ph = std::max<LONG>(1, rc.bottom - rc.top);
      width_ = static_cast<int>(std::ceil(pw / scale_));
      height_ = static_cast<int>(std::ceil(ph / scale_));
      resizeBackBuffer(static_cast<UINT>(pw), static_cast<UINT>(ph));
      if (deviceLost_)
        releaseDeviceResources(); // rebuilt by the next WM_PAINT
    }
    relayout();
    pollAndRelayout();
  }

void LiteUIImpl::applyDpi() {
    if (renderTarget_)
      renderTarget_->SetDpi(dpi(), dpi());
    if (canvasDc_)
      canvasDc_->SetDpi(dpi(), dpi());
  }

HRESULT LiteUIImpl::createBackBufferTarget() {
    IDXGISurface *surface = nullptr;
    HRESULT hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface));
    if (FAILED(hr))
      return hr;
    // The swap chain is in device pixels; the bitmap's dpi (96 * scale_)
    // makes one Direct2D unit one LOGICAL unit, so layout coordinates are
    // used as-is and land on the physical-resolution buffer.
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        dpi(), dpi());
    hr = renderTarget_->CreateBitmapFromDxgiSurface(surface, &props,
                                                    &backBuffer_);
    surface->Release();
    if (SUCCEEDED(hr)) {
      renderTarget_->SetTarget(backBuffer_);
      renderTarget_->SetDpi(dpi(), dpi()); // SetTarget may adopt the bitmap's
    }
    return hr;
  }

HRESULT LiteUIImpl::createDeviceResources() {
    // BGRA support is required for Direct2D interop. Try the GPU first,
    // fall back to WARP (Microsoft's software rasterizer) so the library
    // still runs on a machine without a usable GPU/driver.
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0,
                                        D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = E_FAIL;
    const D3D_DRIVER_TYPE types[] = {D3D_DRIVER_TYPE_HARDWARE,
                                     D3D_DRIVER_TYPE_WARP};
    for (D3D_DRIVER_TYPE type : types) {
      hr = D3D11CreateDevice(nullptr, type, nullptr,
                             D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                             ARRAYSIZE(levels), D3D11_SDK_VERSION,
                             &d3dDevice_, nullptr, nullptr);
      if (SUCCEEDED(hr))
        break;
    }
    if (FAILED(hr))
      return hr;

    IDXGIDevice *dxgiDevice = nullptr;
    IDXGIAdapter *adapter = nullptr;
    IDXGIFactory2 *dxgiFactory = nullptr;
    hr = d3dDevice_->QueryInterface(IID_PPV_ARGS(&dxgiDevice));
    if (SUCCEEDED(hr))
      hr = d2dFactory_->CreateDevice(dxgiDevice, &d2dDevice_);
    if (SUCCEEDED(hr))
      hr = d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
                                           &renderTarget_);
    if (SUCCEEDED(hr))
      hr = d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
                                           &canvasDc_);
    if (SUCCEEDED(hr))
      hr = dxgiDevice->GetAdapter(&adapter);
    if (SUCCEEDED(hr))
      hr = adapter->GetParent(IID_PPV_ARGS(&dxgiFactory));
    if (SUCCEEDED(hr)) {
      RECT rc;
      GetClientRect(hwnd_, &rc);
      DXGI_SWAP_CHAIN_DESC1 desc = {};
      desc.Width = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
      desc.Height = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));
      desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      desc.SampleDesc.Count = 1;
      desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      desc.BufferCount = 2;
      desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
      desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      desc.Scaling = DXGI_SCALING_STRETCH;
      hr = dxgiFactory->CreateSwapChainForHwnd(d3dDevice_, hwnd_, &desc,
                                               nullptr, nullptr, &swapChain_);
      if (SUCCEEDED(hr))
        dxgiFactory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
    }
    releaseCom(dxgiFactory);
    releaseCom(adapter);
    releaseCom(dxgiDevice);
    if (FAILED(hr))
      return hr;
    applyDpi();
    return createBackBufferTarget();
  }

void LiteUIImpl::releaseDeviceResources() {
    d2dTextures_.clear(); // bitmaps die with the device; rebuilt on demand
    if (hasRoot_)
      root_.freeTextResources();
    if (renderTarget_)
      renderTarget_->SetTarget(nullptr);
    if (canvasDc_)
      canvasDc_->SetTarget(nullptr);
    releaseCom(backBuffer_);
    releaseCom(canvasDc_);
    releaseCom(renderTarget_);
    releaseCom(swapChain_);
    releaseCom(d2dDevice_);
    releaseCom(d3dDevice_);
    deviceLost_ = false;
  }

void LiteUIImpl::ensureRenderTarget() {
    if (renderTarget_)
      return;
    if (FAILED(createDeviceResources())) {
      releaseDeviceResources();
      throw std::runtime_error("Direct3D 11 / Direct2D device creation failed");
    }
  }

void LiteUIImpl::resizeBackBuffer(UINT w, UINT h) {
    if (!swapChain_ || !renderTarget_)
      return;
    renderTarget_->SetTarget(nullptr);
    releaseCom(backBuffer_);
    HRESULT hr = swapChain_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
    if (SUCCEEDED(hr))
      hr = createBackBufferTarget();
    if (FAILED(hr))
      deviceLost_ = true;
  }

void LiteUIImpl::d2dFillRect(ID2D1RenderTarget *rt, float x, float y, float w, float h,
                   Color c) {
    ID2D1SolidColorBrush *brush = nullptr;
    rt->CreateSolidColorBrush(toD2DColor(c), &brush);
    if (brush) {
      rt->FillRectangle(D2D1::RectF(snapPx(x), snapPx(y), snapPx(x + w),
                                    snapPx(y + h)),
                        brush);
      brush->Release();
    }
  }
