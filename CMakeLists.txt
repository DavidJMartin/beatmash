cmake_minimum_required(VERSION 3.22)
# Each plugin sets its own VERSION; this one is only a fallback, which JUCE insists on.
project(beatmash VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

enable_testing()

# JUCE is shared by every plugin. Without it, only the parts that don't need it are built.
option(WITH_JUCE "Build the plugins themselves (needs third_party/JUCE)" ON)
if(WITH_JUCE)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/JUCE/CMakeLists.txt")
        add_subdirectory(third_party/JUCE EXCLUDE_FROM_ALL)
    else()
        message(WARNING "third_party/JUCE not found: skipping the plugins. See README.md.")
    endif()
endif()

# Every folder in plugins/ with a CMakeLists.txt is built.
file(GLOB plugin_lists CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/plugins/*/CMakeLists.txt")
foreach(plugin_list IN LISTS plugin_lists)
    get_filename_component(plugin_dir "${plugin_list}" DIRECTORY)
    add_subdirectory("${plugin_dir}")
endforeach()
