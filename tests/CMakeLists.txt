add_executable(beatmash_tests engine_tests.cpp ${CMAKE_SOURCE_DIR}/cli/TestLoop.cpp)
target_link_libraries(beatmash_tests PRIVATE beatmash_engine)
set_target_properties(beatmash_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

if(NOT TARGET Beatmash)
    return()
endif()

# Headless smoke test of the processor (not part of the plugin): compiles the processor
# and editor sources into a console app with a fake host transport.
juce_add_console_app(beatmash_plugin_smoke PRODUCT_NAME "beatmash_plugin_smoke")
target_sources(beatmash_plugin_smoke PRIVATE
    plugin_smoke.cpp
    ${CMAKE_SOURCE_DIR}/plugin/PluginProcessor.cpp
    ${CMAKE_SOURCE_DIR}/plugin/PluginEditor.cpp
)
target_compile_definitions(beatmash_plugin_smoke PRIVATE
    JucePlugin_Name="Beatmash"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
)
target_link_libraries(beatmash_plugin_smoke PRIVATE
    beatmash_engine
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_recommended_config_flags
)
