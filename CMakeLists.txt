cmake_minimum_required(VERSION 3.22)

project(VoxTune VERSION 1.4.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- JUCE -----------------------------------------------------------------------
# Looks for a local JUCE checkout first (./JUCE or ../JUCE), otherwise fetches it.
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
elseif (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE/CMakeLists.txt")
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../JUCE" "${CMAKE_CURRENT_BINARY_DIR}/JUCE")
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        9.0.7
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# --- plugin target ----------------------------------------------------------------
juce_add_plugin(VoxTune
    VERSION 1.4.0
    COMPANY_NAME "VoxTune Audio"
    BUNDLE_ID com.voxtune.VoxTune
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE Vxtn
    PLUGIN_CODE VxT1
    PRODUCT_NAME "VoxTune"
    DESCRIPTION "Vocal pitch correction (scale / MIDI / learn from minus) and studio vocal chain"
    FORMATS AU VST3
    VST3_CATEGORIES Fx "Pitch Shift"
    AU_MAIN_TYPE kAudioUnitType_Effect)

target_sources(VoxTune PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/dsp/PitchEngine.cpp
    Source/dsp/VocalChain.cpp
    Source/dsp/AudioToMelody.cpp
    Source/dsp/TimingNudge.cpp)

target_include_directories(VoxTune PRIVATE Source)

target_compile_definitions(VoxTune PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(VoxTune PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_gui_basics
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# --- standalone DSP test (no JUCE needed) -------------------------------------------
add_executable(VoxTuneEngineTest
    Tests/engine_test.cpp
    Source/dsp/PitchEngine.cpp
    Source/dsp/VocalChain.cpp
    Source/dsp/AudioToMelody.cpp
    Source/dsp/TimingNudge.cpp)
set_target_properties(VoxTuneEngineTest PROPERTIES CXX_STANDARD 17)
if (MSVC)
    target_compile_definitions(VoxTuneEngineTest PRIVATE _USE_MATH_DEFINES)
endif()
