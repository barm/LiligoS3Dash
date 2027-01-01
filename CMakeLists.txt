# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# Firmware version from git describe (e.g. "66a0631-dirty" in a plain
# checkout, a tag name when built from one), falling back to "dev"
# outside a git tree. PROJECT_VER is what
# esp_app_get_description()->version reports; app_main logs it at boot
# so a dash in the paddock can be matched to a build.
execute_process(
    COMMAND git describe --tags --always --dirty
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_DESCRIBE
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(GIT_DESCRIBE)
    set(PROJECT_VER ${GIT_DESCRIBE})
else()
    set(PROJECT_VER "dev")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(CMAKE_CXX_STANDARD 17)
project(S3Dash)
