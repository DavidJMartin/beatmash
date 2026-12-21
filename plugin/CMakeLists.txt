juce_add_plugin(Beatmash
    PRODUCT_NAME "Beatmash"
    COMPANY_NAME "Beatmash"
    BUNDLE_ID "dev.beatmash.plugin"
    PLUGIN_MANUFACTURER_CODE Bmsh
    PLUGIN_CODE Bmh1
    FORMATS AU VST3
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Sampler
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
)

target_sources(Beatmash PRIVATE
    PluginProcessor.cpp
    PluginEditor.cpp
)

target_compile_definitions(Beatmash PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(Beatmash
    PRIVATE
        beatmash_engine
        juce::juce_audio_utils
        juce::juce_audio_formats
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
