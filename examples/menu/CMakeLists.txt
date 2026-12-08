# menu — pull-down menu bar (File / Edit / Selection / ...) in the top bar,
# over a page of form controls (inputs.hpp).
#
# Built as part of the liteui tree (examples/menu is added from
# examples/CMakeLists.txt, switch LITEUI_EXAMPLE_MENU).
if(NOT TARGET liteui::liteui)
    message(FATAL_ERROR "menu must be built as part of the liteui tree "
                        "(add_subdirectory from liteui's examples/).")
endif()

# Target names are global to the whole project, so the target is prefixed;
# OUTPUT_NAME keeps the executable called plain "menu".
add_executable(liteui_menu main.cpp menubar.hpp inputs.hpp topbar.hpp)
set_target_properties(liteui_menu PROPERTIES OUTPUT_NAME menu)
target_link_libraries(liteui_menu PRIVATE liteui::liteui)
if(MSVC)
    target_compile_options(liteui_menu PRIVATE /utf-8)
endif()
