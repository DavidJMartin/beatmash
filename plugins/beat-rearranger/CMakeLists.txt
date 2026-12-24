add_subdirectory(engine)
add_subdirectory(cli)

if(COMMAND juce_add_plugin)
    add_subdirectory(plugin)
endif()

add_subdirectory(tests)
