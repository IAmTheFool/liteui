cmake_minimum_required(VERSION 3.21)

# The version lives in one place: include/liteui/version.hpp.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/include/liteui/version.hpp" _liteui_version_hpp)
string(REGEX MATCH "LITEUI_VERSION_MAJOR ([0-9]+)" _ "${_liteui_version_hpp}")
set(_liteui_version_major "${CMAKE_MATCH_1}")
string(REGEX MATCH "LITEUI_VERSION_MINOR ([0-9]+)" _ "${_liteui_version_hpp}")
set(_liteui_version_minor "${CMAKE_MATCH_1}")

project(liteui VERSION ${_liteui_version_major}.${_liteui_version_minor} LANGUAGES CXX)

include(GNUInstallDirs)

# C is only needed on Linux, for the vendored Wayland protocol .c files.
# Windows builds never compile any C, so don't require a C toolchain there.
if(NOT WIN32)
    enable_language(C)
endif()

# ------------------------------------------------------------------------
# liteui::liteui — the compiled library (STATIC).
#
# The public headers live in include/liteui/ (umbrella: <liteui/liteui.hpp>)
# and the implementation is compiled into the library, so consumers do:
#
#     add_subdirectory(path/to/liteui)          # or FetchContent
#     target_link_libraries(app PRIVATE liteui::liteui)
#
#     #include <liteui/liteui.hpp>
#
# The platform libraries (Win32/D2D, or Wayland/Cairo/EGL/...) belong to the
# library, not to its consumers: they are collected in the internal
# liteui_platform target and linked PRIVATE. The public headers never include
# platform SDK headers.
#
# The implementation is split by subsystem: svg/, core/ (layout, pointer
# router, drop), widgets/, text/, dialogs/, image/, clipboard/, canvas/,
# window/ (LiteUIImpl: shared logic plus win32/ and wayland/ backends) and
# platform/ (shared platform headers). Platform-specific sources are listed
# under if(WIN32) / else() below.
#
# This variant VENDORS the generated xdg-shell / xdg-decoration protocol
# bindings under platform/wayland-protocols/ (checked into git). A
# consumer building on Linux therefore only needs the runtime libraries
# below (wayland-client, cairo, egl, etc.) — NOT wayland-scanner or the
# wayland-protocols package. The trade-off: the vendored files are
# frozen at whatever wayland-protocols version generated them, and a
# maintainer has to re-run the `regen-protocols` target and commit the
# result to pick up upstream protocol changes.
#
# Expected layout:
#   platform/wayland-protocols/xdg-shell-protocol.c
#   platform/wayland-protocols/xdg-shell-client-protocol.h
#   platform/wayland-protocols/xdg-decoration-protocol.c
#   platform/wayland-protocols/xdg-decoration-client-protocol.h
#   platform/wayland-protocols/tablet-protocol.c            (pen input)
#   platform/wayland-protocols/tablet-client-protocol.h     (tablet-unstable-v2)
#   platform/wayland-protocols/viewporter-protocol.c        (HiDPI: wp_viewporter)
#   platform/wayland-protocols/viewporter-client-protocol.h
#   platform/wayland-protocols/fractional-scale-protocol.c  (HiDPI: wp-fractional-scale-v1;
#   platform/wayland-protocols/fractional-scale-client-protocol.h   needs wayland-protocols >= 1.31
#                                                                   to regenerate)
#
# On a FRESH CHECKOUT those files don't exist yet. This file registers the
# `regen-protocols` target BEFORE checking for the vendored files, and
# downgrades the missing-files case to a WARNING whenever wayland-scanner
# and wayland-protocols are available, so a plain `cmake -B build` still
# configures and you can run:
#
#   cmake --build build --target regen-protocols
#   git add platform/wayland-protocols && git commit
#
# ...then re-run cmake's configure step. If wayland-scanner/
# wayland-protocols aren't installed AND the vendored files are missing,
# configure fails with a FATAL_ERROR.
# ------------------------------------------------------------------------

# Everything that compiles the implementation needs: the platform libraries,
# the vendored Wayland bindings, C++23 and UTF-8 source encoding. Internal.
# liteui links it PRIVATE; so does liteui_internal, which the unit tests use to
# include the library's private headers (see tests/CMakeLists.txt).
add_library(liteui_platform INTERFACE)
target_compile_features(liteui_platform INTERFACE cxx_std_23)

# String literals such as "\u23AF" (glyph icons) must be UTF-8 on MSVC, which
# otherwise encodes narrow literals in the system code page.
if(MSVC)
    target_compile_options(liteui_platform INTERFACE /utf-8)
