cmake_minimum_required(VERSION 3.21)

if (POLICY CMP0175)
    set(CMAKE_POLICY_DEFAULT_CMP0175 OLD)
endif()

set(TRANSSAMPLER_VERSION "1.1.0" CACHE STRING "Transsampler version")

project(audio_transsampler VERSION ${TRANSSAMPLER_VERSION})

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

FetchContent_Declare(
    juce
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 7.0.12
)

FetchContent_MakeAvailable(juce)

juce_add_plugin(Transsampler
    COMPANY_NAME "AudioTranssampler"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE Atrn
    PLUGIN_CODE Tsm1
    FORMATS VST3 Standalone
    PRODUCT_NAME "Transsampler"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Assets/AppIcon.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Assets/AppIconSmall.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Transsampler needs audio input access to process live audio."
)

set(ASIO_SDK_PATH "" CACHE PATH "Path to the Steinberg ASIO SDK (root folder)")

target_sources(Transsampler PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
)

target_sources(Transsampler_Standalone PRIVATE
    Source/StandaloneEntryPoint.cpp
)

target_compile_definitions(Transsampler_Standalone PRIVATE
    JUCE_USE_CUSTOM_PLUGIN_STANDALONE_ENTRYPOINT=1
)

if (CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_sources(Transsampler PRIVATE
        Source/MacMediaSessionWatcher.mm
    )
endif()

target_include_directories(Transsampler PRIVATE
    Source
)

if (WIN32 AND ASIO_SDK_PATH)
    target_include_directories(Transsampler PRIVATE
        "${ASIO_SDK_PATH}"
        "${ASIO_SDK_PATH}/common"
        "${ASIO_SDK_PATH}/host"
    )
endif()

target_compile_definitions(Transsampler PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(Transsampler PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_extra
)

if (WIN32)
    if (ASIO_SDK_PATH)
        target_compile_definitions(Transsampler PRIVATE JUCE_ASIO=1)
    endif()

    target_link_libraries(Transsampler PRIVATE windowsapp)
endif()

if (CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    add_custom_command(TARGET Transsampler_Standalone POST_BUILD
        COMMAND /usr/bin/codesign --force --deep --sign - "$<TARGET_BUNDLE_DIR:Transsampler_Standalone>"
        COMMENT "Applying ad-hoc signature to standalone app"
        VERBATIM
    )

    add_custom_command(TARGET Transsampler_VST3 POST_BUILD
        COMMAND /usr/bin/codesign --force --deep --sign - "$<TARGET_BUNDLE_DIR:Transsampler_VST3>"
        COMMENT "Applying ad-hoc signature to VST3 bundle"
        VERBATIM
    )
endif()

juce_generate_juce_header(Transsampler)
