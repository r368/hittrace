cmake_minimum_required(VERSION 3.22)

project(HitTrace VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(HT_BUILD_TESTS  "Build the HitTrace engine tests" ON)
option(HT_BUILD_PLUGIN "Build the HitTrace plugin" ON)

# --- JUCE ------------------------------------------------------------------
# Uses libs/JUCE if present, otherwise downloads JUCE 8 the first time you configure.
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libs/JUCE/CMakeLists.txt")
    add_subdirectory(libs/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.10
        GIT_SHALLOW    ON)
    FetchContent_MakeAvailable(JUCE)
endif()

set(HT_ENGINE_SOURCES
    src/engine/Spectrogram.cpp
    src/engine/HitDetector.cpp
    src/engine/Clip.cpp
    src/maps/DrumMap.cpp)

if (HT_BUILD_PLUGIN)
    juce_add_plugin(HitTrace
        COMPANY_NAME                "Red Media"
        BUNDLE_ID                   "com.redmedia.hittrace"
        PLUGIN_MANUFACTURER_CODE    RdMd
        PLUGIN_CODE                 HtTr
        FORMATS                     VST3 Standalone
        PRODUCT_NAME                "HitTrace"
        IS_SYNTH                    FALSE
        NEEDS_MIDI_INPUT            FALSE
        NEEDS_MIDI_OUTPUT           FALSE
        IS_MIDI_EFFECT              FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        VST3_CATEGORIES             Fx Analyzer
        COPY_PLUGIN_AFTER_BUILD     FALSE)

    target_sources(HitTrace PRIVATE
        ${HT_ENGINE_SOURCES}
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/KitView.cpp
        src/ui/SampleBin.cpp
        src/ui/HitTimeline.cpp
        src/ui/DrumPanel.cpp)

    target_compile_definitions(HitTrace PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(HitTrace
        PRIVATE
            juce::juce_audio_utils
            juce::juce_audio_formats
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

if (HT_BUILD_TESTS)
    juce_add_console_app(HitTraceTests PRODUCT_NAME "HitTraceTests")
    target_sources(HitTraceTests PRIVATE tests/TestMain.cpp ${HT_ENGINE_SOURCES})
    target_compile_definitions(HitTraceTests PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    target_link_libraries(HitTraceTests PRIVATE
        juce::juce_core juce::juce_audio_basics juce::juce_audio_formats juce::juce_dsp
        juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()

# Screenshot helper (Linux dev only): renders the editor to PNGs.
if (HT_BUILD_SHOTS)
    juce_add_console_app(HitTraceShots PRODUCT_NAME "HitTraceShots")
    target_sources(HitTraceShots PRIVATE tests/Shots.cpp ${HT_ENGINE_SOURCES}
        src/PluginProcessor.cpp src/PluginEditor.cpp src/ui/KitView.cpp src/ui/SampleBin.cpp src/ui/HitTimeline.cpp src/ui/DrumPanel.cpp)
    target_compile_definitions(HitTraceShots PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(HitTraceShots PRIVATE juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()