endif()

# Library-wide switches. In the single-header days a program #defined these
# before including the header; now the library is built once, so they are
# CMake options (they apply to everything that consumes the library).
option(LITEUI_NO_DPI_AWARENESS
       "Windows: don't make the process DPI aware (the app manages it itself)" OFF)
option(LITEUI_NO_PNG_SCALE16
       "Linux: don't use libpng's 16->8 bit scaling (png_set_scale_16)" OFF)
if(LITEUI_NO_DPI_AWARENESS)
    target_compile_definitions(liteui_platform INTERFACE LITEUI_NO_DPI_AWARENESS)
endif()
if(LITEUI_NO_PNG_SCALE16)
    target_compile_definitions(liteui_platform INTERFACE LITEUI_NO_PNG_SCALE16)
endif()

# Linux Canvas nodes always render with the OpenGL ES 3.0 backend (GPU;
# needs an EGL driver with OpenGL ES 3.0 and libGLESv2/GLES3 headers).
# There is no Cairo canvas fallback. Cairo/Pango are still linked below
# because text shaping and glyph rasterisation use them.

set(LITEUI_PROTO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/platform/wayland-protocols")

if(WIN32)
    target_link_libraries(liteui_platform INTERFACE
        user32
        gdi32
        d3d11
        dxgi
        d2d1
        dwrite
        windowscodecs
        ole32
        shell32     # DragAcceptFiles / DragQueryFileW (file-drop fallback)
    )
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND        REQUIRED IMPORTED_TARGET wayland-client)
    pkg_check_modules(WAYLAND_CURSOR REQUIRED IMPORTED_TARGET wayland-cursor)
    pkg_check_modules(WAYLAND_EGL    REQUIRED IMPORTED_TARGET wayland-egl)
    pkg_check_modules(CAIRO          REQUIRED IMPORTED_TARGET cairo)
    pkg_check_modules(PANGOCAIRO     REQUIRED IMPORTED_TARGET pangocairo)
    pkg_check_modules(EGL            REQUIRED IMPORTED_TARGET egl)
    pkg_check_modules(GLES           REQUIRED IMPORTED_TARGET glesv2)
    pkg_check_modules(XKBCOMMON      REQUIRED IMPORTED_TARGET xkbcommon)
    pkg_check_modules(PNG            REQUIRED IMPORTED_TARGET libpng)
    pkg_check_modules(JPEG           REQUIRED IMPORTED_TARGET libjpeg)

    # ------------------------------------------------------------------
    # Register `regen-protocols` FIRST, before the existence check below,
    # so a fresh checkout can configure far enough to run it. The output
    # directory is created by the target itself, so configuring never
    # writes into the source tree.
    # ------------------------------------------------------------------
    find_program(WAYLAND_SCANNER_EXECUTABLE NAMES wayland-scanner)
    pkg_get_variable(_liteui_wp_dir wayland-protocols pkgdatadir)

    if(WAYLAND_SCANNER_EXECUTABLE AND _liteui_wp_dir)
        set(_xdg_shell_xml      "${_liteui_wp_dir}/stable/xdg-shell/xdg-shell.xml")
        set(_xdg_decoration_xml "${_liteui_wp_dir}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml")
        set(_tablet_xml         "${_liteui_wp_dir}/unstable/tablet/tablet-unstable-v2.xml")
        set(_viewporter_xml     "${_liteui_wp_dir}/stable/viewporter/viewporter.xml")
        set(_fractional_xml     "${_liteui_wp_dir}/staging/fractional-scale/fractional-scale-v1.xml")
        add_custom_target(regen-protocols
            COMMAND ${CMAKE_COMMAND} -E make_directory ${LITEUI_PROTO_DIR}
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} private-code  ${_xdg_shell_xml}      ${LITEUI_PROTO_DIR}/xdg-shell-protocol.c
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} client-header ${_xdg_shell_xml}      ${LITEUI_PROTO_DIR}/xdg-shell-client-protocol.h
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} private-code  ${_xdg_decoration_xml} ${LITEUI_PROTO_DIR}/xdg-decoration-protocol.c
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} client-header ${_xdg_decoration_xml} ${LITEUI_PROTO_DIR}/xdg-decoration-client-protocol.h
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} private-code  ${_tablet_xml}         ${LITEUI_PROTO_DIR}/tablet-protocol.c
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} client-header ${_tablet_xml}         ${LITEUI_PROTO_DIR}/tablet-client-protocol.h
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} private-code  ${_viewporter_xml}     ${LITEUI_PROTO_DIR}/viewporter-protocol.c
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} client-header ${_viewporter_xml}     ${LITEUI_PROTO_DIR}/viewporter-client-protocol.h
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} private-code  ${_fractional_xml}     ${LITEUI_PROTO_DIR}/fractional-scale-protocol.c
            COMMAND ${WAYLAND_SCANNER_EXECUTABLE} client-header ${_fractional_xml}     ${LITEUI_PROTO_DIR}/fractional-scale-client-protocol.h
            COMMENT "liteui: regenerating platform/wayland-protocols/ — remember to commit the result"
            VERBATIM
        )
    endif()

    # All ten generated files must exist: the five .c files are compiled
    # into liteui_wayland_protocols, and the five headers are what
    # the library sources include. Checking only one would let a partial checkout
    # slip through and fail later with a confusing compile/link error.
    set(LITEUI_PROTO_FILES
        xdg-shell-protocol.c
        xdg-shell-client-protocol.h
        xdg-decoration-protocol.c
        xdg-decoration-client-protocol.h
        tablet-protocol.c
        tablet-client-protocol.h
        viewporter-protocol.c
        viewporter-client-protocol.h
        fractional-scale-protocol.c
        fractional-scale-client-protocol.h
    )
    set(LITEUI_PROTO_MISSING "")
    foreach(_f IN LISTS LITEUI_PROTO_FILES)
        if(NOT EXISTS "${LITEUI_PROTO_DIR}/${_f}")
            list(APPEND LITEUI_PROTO_MISSING "${_f}")
        endif()
    endforeach()

    # Only fires when any vendored file is missing (first build, or a
    # fresh checkout before regen-protocols has been run and committed).
    if(LITEUI_PROTO_MISSING)
        list(JOIN LITEUI_PROTO_MISSING ", " _missing_str)
        if(TARGET regen-protocols)
            message(WARNING
                "liteui: vendored Wayland protocol files missing under "
                "${LITEUI_PROTO_DIR}: ${_missing_str}. Run:\n"
                "    cmake --build <builddir> --target regen-protocols\n"
                "    git add platform/wayland-protocols && git commit\n"
                "then re-run cmake's configure step. Continuing configure "
                "for now so that target is available to run; the "
                "liteui_wayland_protocols library below will be skipped "
                "until the files exist.")
        else()
            message(FATAL_ERROR
                "liteui: vendored Wayland protocol files missing under "
                "${LITEUI_PROTO_DIR}: ${_missing_str}, and wayland-scanner + wayland-protocols "
                "aren't available to generate them. Install both "
                "(e.g. `sudo apt install libwayland-bin wayland-protocols`) "
                "and re-run cmake, or obtain the vendored files another way.")
        endif()
    endif()

    # Only build (and link) the protocol bindings once all ten files exist.
    if(NOT LITEUI_PROTO_MISSING)
        add_library(liteui_wayland_protocols STATIC
            ${LITEUI_PROTO_DIR}/xdg-shell-protocol.c
            ${LITEUI_PROTO_DIR}/xdg-decoration-protocol.c
            ${LITEUI_PROTO_DIR}/tablet-protocol.c
            ${LITEUI_PROTO_DIR}/viewporter-protocol.c
            ${LITEUI_PROTO_DIR}/fractional-scale-protocol.c
        )
        target_include_directories(liteui_wayland_protocols PUBLIC $<BUILD_INTERFACE:${LITEUI_PROTO_DIR}>)
        target_compile_options(liteui_wayland_protocols PRIVATE -w)

        target_link_libraries(liteui_platform INTERFACE liteui_wayland_protocols)
    endif()

    # The pkg-config imported targets are not part of any export set: the
    # installed package (cmake/liteuiConfig.cmake.in) recreates them for the
    # consumer, so the installed form of this link line just names them.
    set(LITEUI_PKG_TARGETS
        PkgConfig::WAYLAND
        PkgConfig::WAYLAND_CURSOR
        PkgConfig::WAYLAND_EGL
        PkgConfig::CAIRO
        PkgConfig::PANGOCAIRO
        PkgConfig::EGL
        PkgConfig::GLES
        PkgConfig::XKBCOMMON
        PkgConfig::PNG
        PkgConfig::JPEG)
    target_link_libraries(liteui_platform INTERFACE
        "$<BUILD_INTERFACE:${LITEUI_PKG_TARGETS}>"
        "$<INSTALL_INTERFACE:${LITEUI_PKG_TARGETS}>")
