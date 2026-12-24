juce_add_plugin(BeatRearranger
    PRODUCT_NAME "Beat Rearranger"
    VERSION 0.1.0
    COMPANY_NAME "David Martin"
    BUNDLE_ID "com.davidjmartin.beat-rearranger"
    PLUGIN_MANUFACTURER_CODE Dmrt
    PLUGIN_CODE Mayx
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

target_sources(BeatRearranger PRIVATE
    PluginProcessor.cpp
    PluginEditor.cpp
)

target_compile_definitions(BeatRearranger PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(BeatRearranger
    PRIVATE
        beat_rearranger_engine
        juce::juce_audio_utils
        juce::juce_audio_formats
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
