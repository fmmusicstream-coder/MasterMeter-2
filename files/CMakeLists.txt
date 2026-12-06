cmake_minimum_required(VERSION 3.22)
project(MasterMeter VERSION 1.0.0)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

if(APPLE)
    set(MM_FORMATS VST3 AU Standalone)
else()
    set(MM_FORMATS VST3 Standalone)
endif()

juce_add_plugin(MasterMeter
    COMPANY_NAME "TuNombre"
    PLUGIN_MANUFACTURER_CODE Tunm
    PLUGIN_CODE Mmtr
    FORMATS ${MM_FORMATS}
    PRODUCT_NAME "MasterMeter"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD TRUE)

target_sources(MasterMeter PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(MasterMeter PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(MasterMeter
    PRIVATE juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags
           juce::juce_recommended_lto_flags
           juce::juce_recommended_warning_flags)