endif()

# ------------------------------------------------------------------------
# The library itself.
# ------------------------------------------------------------------------
add_library(liteui STATIC
    # window: the public LiteUI class and the platform-independent LiteUIImpl
    src/window/window.cpp
    src/window/window_core.cpp
    # widgets -> View
    src/widgets/to_view.cpp
    src/widgets/text_input.cpp
    src/widgets/image.cpp
    src/widgets/svg_widget.cpp
    # platform-independent modules
    src/core/layout.cpp
    src/core/pointer_router.cpp
    src/core/drop.cpp
    src/core/wheel.cpp
    src/svg/xml.cpp
    src/svg/svg.cpp
    # leaf subsystems (the platform-independent halves)
    src/dialogs/file_dialog.cpp
    src/image/codec_common.cpp
    src/clipboard/clipboard_common.cpp
    src/canvas/canvas_context.cpp
)
add_library(liteui::liteui ALIAS liteui)

if(WIN32)
    target_sources(liteui PRIVATE
        src/platform/win32_common.cpp
        src/platform/win32_drop_target.cpp
        src/dialogs/filepicker_win32.cpp
        src/text/text_dwrite.cpp
        src/image/codec_wic.cpp
        src/clipboard/clipboard_win32.cpp
        src/canvas/d2d/canvas_d2d.cpp
        src/window/win32/window_win32.cpp
        src/window/win32/win32_gpu.cpp
        src/window/win32/win32_pointer.cpp
        src/window/win32/win32_paint.cpp
    )
