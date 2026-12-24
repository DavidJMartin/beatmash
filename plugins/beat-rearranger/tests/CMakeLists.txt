add_executable(beat_rearranger_tests engine_tests.cpp ../cli/TestLoop.cpp)
target_link_libraries(beat_rearranger_tests PRIVATE beat_rearranger_engine)
add_test(NAME beat_rearranger_engine COMMAND beat_rearranger_tests)

if(NOT TARGET BeatRearranger)
    return()
endif()

# Headless smoke test of the processor (not part of the plugin): compiles the processor
# and editor sources into a console app with a fake host transport.
juce_add_console_app(beat_rearranger_plugin_smoke PRODUCT_NAME "beat_rearranger_plugin_smoke")
target_sources(beat_rearranger_plugin_smoke PRIVATE
    plugin_smoke.cpp
    ../plugin/PluginProcessor.cpp
    ../plugin/PluginEditor.cpp
)
target_compile_definitions(beat_rearranger_plugin_smoke PRIVATE
    JucePlugin_Name="Beat Rearranger"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
)
target_link_libraries(beat_rearranger_plugin_smoke PRIVATE
    beat_rearranger_engine
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_recommended_config_flags
)

set(test_loop ${CMAKE_CURRENT_BINARY_DIR}/test-loop.wav)
add_test(NAME beat_rearranger_make_loop COMMAND beat-rearranger-cli --make-test-loop ${test_loop})
add_test(NAME beat_rearranger_plugin COMMAND beat_rearranger_plugin_smoke ${test_loop}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(beat_rearranger_make_loop PROPERTIES FIXTURES_SETUP beat_rearranger_loop)
set_tests_properties(beat_rearranger_plugin PROPERTIES FIXTURES_REQUIRED beat_rearranger_loop)
