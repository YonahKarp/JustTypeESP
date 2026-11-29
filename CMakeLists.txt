# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

# Keep the 8 MB Waveshare/EastRising configuration separate from existing boards.
if(LEAF_BOARD_PROFILE STREQUAL "er-tft0509")
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig" CACHE FILEPATH "Board-specific sdkconfig" FORCE)
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.defaults.ertft0509")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# "Trim" the build. Include the minimal set of components, main, and anything it depends on.
idf_build_set_property(MINIMAL_BUILD ON)
project(justTypeESP)

# The LVGL component needs the same application configuration as the UI code.
idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
target_include_directories(${lvgl_lib} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/main/justtype")