else()
    target_sources(liteui PRIVATE
        src/platform/wayland/keymap.cpp
        src/dialogs/filepicker_linux.cpp
        src/text/text_pango.cpp
        src/image/codec_png_jpeg.cpp
        src/clipboard/clipboard_tools_linux.cpp
        src/clipboard/clipboard_wayland.cpp
        src/canvas/gl/gl_text.cpp
        src/canvas/gl/gl_renderer.cpp
        src/canvas/gl/gl_canvas_context.cpp
        src/window/wayland/window_wayland.cpp
        src/window/wayland/wayland_input.cpp
        src/window/wayland/wayland_egl.cpp
    )
endif()

target_include_directories(liteui PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_include_directories(liteui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(liteui PUBLIC cxx_std_23)
if(MSVC)
    target_compile_options(liteui PUBLIC /utf-8)
endif()
target_link_libraries(liteui PRIVATE liteui_platform)

# clang-tidy while compiling the library (uses the repo's .clang-tidy). Applied
# to the liteui target only, so Catch2, the examples and the vendored Wayland
# bindings are not analysed. Findings are warnings (see WarningsAsErrors there).
option(LITEUI_CLANG_TIDY "Run clang-tidy on the liteui library sources while building" OFF)
if(LITEUI_CLANG_TIDY)
    find_program(LITEUI_CLANG_TIDY_EXE NAMES clang-tidy REQUIRED)
    set(LITEUI_CLANG_TIDY_COMMAND ${LITEUI_CLANG_TIDY_EXE})
    if(MSVC)
        # With cl.exe, CMake hands clang-tidy the cl command line and it is read
        # in clang-cl mode. Needs clang-tidy 22 or newer: the MSVC STL in Visual
        # Studio 2026 (14.52+) refuses to compile under an older Clang.
        # (a) --driver-mode=cl makes clang-tidy drop the command line's own
        #     /EHsc, and every try/throw then fails; pass it again.
        # (b) Newer cl.exe is given /std:c++23, which clang-cl does not know.
        #     clang-tidy ignores it and parses as an old C++ standard, so
        #     std::span, std::expected and friends vanish. /std:c++latest is
        #     known to clang-cl and, as an extra argument, comes last and wins.
        # (c) Options cl.exe has and clang-cl lacks must not be errors.
        list(APPEND LITEUI_CLANG_TIDY_COMMAND
             --extra-arg=-Wno-unknown-warning-option
             --extra-arg=/EHsc
             --extra-arg=/std:c++latest)
    endif()
    set_target_properties(liteui PROPERTIES CXX_CLANG_TIDY "${LITEUI_CLANG_TIDY_COMMAND}")
endif()

# ------------------------------------------------------------------------
# Install rules and the CMake package, so that
#
#     find_package(liteui REQUIRED)
#     target_link_libraries(app PRIVATE liteui::liteui)
#
# works against an installed copy (cmake --install <build> --prefix <dir>).
# On by default for a top-level build, off when liteui is pulled in with
# add_subdirectory / FetchContent (there liteui::liteui already exists).
#
# liteui::liteui_platform and (Linux) liteui::liteui_wayland_protocols are
# installed too because the static library needs them at link time; they are
# implementation details, don't link them directly.
# ------------------------------------------------------------------------
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(_liteui_install_default ON)
else()
    set(_liteui_install_default OFF)
endif()
option(LITEUI_INSTALL "Generate install rules and the liteui CMake package" ${_liteui_install_default})

if(LITEUI_INSTALL)
    include(CMakePackageConfigHelpers)

    set(_liteui_install_targets liteui liteui_platform)
    if(TARGET liteui_wayland_protocols)
        list(APPEND _liteui_install_targets liteui_wayland_protocols)
    endif()
    install(TARGETS ${_liteui_install_targets}
        EXPORT liteuiTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(DIRECTORY include/liteui DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

    set(LITEUI_INSTALL_CMAKEDIR ${CMAKE_INSTALL_LIBDIR}/cmake/liteui)
    install(EXPORT liteuiTargets
        NAMESPACE liteui::
        DESTINATION ${LITEUI_INSTALL_CMAKEDIR})

    configure_package_config_file(
        cmake/liteuiConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/liteuiConfig.cmake
        INSTALL_DESTINATION ${LITEUI_INSTALL_CMAKEDIR})
    # Before 1.0 a minor version bump may break the API.
    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/liteuiConfigVersion.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMinorVersion)
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/liteuiConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/liteuiConfigVersion.cmake
        DESTINATION ${LITEUI_INSTALL_CMAKEDIR})
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})
endif()

