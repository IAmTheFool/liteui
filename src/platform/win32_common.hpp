#pragma once

// Everything a Win32 source of the library needs from the platform: the SDK
// headers (in the order they must be included) and a few helpers shared by
// several backends. Private; the public headers never include this.

#include <string>

#include "liteui/core/input.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <dwrite.h>
#include <dwrite_1.h>
#include <dxgiformat.h> // DXGI_FORMAT_R8G8B8A8_UNORM, used by Canvas::drawImage/putImageData
#include <shobjidl.h>
#include <wincodec.h>
#include <windows.h>
#include <ole2.h>     // OleInitialize, RegisterDragDrop, IDropTarget (file drop)
#include <shellapi.h> // DragAcceptFiles / DragQueryFileW (the WM_DROPFILES fallback)
#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#include <windowsx.h> // GET_X_LPARAM/GET_Y_LPARAM/GET_WHEEL_DELTA_WPARAM, used by the mouse-wheel handlers
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "d2d1")
#pragma comment(lib, "d3d11")
#pragma comment(lib, "dxgi")
#pragma comment(lib, "dwrite")
#pragma comment(lib, "windowscodecs")
#pragma comment(lib, "ole32")
#pragma comment(lib, "shell32")

// Converts a UTF-8 std::string to the UTF-16 wide string Win32/DirectWrite
// APIs require. File-scope (rather than a LiteUI member) because both
// LiteUI's WndProc path and liteui_text's DirectWrite layout builder need
// it, and DirectWrite objects aren't tied to any particular window.
std::wstring toWide(const std::string &s);
Key vkToKey(WPARAM vk);

KeyModifiers currentModifiers();
