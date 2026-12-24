if(NOT COMMAND juce_add_plugin)
    return()
endif()

# PLUGIN_CODE and BUNDLE_ID identify the plugin in saved projects: don't change them once it's in use.
juce_add_plugin(__TARGET__
    PRODUCT_NAME "__NAME__"
    VERSION 0.1.0
    COMPANY_NAME "David Martin"
    BUNDLE_ID "com.davidjmartin.__SLUG__"
    PLUGIN_MANUFACTURER_CODE Dmrt
    PLUGIN_CODE __CODE__
    FORMATS AU VST3
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    VST3_CATEGORIES Instrument
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
)

target_sources(__TARGET__ PRIVATE Plugin.cpp)

target_compile_definitions(__TARGET__ PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(__TARGET__
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