# ------------------------------------------------------------------------
# Everything below is TOP-LEVEL ONLY: projects that pull liteui in via
# add_subdirectory/FetchContent never download Catch2, build tests or build
# examples.
# ------------------------------------------------------------------------
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    option(LITEUI_BUILD_TESTS    "Build the liteui unit tests (Catch2)" ON)
    option(LITEUI_SANITIZE       "Build the tests with AddressSanitizer (UBSan on GCC/Clang)" OFF)
    option(LITEUI_BUILD_EXAMPLES "Build the liteui example programs" ON)

    # Tests are configured BEFORE examples so that Catch2, enable_testing()
    # and liteui_add_test() exist when an example registers its own tests.
    # Examples are optional about this: one without a tests/ folder simply
    # registers none.
    if(LITEUI_BUILD_TESTS)
        include(CTest)   # also generates DartConfiguration.tcl for IDE/`ctest -T` runs
        include(FetchContent)

        # Catch2 is looked up HERE, in the root, so every subdirectory added
        # below (tests/ and the examples) sees the same Catch2::Catch2WithMain.
        # An imported target from find_package is only visible in the directory
        # that found it and its children, so finding it in tests/ would hide it
        # from examples/.
        #
        # 1) Prefer an installed Catch2 v3 (apt install catch2, vcpkg, conan, ...).
        find_package(Catch2 3 QUIET)

        # 2) Otherwise download a pinned release.
        if(NOT Catch2_FOUND)
            message(STATUS "liteui tests: Catch2 not installed, fetching v3.8.1")
        
            FetchContent_Declare(
                Catch2
                GIT_REPOSITORY https://github.com/catchorg/Catch2.git
                GIT_TAG        v3.8.1
            )
        
            FetchContent_MakeAvailable(Catch2)
        
            # Ensure Catch2 and its headers agree on C++23 features.
            set_target_properties(Catch2 Catch2WithMain PROPERTIES
                CXX_STANDARD 23
                CXX_STANDARD_REQUIRED ON
                CXX_EXTENSIONS OFF
            )
        
            list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
        endif()
        include(Catch)

        # liteui_add_test() and the sanitizer helpers, shared by tests/ and
        # every example (see cmake/LiteuiTests.cmake).
        list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
        include(LiteuiTests)
        liteui_prepare_sanitizers()

        # What a test needs to include the library's PRIVATE headers (src/):
        # the include paths plus the platform headers they pull in. Link it
        # next to liteui::liteui (see liteui_add_test's LITEUI_INTERNAL).
        add_library(liteui_internal INTERFACE)
        target_link_libraries(liteui_internal INTERFACE liteui_platform)
        target_include_directories(liteui_internal INTERFACE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/src)

        add_subdirectory(tests)
    endif()

    if(LITEUI_BUILD_EXAMPLES)
        add_subdirectory(examples)
    endif()
endif()