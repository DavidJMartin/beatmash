cmake_minimum_required(VERSION 3.22)
project(beatmash VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(BEATMASH_BUILD_PLUGIN "Build the JUCE plugin (needs third_party/JUCE)" ON)

add_subdirectory(engine)
add_subdirectory(cli)

if(BEATMASH_BUILD_PLUGIN)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/JUCE/CMakeLists.txt")
        add_subdirectory(third_party/JUCE EXCLUDE_FROM_ALL)
        add_subdirectory(plugin)
    else()
        message(WARNING "third_party/JUCE not found: skipping the plugin. See README.md.")
    endif()
endif()

add_subdirectory(tests)
