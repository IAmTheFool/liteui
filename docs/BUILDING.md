# Building LiteUI

This guide covers building the LiteUI examples and tests from a checkout, and building *your own* program against the `liteui` library, on Windows (MSVC) and Linux (GCC, Wayland).

- [Requirements](#requirements)
- [Quick start](#quick-start)
- [Windows setup](#windows-setup)
- [Linux setup](#linux-setup)
- [Presets](#presets)
- [Configuring without presets](#configuring-without-presets)
- [CMake options](#cmake-options)
- [Where things end up](#where-things-end-up)
- [Examples](#examples)
- [Tests](#tests)
- [Profiling build](#profiling-build)
- [Using LiteUI in your own project](#using-liteui-in-your-own-project)
- [Wayland protocol bindings](#wayland-protocol-bindings)
- [Static analysis (clang-tidy)](#static-analysis-clang-tidy)
- [Troubleshooting](#troubleshooting)

## Requirements

| | Windows | Linux |
|---|---|---|
| Compiler | MSVC with C++23 support (`cl.exe`) | GCC with C++23 support (`g++`) |
| CMake | 3.21 or newer | 3.21 or newer |
| Generator | Ninja | Ninja |
| Display | Windows desktop | A **Wayland** session |
| Libraries | Windows SDK (`user32`, `gdi32`, `d3d11`, `dxgi`, `d2d1`, `dwrite`, `windowscodecs`, `ole32`) | See [Linux setup](#linux-setup) |
| GPU at run time | Direct3D 10.0 or newer feature level (falls back to the WARP software rasterizer if there is no usable GPU) | A driver with **OpenGL ES 3.0** through EGL |

CMake 3.21 is the minimum because the presets file uses preset schema version 3. The `liteui::liteui` target sets `cxx_std_23` for you.

Network access is needed on the first configure *only if* Catch2 v3 is not installed, because the tests then fetch v3.8.1 (see [Tests](#tests)).

## Quick start

From the repository root:

```sh
cmake --preset msvc-release          # Linux: gcc-release
cmake --build --preset msvc-release
ctest --preset msvc-release
```

Then run an example:

```sh
build/release/examples/hello/hello          # hello.exe on Windows
```

That is all most people need. The rest of this document explains each step and what to do when something goes wrong.

## Windows setup

1. Install **Visual Studio** (or the Build Tools) with the *Desktop development with C++* workload. This provides `cl.exe`, the Windows SDK, CMake and Ninja.
2. Open an **x64 Native Tools Command Prompt for VS** (or run `vcvars64.bat` in your shell). The MSVC presets pin the compiler to `cl.exe` and set the architecture/toolset *strategy* to `external`, which means CMake does not select the toolchain for you. The environment you launch from decides it. If `cl.exe` is not on `PATH`, configuration fails.
3. Run the commands from [Quick start](#quick-start) with the `msvc-*` presets.

Pass `/utf-8` to MSVC so source files are read as UTF-8 rather than the local code page. The examples do this themselves, and you should in your own targets:

```cmake
if(MSVC)
    target_compile_options(app PRIVATE /utf-8)
endif()
```

The sanitizer preset (`msvc-debug-asan`) needs the AddressSanitizer component of Visual Studio installed.

## Linux setup

LiteUI renders through Wayland, EGL and OpenGL ES 3.0, with Cairo and Pango for text, so you need the development packages for each of those. `CMakeLists.txt` finds them through `pkg-config`, one module each:

| pkg-config module | Used for |
|---|---|
| `wayland-client` | Core Wayland protocol |
| `wayland-cursor` | Resize/arrow cursors |
| `wayland-egl` | EGL window surface |
| `egl` | EGL context |
| `glesv2` | OpenGL ES rendering (the library sources include `GLES3/gl3.h`, so the package must ship the ES 3.0 headers) |
| `cairo` | Text rasterization (and canvas surfaces with `LITEUI_CANVAS_GL=OFF`) |
| `pangocairo` | Text shaping and layout |
| `xkbcommon` | Keyboard layout and keysyms |
| `libpng` | PNG decoding and encoding |
| `libjpeg` | JPEG decoding and encoding |

On Debian/Ubuntu (package names vary by distribution):

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
    libwayland-dev libxkbcommon-dev libcairo2-dev libpango1.0-dev \
    libegl-dev libgles-dev libpng-dev libjpeg-dev
```

You do **not** need `wayland-scanner` or the `wayland-protocols` package to build. The generated `xdg-shell`, `xdg-decoration` and `tablet-unstable-v2` (pen input) bindings are vendored in `platform/wayland-protocols/`. See [Wayland protocol bindings](#wayland-protocol-bindings) for when you would need them.

Linux builds also enable the C language (for those vendored `.c` files). Windows builds never compile any C.

The GPU driver must provide **OpenGL ES 3.0** (Mesa does on practically all current hardware). This applies to the window renderer itself, even if you turn the GL canvas backend off.

### Optional runtime tools

These are not needed to build, only for some features at run time:

| Feature | Tool | If missing |
|---|---|---|
| File and folder pickers | `zenity`, then `kdialog` | Pickers return `std::nullopt` or an empty vector |
| System clipboard | `wl-copy` + `wl-paste` (needs `WAYLAND_DISPLAY`), or `xclip` / `xsel` (needs `DISPLAY`) | A same-process buffer is used instead |

## Presets

`CMakePresets.json` defines configure, build and test presets. All of them use the **Ninja** generator (single-config, so the build type is fixed per preset).

| Preset | Toolchain | Build type | Extra |
|---|---|---|---|
| `msvc-debug` | MSVC | Debug | |
| `msvc-release` | MSVC | Release | |
| `msvc-debug-profile` | MSVC | Debug | `LITEUI_PROFILE=ON` |
| `msvc-release-profile` | MSVC | Release | `LITEUI_PROFILE=ON` |
| `msvc-debug-asan` | MSVC | Debug | `LITEUI_SANITIZE=ON` |
| `gcc-debug` | GCC | Debug | |
| `gcc-release` | GCC | Release | |
| `gcc-debug-profile` | GCC | Debug | `LITEUI_PROFILE=ON` |
| `gcc-release-profile` | GCC | Release | `LITEUI_PROFILE=ON` |
| `gcc-debug-asan` | GCC | Debug | `LITEUI_SANITIZE=ON` (ASan + UBSan) |

Some details worth knowing:

- **Host conditions.** The `msvc-*` presets only appear on a Windows host and the `gcc-*` presets only on a Linux host, so `cmake --list-presets` shows just the ones that apply to you.
- **Build directories.** Each preset builds in `build/<variant>/` (`build/debug`, `build/release`, `build/debug-asan`, `build/release-profile`, ...). The MSVC and GCC presets of the same variant share a directory name. That is harmless when each checkout lives on one OS, but if you share a checkout between Windows and Linux (a network drive, WSL over `/mnt/c`), configure into different directories or clean between switches.
- **Compilers.** The GCC presets set `CMAKE_C_COMPILER=gcc` and `CMAKE_CXX_COMPILER=g++`. To use Clang, configure manually.
- **Test presets** exist for `msvc-debug`, `msvc-release`, `msvc-debug-asan`, `gcc-debug`, `gcc-release` and `gcc-debug-asan`. They print output on failure, apply a 120 second default timeout (tests registered with `liteui_add_test` carry their own 60 second timeout, which takes precedence), and report an error if no tests are found.

Most CMake-aware IDEs read the presets file directly: Visual Studio ("Open Folder"), VS Code with the CMake Tools extension, and CLion.

Useful commands:

```sh
cmake --list-presets                        # configure presets for this host
cmake --build --preset gcc-release          # build everything
cmake --build --preset gcc-release --target liteui_hello   # build one target
ctest --preset gcc-release                  # run every test
ctest --preset gcc-release -R layout        # run tests whose name matches "layout"
```

Target names are prefixed (the hello example's target is `liteui_hello`) because CMake target names are global to the whole project. The resulting executable keeps its plain name.

## Configuring without presets

Ninja is a single-config generator, so you must pass the build type yourself:

```sh
cmake -S . -B build/mybuild -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/mybuild
```

On Windows, run this from a developer prompt so `cl.exe` and Ninja are found. Any option from the next section can be added with `-D`.

## CMake options

These are defined at the top level of the repository.

| Option | Default | Effect |
|---|---|---|
| `LITEUI_BUILD_TESTS` | `ON` | Find or fetch Catch2 and build the unit tests, including any `tests/` folder inside an example |
| `LITEUI_BUILD_EXAMPLES` | `ON` | Build the programs under `examples/` |
| `LITEUI_SANITIZE` | `OFF` | Build the tests with AddressSanitizer (plus UBSan on GCC/Clang) |
| `LITEUI_PROFILE` | `OFF` | Add `-DLITEUI_PROFILE` to everything that links `liteui::liteui` (see [Profiling build](#profiling-build)) |
| `LITEUI_CANVAS_GL` | `ON` | **Linux only.** Render `Canvas` nodes with the OpenGL ES 3.0 backend (GPU). Turn it `OFF` to fall back to the older Cairo canvas backend, which differs in a few behaviors (see [CANVAS.md](CANVAS.md#platform-differences)). Adds `-DLITEUI_CANVAS_GL` to everything that links `liteui::liteui`. Ignored on Windows, where canvases always render through Direct2D. |
| `LITEUI_EXAMPLE_<NAME>` | `ON` | One switch per example directory (see [Examples](#examples)) |

`LITEUI_BUILD_TESTS`, `LITEUI_BUILD_EXAMPLES` and `LITEUI_SANITIZE` only exist when LiteUI is the **top-level** project. When another project pulls LiteUI in with `add_subdirectory` or `FetchContent`, it never downloads Catch2 and never builds tests or examples. `LITEUI_PROFILE` and `LITEUI_CANVAS_GL` are available in both situations.

## Where things end up

With a preset, everything lands under `build/<variant>/`. Examples keep their directory structure:

```
build/release/examples/hello/hello          (hello.exe on Windows)
build/release/examples/counter/...
```

Ninja puts executables directly in the build tree (no `Debug/` or `Release/` subfolder) because each preset is single-config.

## Examples

Every subdirectory of `examples/` that has its own `CMakeLists.txt` is added automatically the next time CMake configures. Adding `examples/foo/CMakeLists.txt` and `examples/foo/main.cpp` is enough, with no list to edit. Each one gets an option named after its directory (uppercased, and converted to a valid C identifier):

| Directory | Option |
|---|---|
| `examples/hello` | `LITEUI_EXAMPLE_HELLO` |
| `examples/counter` | `LITEUI_EXAMPLE_COUNTER` |
| `examples/literoom` | `LITEUI_EXAMPLE_LITEROOM` |

Turn the heavy ones off when you do not need them:

```sh
cmake --preset gcc-release -DLITEUI_EXAMPLE_LITEROOM=OFF
```

An example's `CMakeLists.txt` only works inside the LiteUI tree. The hello example checks `if(NOT TARGET liteui::liteui)` and stops with an explanatory error otherwise.

The single-file demos in `examples/others/` have no `CMakeLists.txt` and are **not** part of this build. To try one, compile it like your own program (see [Using LiteUI in your own project](#using-liteui-in-your-own-project)) or give it a small `CMakeLists.txt` modelled on the hello example's.

## Tests

LiteUI uses Catch2 v3.

**How Catch2 is found.** The root `CMakeLists.txt` first looks for an installed Catch2 v3 (`apt install catch2`, vcpkg, Conan, ...). If none is found, it fetches the pinned release v3.8.1 with `FetchContent`, which needs network access and `git`. Catch2 is located once, in the root, so the core tests and every example's tests see the same `Catch2::Catch2WithMain`.

**What the suites are.** The core suite (`liteui_core`) is one translation unit, `tests/liteui_tests.cpp`. It links the `liteui` library, includes the library's private headers from `src/` to reach internals such as `liteui_layout`, `liteui_svg` and the clipboard, and then includes each case file from `tests/cases/*.inc`: core types, layout, platform, XML, and SVG paths, primitives and documents, and the GL canvas context (`canvas_gl_context.inc`, which runs it against a software renderer so no GPU is needed). New `.inc` files are picked up on the next configure. Examples with a `tests/` folder, such as `counter`, register their own tests through the same helper, `liteui_add_test()`.

**Running them.**

```sh
ctest --preset gcc-release
ctest --preset gcc-release -R liteui_core      # only the core suite
ctest --preset gcc-release --output-on-failure # (already on in the test presets)
```

Test names look like `liteui_core.<Catch2 test case name>`.

**Sanitizers.** Use the `*-asan` presets (or `-DLITEUI_SANITIZE=ON`) to build the tests with AddressSanitizer, plus UBSan on GCC and Clang.

For the helpers, tags, sanitizer details and how to write a new test, see [TESTING.md](TESTING.md).

**Turning tests off** (faster configure, no Catch2):

```sh
cmake --preset gcc-release -DLITEUI_BUILD_TESTS=OFF
```

## Profiling build

Configure with `LITEUI_PROFILE=ON`, either with a `*-profile` preset or by hand:

```sh
cmake --preset gcc-release-profile
cmake --build --preset gcc-release-profile
```

Programs built this way print a short report to **stderr** about once per second, giving the average and worst-case time (in milliseconds) and the run count of each stage: mouse handling, painting, canvas drawing, canvas blits and presenting. With the option off, the profiler expands to nothing.

> **Windows only for now.** The timing probes exist only in the Windows backend. A Linux build with `LITEUI_PROFILE` compiles and runs normally but prints nothing. The stage list, how to read the output and the known gaps are in [PROFILING.md](PROFILING.md).

Without CMake, define `LITEUI_PROFILE` when compiling the library's sources (see [Without CMake](#without-cmake)).

## Using LiteUI in your own project

LiteUI is a **static library** plus a set of public headers. Your own code needs only the headers; the library carries the platform backend and its dependencies.

```cpp
#include <liteui/liteui.hpp>
```

### With CMake: `add_subdirectory` or `FetchContent`

```cmake
add_subdirectory(path/to/liteui)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE liteui::liteui)
```

Or with `FetchContent`:

```cmake
include(FetchContent)
FetchContent_Declare(liteui
    GIT_REPOSITORY <your liteui repository URL>
    GIT_TAG        main)
FetchContent_MakeAvailable(liteui)
```

Linking `liteui::liteui` is all you need: the include path, `cxx_std_23`, `/utf-8` on MSVC, the platform libraries, and (on Linux) the vendored `liteui_wayland_protocols` static library all come with it. The platform libraries are private to LiteUI, so your own code compiles without the Wayland, Cairo, Pango or EGL include paths.

### With CMake: an installed copy

Build and install LiteUI once, then find it from any project:

```sh
cmake -S path/to/liteui -B build/liteui-release -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DLITEUI_BUILD_TESTS=OFF -DLITEUI_BUILD_EXAMPLES=OFF
cmake --build build/liteui-release
cmake --install build/liteui-release --prefix /path/to/prefix
```

```cmake
find_package(liteui REQUIRED)     # configure with -DCMAKE_PREFIX_PATH=/path/to/prefix
target_link_libraries(app PRIVATE liteui::liteui)
```

The install tree contains `include/liteui/`, the static library (and, on Linux, the Wayland protocol library it depends on) and the package files under `lib/cmake/liteui/`. On Linux the package looks the system libraries up again with `pkg-config`, so the same development packages ([Linux setup](#linux-setup)) must be present when your project configures. The version check is `SameMinorVersion`: before 1.0, a minor bump may break the API.

`tests/consumer/` is a small program that builds both ways (installed package and `add_subdirectory`) and runs; the `Consumer check` workflow does exactly that on Windows and Linux. Use it as a template.

### Library options

Set these when configuring LiteUI; they apply to the library itself, because it is compiled once:

| Option | Default | Effect |
|---|---|---|
| `LITEUI_INSTALL` | `ON` top-level, `OFF` as a subproject | Install rules and the `liteui` CMake package |
| `LITEUI_NO_DPI_AWARENESS` | `OFF` | Windows: do not make the process DPI aware |
| `LITEUI_NO_PNG_SCALE16` | `OFF` | Linux: do not use libpng's 16-to-8-bit scaling |

For a subproject build, set them before adding LiteUI:

```cmake
set(LITEUI_NO_DPI_AWARENESS ON CACHE BOOL "" FORCE)
add_subdirectory(path/to/liteui)
```

### Without CMake

Build the library from its sources, then link it. These commands are a starting point; adjust paths to your layout. The platform-specific sources are told apart by name: Windows ones contain `win32`, `dwrite`, `codec_wic` or `d2d`; Linux ones contain `wayland`, `linux`, `pango`, `png_jpeg`, `/gl/` or are `keymap.cpp` under `platform/wayland/`. Everything else is shared (this is the same split as the `if(WIN32)` / `else()` lists in `CMakeLists.txt`).

**Windows (MSVC, from a developer prompt).** Compile the shared and Windows-specific sources listed in `CMakeLists.txt` (27 files: everything under `src/` that is not in the Linux list) with `cl /std:c++latest /EHsc /utf-8 /c /I include /I src <files>`, and archive the objects with `lib /OUT:liteui.lib *.obj`. The Windows system libraries are requested by `#pragma comment(lib, ...)` inside the objects (`user32 gdi32 d2d1 d3d11 dxgi dwrite windowscodecs ole32 shell32`), so linking your program needs only the archive:

```bat
cl /std:c++latest /EHsc /utf-8 /I path\to\liteui\include main.cpp liteui.lib
```

Because the file list is long, building the library through CMake (above) is the less error-prone route on Windows.

**Linux (GCC).** The vendored protocol files are C, so compile them with a C compiler:

```sh
L=path/to/liteui
P=$L/platform/wayland-protocols
DEPS="wayland-client wayland-cursor wayland-egl cairo pangocairo egl glesv2 xkbcommon libpng libjpeg"

mkdir -p obj && cd obj
for f in $P/*-protocol.c; do gcc -c $f; done
g++ -std=c++23 -O2 -c -I$L/include -I$L/src -I$P $(pkg-config --cflags $DEPS) \
    $(find $L/src -name '*.cpp' | grep -v -E 'win32|dwrite|codec_wic|d2d')
ar rcs libliteui.a *.o
cd ..

g++ -std=c++23 -I$L/include main.cpp obj/libliteui.a $(pkg-config --libs $DEPS) -o app
```

The `-I$P` is required while compiling the library: its sources include `xdg-shell-client-protocol.h`, `xdg-decoration-client-protocol.h` and the other generated headers by bare name. Your own program does not need it.

## Wayland protocol bindings

This variant of LiteUI **vendors** the generated bindings, so a consumer building on Linux needs only the runtime libraries above. The expected files are:

```
platform/wayland-protocols/xdg-shell-protocol.c
platform/wayland-protocols/xdg-shell-client-protocol.h
platform/wayland-protocols/xdg-decoration-protocol.c
platform/wayland-protocols/xdg-decoration-client-protocol.h
platform/wayland-protocols/tablet-protocol.c               (pen input)
platform/wayland-protocols/tablet-client-protocol.h        (tablet-unstable-v2)
```

The trade-off is that the vendored files are frozen at the `wayland-protocols` version that generated them. A maintainer picks up upstream changes by regenerating and committing them.

### Regenerating

The `regen-protocols` target exists whenever `wayland-scanner` and the `wayland-protocols` package are both available. It creates the directory if needed and regenerates all six files from the installed protocol XML (`stable/xdg-shell/xdg-shell.xml`, `unstable/xdg-decoration/xdg-decoration-unstable-v1.xml` and `unstable/tablet/tablet-unstable-v2.xml`):

```sh
sudo apt install libwayland-bin wayland-protocols
cmake --build build/release --target regen-protocols
git add platform/wayland-protocols && git commit
```

Then re-run the configure step.

### What happens when files are missing

All six files must exist. If any is missing, configuration behaves like this:

| Situation | Result |
|---|---|
| `wayland-scanner` and `wayland-protocols` are available | A **warning**. Configure continues so the `regen-protocols` target exists for you to run. The `liteui_wayland_protocols` library is skipped until the files exist, so the build will not link or compile until you regenerate and re-configure. |
| They are not available | A **fatal error** that tells you which files are missing and which packages to install. |

Windows never needs any of this.

## Static analysis (clang-tidy)

The repository has a [`.clang-tidy`](../.clang-tidy) at its root. It enables the correctness, performance and portability checks (`bugprone-*`, `clang-analyzer-*`, `concurrency-*`, `misc-*`, `performance-*`, `portability-*`) and the `modernize-*` and `readability-*` checks that find real problems, and switches off the pure style checks that contradict how the code is written on purpose. Findings are warnings, not errors. clang-tidy reads the build's compile commands:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
clang-tidy -p build src/core/layout.cpp

# the whole Linux library (the file filter is the same split as in "Without CMake"):
clang-tidy -p build $(find src -name '*.cpp' | grep -v -E 'win32|dwrite|codec_wic|d2d')
```

Only the library's own headers (`include/liteui/` and `src/`) are diagnosed, not system headers or the vendored Wayland bindings. Run it on the platform whose sources you are checking: the compile database only lists that platform's files.

## Troubleshooting

**`cl.exe` not found / CMake cannot determine the compiler (Windows).**
You are not in a developer prompt. Open an *x64 Native Tools Command Prompt for VS*, or run `vcvars64.bat`, then configure again. The MSVC presets deliberately leave toolchain selection to the environment.

**`cmake --list-presets` does not show the preset I want.**
Presets are conditioned on the host OS: `msvc-*` on Windows only, `gcc-*` on Linux only.

**`pkg_check_modules` fails with "No package '...' found" (Linux).**
Install the development package for the named module, using the table in [Linux setup](#linux-setup). Make sure `pkg-config` itself is installed.

**Fatal error about missing vendored Wayland protocol files.**
See [What happens when files are missing](#what-happens-when-files-are-missing). Install `libwayland-bin` and `wayland-protocols`, run `regen-protocols`, commit the result, and re-run CMake.

**`xdg-shell-client-protocol.h: No such file or directory`.**
You are compiling the library's own sources by hand without the protocol directory on the include path. Add `-I platform/wayland-protocols`. Your application code never needs it (the public headers do not include protocol headers); if you see this from your own file, you are including a private header from `src/`.

**Undefined references to `LiteUI::...`, `View::...` or `liteui_image::...`.**
The program is not linking the `liteui` library. Link `liteui::liteui` (CMake), or `libliteui.a` followed by the platform libraries (command line; the library must come before the libraries it needs).

**Duplicate symbol / multiple definition errors at link time.**
The library's sources were compiled into your program *and* `libliteui.a` is linked as well. Do one or the other.

**`find_package(liteui)` fails on Linux with "No package '...' found".**
The installed package looks the system libraries up again through `pkg-config`. Install the development packages from [Linux setup](#linux-setup) and make sure `pkg-config` is installed.

**The program throws `std::runtime_error` at startup on Linux.**
The backend reports initialization failures with exceptions. "Failed to connect to Wayland display" means you are not in a Wayland session (or `WAYLAND_DISPLAY` is not set, for example over SSH or in a container). "Missing required Wayland globals" means the compositor did not offer an interface LiteUI needs. A message saying LiteUI "needs an OpenGL ES 3.0 capable EGL driver" (or that it got an older GL version) means the EGL driver cannot provide ES 3.0, which usually points to missing GPU drivers or Mesa libraries, or a software or remote-desktop GL stack that only offers ES 2.0. Any other EGL error is an initialization failure of the same kind.

**`GLES3/gl3.h: No such file or directory` (Linux).**
The OpenGL ES development package you installed only has the ES 2.0 headers, or is missing. Install the one that ships `GLES3/gl3.h` (on Debian/Ubuntu, `libgles-dev`).

**Garbled non-ASCII text in source on MSVC.**
Add `/utf-8` to your compile options (linking `liteui::liteui` does it for you).

**Catch2 download fails at configure.**
Install Catch2 v3 from your package manager or vcpkg so the root `CMakeLists.txt` finds it, or configure with `-DLITEUI_BUILD_TESTS=OFF`.

**File dialogs never appear (Linux).**
Install `zenity` or `kdialog`. Without either, the pickers return an empty result.

**Copy/paste does not reach other applications (Linux).**
Install `wl-clipboard` (Wayland) or `xclip` / `xsel` (X11/XWayland). Without them LiteUI keeps the clipboard in a process-local buffer.

**I changed the sanitizer or profiler setting and nothing changed.**
Those are cached CMake variables. Use a preset's own build directory, pass the option again explicitly, or delete the build directory.
