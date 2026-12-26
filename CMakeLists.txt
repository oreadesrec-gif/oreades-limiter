cmake_minimum_required(VERSION 3.22)
project(OreadesLimiter VERSION 0.7.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
    add_compile_options(/utf-8)
endif()

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.9
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# Engine: plain C++, no JUCE, so it can be unit-tested on its own.
add_library(limiter_engine STATIC src/Fft.cpp src/Engine.cpp)
target_include_directories(limiter_engine PUBLIC src)
set_target_properties(limiter_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(limiter_engine PRIVATE $<$<CONFIG:Release>:/O2 /Ob3>)
else()
    target_compile_options(limiter_engine PRIVATE $<$<CONFIG:Release>:-O3>)
endif()

juce_add_binary_data(limiter_assets SOURCES
    assets/Figtree-Regular.ttf assets/Figtree-Medium.ttf assets/Figtree-SemiBold.ttf)
set_target_properties(limiter_assets PROPERTIES POSITION_INDEPENDENT_CODE ON)

juce_add_plugin(OreadesLimiter
    COMPANY_NAME "Oreades"
    PRODUCT_NAME "Oreades Limiter"
    PLUGIN_MANUFACTURER_CODE Orea
    PLUGIN_CODE Olm1
    FORMATS VST3
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    VST3_CATEGORIES Fx Mastering Dynamics
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(OreadesLimiter PRIVATE src/PluginProcessor.cpp src/PluginEditor.cpp)

target_compile_definitions(OreadesLimiter PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(OreadesLimiter
    PRIVATE
        limiter_engine
        limiter_assets
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

enable_testing()
add_executable(engine_test tests/engine_test.cpp)
target_link_libraries(engine_test PRIVATE limiter_engine)
add_test(NAME engine_test COMMAND engine_test)

# Not a test: prints distortion and aliasing figures.
add_executable(distortion tests/distortion.cpp)
target_link_libraries(distortion PRIVATE limiter_engine)

# The limiter on a WAV file, without a host: master, delta and figures.
add_executable(oreades-render tools/render.cpp)
target_link_libraries(oreades-render PRIVATE limiter_engine)
add_test(NAME render_test COMMAND oreades-render --self-test)

juce_add_console_app(plugin_test PRODUCT_NAME "plugin_test")
target_sources(plugin_test PRIVATE tests/plugin_test.cpp)
target_link_libraries(plugin_test PRIVATE OreadesLimiter limiter_engine limiter_assets juce::juce_audio_utils)
add_test(NAME plugin_test COMMAND plugin_test)
