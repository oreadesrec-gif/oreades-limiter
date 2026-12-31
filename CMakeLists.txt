cmake_minimum_required(VERSION 3.22)
project(OreadesLimiter VERSION 0.23.0 LANGUAGES C CXX)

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
add_library(limiter_engine STATIC src/Fft.cpp src/Masking.cpp src/Pulses.cpp src/Phase.cpp src/Tape.cpp src/Engine.cpp)
target_include_directories(limiter_engine PUBLIC src)
set_target_properties(limiter_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(limiter_engine PRIVATE $<$<CONFIG:Release>:/O2 /Ob3>)
else()
    target_compile_options(limiter_engine PRIVATE $<$<CONFIG:Release>:-O3>)
endif()

juce_add_binary_data(limiter_assets SOURCES
    assets/Figtree-Light.ttf assets/Figtree-Regular.ttf assets/Figtree-Medium.ttf assets/Figtree-SemiBold.ttf)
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

target_sources(OreadesLimiter PRIVATE src/PluginProcessor.cpp src/PluginEditor.cpp src/Look.cpp src/Relief.cpp)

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
foreach(part transparent low-rates high-rates tape rest)
    add_test(NAME engine_${part} COMMAND engine_test ${part})
endforeach()

# Not a test: prints distortion and aliasing figures.
add_executable(distortion tests/distortion.cpp)
target_link_libraries(distortion PRIVATE limiter_engine)

# The limiter on a whole file: shared by the command-line tool and the application. No JUCE.
add_library(limiter_offline STATIC src/offline/Offline.cpp)
find_package(Threads REQUIRED)
target_link_libraries(limiter_offline PUBLIC limiter_engine Threads::Threads)
set_target_properties(limiter_offline PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The limiter on a WAV file, from the command line: master, delta and figures.
add_executable(oreades-render tools/render.cpp)
target_link_libraries(oreades-render PRIVATE limiter_offline)
add_test(NAME render_test COMMAND oreades-render --self-test)

# The limiter on a whole file, in its own window.
juce_add_gui_app(OreadesFileLimiter
    COMPANY_NAME "Oreades"
    PRODUCT_NAME "Oreades File Limiter")
target_sources(OreadesFileLimiter PRIVATE app/Main.cpp app/FileComponent.cpp app/Player.cpp src/Look.cpp)
target_compile_definitions(OreadesFileLimiter PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    OREADES_VERSION="${PROJECT_VERSION}")
target_link_libraries(OreadesFileLimiter
    PRIVATE
        limiter_offline
        limiter_assets
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

juce_add_console_app(app_test PRODUCT_NAME "app_test")
target_sources(app_test PRIVATE tests/app_test.cpp app/FileComponent.cpp app/Player.cpp src/Look.cpp)
target_compile_definitions(app_test PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 OREADES_VERSION="${PROJECT_VERSION}")
target_link_libraries(app_test PRIVATE limiter_offline limiter_assets juce::juce_audio_utils)
add_test(NAME app_test COMMAND app_test)

juce_add_console_app(plugin_test PRODUCT_NAME "plugin_test")
target_sources(plugin_test PRIVATE tests/plugin_test.cpp)
target_link_libraries(plugin_test PRIVATE OreadesLimiter limiter_engine limiter_assets juce::juce_audio_utils)
add_test(NAME plugin_test COMMAND plugin_test)
