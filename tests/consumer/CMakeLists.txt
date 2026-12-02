# A minimal program that uses liteui the way an application does. CI builds it
# against an installed copy of the library (the default) and against the
# source tree:
#
#   find_package:     cmake -S tests/consumer -B b -DCMAKE_PREFIX_PATH=<install prefix>
#   add_subdirectory: cmake -S tests/consumer -B b -DLITEUI_SOURCE_DIR=<liteui checkout>
#
# It opens no window; it round-trips an image through the PNG codec and
# touches the window class, so linking it pulls in the whole library and
# every platform dependency it needs.
cmake_minimum_required(VERSION 3.21)
project(liteui_consumer CXX)

if(LITEUI_SOURCE_DIR)
    set(LITEUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(LITEUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory(${LITEUI_SOURCE_DIR} liteui)
else()
    find_package(liteui REQUIRED)
endif()

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE liteui::liteui)
