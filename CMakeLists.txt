cmake_minimum_required(VERSION 3.24)

set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")

project(AutoSaturate VERSION 1.1.2)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # 8 Dec 2026: self-contained Windows build, no VC++ redist needed

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
option(AUTOSAT_COPY_PLUGIN_AFTER_BUILD "Copy built plugins into local plug-in folders" OFF)
option(AUTOSAT_BUILD_TEST "Build the offline test app" OFF)
option(AUTOSAT_BENCH_ONLY "Only build the DSP bench (fast iteration on the models and the solver)" OFF)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.13
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(AUTOSAT_DSP_SOURCES Source/Analysis.cpp)

if(AUTOSAT_BENCH_ONLY)
    juce_add_console_app(AutoSaturateBench PRODUCT_NAME "AutoSaturateBench")
    target_sources(AutoSaturateBench PRIVATE Test/BenchMain.cpp ${AUTOSAT_DSP_SOURCES})
    target_compile_definitions(AutoSaturateBench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1)
    target_compile_features(AutoSaturateBench PRIVATE cxx_std_17)
    target_link_libraries(AutoSaturateBench PRIVATE juce::juce_audio_formats juce::juce_dsp juce::juce_data_structures juce::juce_recommended_config_flags)
    return()
endif()

# Audio effect (aufx ASat Hz99 / VST3 Fx). Stereo or mono in/out.
juce_add_plugin(AutoSaturate
    COMPANY_NAME "99Hertz"
    BUNDLE_ID "com.99hertz.autosaturate"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD ${AUTOSAT_COPY_PLUGIN_AFTER_BUILD}
    PLUGIN_MANUFACTURER_CODE Hz99
    PLUGIN_CODE ASat
    FORMATS VST3 AU Standalone
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx Distortion
    PRODUCT_NAME "AutoSaturate"
)

juce_add_binary_data(AutoSaturateData SOURCES
    Resources/Fonts/BarlowCondensed-Bold.ttf
    Resources/Fonts/BarlowCondensed-SemiBold.ttf
    Resources/Fonts/BarlowCondensed-Medium.ttf
    Resources/Fonts/ShareTechMono-Regular.ttf)
set_target_properties(AutoSaturateData PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(AUTOSAT_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    ${AUTOSAT_DSP_SOURCES}
    Source/Licence/Licence.cpp
    Source/Licence/tweetnacl.c)

target_sources(AutoSaturate PRIVATE ${AUTOSAT_SOURCES})

target_compile_definitions(AutoSaturate PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_compile_features(AutoSaturate PUBLIC cxx_std_17)

target_link_libraries(AutoSaturate
    PRIVATE AutoSaturateData juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Offline test: harmonics per tone, level match, NaN / denormals, aliasing, latency, AUTO choices + the default-AMOUNT
# ceilings, state, free / upgrade gate, no allocations in processBlock, CPU, UI snapshots, A/B renders. Not shipped.
if(AUTOSAT_BUILD_TEST)
    juce_add_console_app(AutoSaturateTest PRODUCT_NAME "AutoSaturateTest")
    target_sources(AutoSaturateTest PRIVATE Test/Main.cpp ${AUTOSAT_SOURCES})
    target_compile_definitions(AutoSaturateTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
        AUTOSAT_TEST=1 JucePlugin_VersionString="1.1.0" JucePlugin_Name="AutoSaturate" JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_features(AutoSaturateTest PRIVATE cxx_std_17)
    target_link_libraries(AutoSaturateTest PRIVATE AutoSaturateData juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography juce::juce_recommended_config_flags)
endif()
