cmake_minimum_required(VERSION 3.22)

project(SPECTRA_VERBERIQ VERSION 0.3.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

# Option names keep the SH_ prefix shared by the SPECTRA plugins, so the same
# build commands work in every repository.
option(SH_BUILD_TESTS "Build the unit tests" ON)
option(SH_BUILD_PLUGIN "Build the JUCE plugin (needs JUCE)" ON)
option(SH_COPY_PLUGIN "Copy the built plugin into the user plug-in folders" OFF)
option(SH_BUILD_AAX "Build AAX too (Mac; unsigned, loads in Pro Tools Developer)" ON)

# DSP core: plain C++, no JUCE, unit tested on its own (header only).
add_library(vrq_dsp INTERFACE)
target_include_directories(vrq_dsp INTERFACE source)
target_compile_features(vrq_dsp INTERFACE cxx_std_20)

set(VRQ_WARNINGS -Wall -Wextra -Wpedantic -Wshadow)
if(MSVC)
    set(VRQ_WARNINGS /W4)
endif()

include(FetchContent)

if(SH_BUILD_PLUGIN)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.18-security
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)

    if(APPLE AND SH_BUILD_AAX)
        # JUCE carries the AAX SDK. Unsigned AAX loads only in Pro Tools
        # Developer until the PACE signing tools are set up.
        set(SH_FORMATS AU VST3 AAX Standalone)
    elseif(APPLE)
        set(SH_FORMATS AU VST3 Standalone)
    else()
        set(SH_FORMATS VST3 Standalone)
    endif()

    juce_add_plugin(SpectraVerberiq
        COMPANY_NAME "SPECTRA"
        BUNDLE_ID "com.spectra.verberiq"
        PLUGIN_MANUFACTURER_CODE Sptr
        PLUGIN_CODE Vrq1
        PRODUCT_NAME "SPECTRA VERBERIQ"
        PLUGIN_NAME "SPECTRA VERBERIQ"
        DESCRIPTION "Performance-Driven Reverb"
        FORMATS ${SH_FORMATS}
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        AU_MAIN_TYPE kAudioUnitType_Effect
        VST3_CATEGORIES Fx Reverb Analyzer
        AAX_CATEGORY AAX_ePlugInCategory_Reverb
        # The Avid folder needs an admin password: the build leaves the AAX
        # in the artefacts folder; copy it with the README's sudo line.
        AAX_COPY_DIR "${CMAKE_BINARY_DIR}/aax-copy"
        COPY_PLUGIN_AFTER_BUILD ${SH_COPY_PLUGIN})

    target_sources(SpectraVerberiq PRIVATE
        source/PluginProcessor.cpp
        source/PluginEditor.cpp
        source/Parameters.cpp
        source/ui/Theme.cpp
        source/ui/Controls.cpp
        source/ui/DetectorScope.cpp)

    # Embedded fonts (SIL Open Font License, see resources/fonts).
    juce_add_binary_data(vrq_assets SOURCES
        resources/fonts/Michroma-Regular.ttf
        resources/fonts/BarlowSemiCondensed-SemiBold.ttf
        resources/fonts/BarlowSemiCondensed-Bold.ttf
        resources/fonts/IBMPlexMono-Regular.ttf
        resources/fonts/IBMPlexMono-Medium.ttf)
    set_target_properties(vrq_assets PROPERTIES POSITION_INDEPENDENT_CODE ON)

    target_compile_definitions(SpectraVerberiq PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(SpectraVerberiq
        PRIVATE
            vrq_dsp
            vrq_assets
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

if(SH_BUILD_TESTS)
    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.15.2
        GIT_SHALLOW ON)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()
    add_executable(vrq_dsp_tests tests/DetectorTests.cpp tests/ReverbTests.cpp tests/RoomPoolTests.cpp tests/VoiceTests.cpp)
    target_link_libraries(vrq_dsp_tests PRIVATE vrq_dsp GTest::gtest_main)
    target_compile_options(vrq_dsp_tests PRIVATE ${VRQ_WARNINGS})
    include(GoogleTest)
    # PRE_TEST: list the tests when ctest runs, not at link time (Xcode signs
    # test programs after linking, and macOS kills unsigned arm64 binaries).
    gtest_discover_tests(vrq_dsp_tests DISCOVERY_MODE PRE_TEST)

    if(SH_BUILD_PLUGIN)
        add_executable(vrq_plugin_tests tests/ProcessorTests.cpp)
        target_link_libraries(vrq_plugin_tests PRIVATE SpectraVerberiq vrq_dsp juce::juce_audio_utils juce::juce_dsp GTest::gtest_main)
        target_include_directories(vrq_plugin_tests PRIVATE source)
        gtest_discover_tests(vrq_plugin_tests DISCOVERY_TIMEOUT 60 DISCOVERY_MODE PRE_TEST)

        # Offline detector trace (not run by ctest).
        add_executable(vrq_trace tests/Trace.cpp)
        target_link_libraries(vrq_trace PRIVATE vrq_dsp)
        target_compile_options(vrq_trace PRIVATE ${VRQ_WARNINGS})

        # Offline render: the plugin's chain on a WAV (not run by ctest).
        add_executable(vrq_render tests/Render.cpp)
        target_link_libraries(vrq_render PRIVATE vrq_dsp)
        target_compile_options(vrq_render PRIVATE ${VRQ_WARNINGS})
    endif()
endif()
