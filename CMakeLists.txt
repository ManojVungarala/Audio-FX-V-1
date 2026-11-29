cmake_minimum_required(VERSION 3.22)

# Must be set before project() to take effect.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(Bridge VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(BRIDGE_BUILD_TESTS "Build the offline DSP test runner" ON)

# ---------------------------------------------------------------------------
# Dependencies: JUCE 8 and clap-juce-extensions.
# Use local checkouts if given (-DJUCE_DIR=... -DCLAP_JUCE_DIR=...),
# otherwise fetch pinned versions.
# ---------------------------------------------------------------------------
include(FetchContent)
set(JUCE_DIR "" CACHE PATH "Path to a local JUCE checkout")
set(CLAP_JUCE_DIR "" CACHE PATH "Path to a local clap-juce-extensions checkout")

if (JUCE_DIR)
    add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
else()
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.10
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)
endif()

if (CLAP_JUCE_DIR)
    add_subdirectory(${CLAP_JUCE_DIR} ${CMAKE_BINARY_DIR}/clap-juce-extensions EXCLUDE_FROM_ALL)
else()
    FetchContent_Declare(clap-juce-extensions
        GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
        GIT_TAG main
        GIT_SHALLOW ON
        GIT_SUBMODULES_RECURSE ON)
    FetchContent_MakeAvailable(clap-juce-extensions)
endif()

# ---------------------------------------------------------------------------
# Plugin
# ---------------------------------------------------------------------------
set(BRIDGE_FORMATS VST3)
if (APPLE)
    list(APPEND BRIDGE_FORMATS AU)
endif()

juce_add_plugin(Bridge
    COMPANY_NAME "Bridge Audio"
    BUNDLE_ID "com.bridgeaudio.bridge"
    PLUGIN_MANUFACTURER_CODE Brau
    PLUGIN_CODE Brg1
    PRODUCT_NAME "Bridge"
    FORMATS ${BRIDGE_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx
    AU_MAIN_TYPE kAudioUnitType_Effect)

clap_juce_extensions_plugin(TARGET Bridge
    CLAP_ID "com.bridgeaudio.bridge"
    CLAP_FEATURES audio-effect multi-effects filter distortion delay reverb granular stereo)

set(BRIDGE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Parameters.cpp)

target_sources(Bridge PRIVATE ${BRIDGE_SOURCES})
target_include_directories(Bridge PRIVATE Source)

target_compile_definitions(Bridge PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Bridge
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Offline test runner: renders noise and sweeps through every module,
# randomises parameters, checks for NaN/Inf/runaway levels and reports CPU.
# ---------------------------------------------------------------------------
if (BRIDGE_BUILD_TESTS)
    if(NOT BRIDGE_TEST_SRC)
        set(BRIDGE_TEST_SRC tests/OfflineTests.cpp)
    endif()
    juce_add_console_app(BridgeTests PRODUCT_NAME "BridgeTests")
    target_sources(BridgeTests PRIVATE ${BRIDGE_TEST_SRC} ${BRIDGE_SOURCES})
    target_include_directories(BridgeTests PRIVATE Source)
    target_compile_definitions(BridgeTests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        BRIDGE_TESTS=1 JucePlugin_Name="Bridge")
    target_link_libraries(BridgeTests PRIVATE
        juce::juce_audio_utils juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()
