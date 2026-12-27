# OpenAM-CZ1: Hardware-Level & Zero-ROM 1986 CZ-1 16-Oscillator Phase Distortion Synthesizer
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment target")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS Universal architectures")
    endif()
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8)
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" OPENAM_CZ1_VERSION LIMIT_COUNT 1)
string(STRIP "${OPENAM_CZ1_VERSION}" OPENAM_CZ1_VERSION)

project(OpenAM-CZ1 VERSION ${OPENAM_CZ1_VERSION} LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(
        $<$<COMPILE_LANGUAGE:CXX>:/clang:-fdelayed-template-parsing>
        $<$<COMPILE_LANGUAGE:CXX>:/clang:-Wno-delayed-template-parsing-in-cxx20>)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OpenAMSuite)
include(CTest)

option(OPENAM_CZ1_BUILD_PLUGIN "Build JUCE VST3 / AU / LV2 / CLAP / Standalone plugin" ON)
option(OPENAM_CZ1_BUILD_TESTS "Build CTest unit, hardware, SysEx, and UI test suites" ON)
option(OPENAM_CZ1_BUILD_SHOT "Build headless OpenAMCZ1Shot screenshot tool" ON)
set(OPENAM_CZ1_JUCE_DIR "" CACHE PATH "Optional local JUCE 8.0.9 source directory")

function(openam_cz1_apply_flags TARGET_NAME)
    if(MSVC)
        target_compile_options(${TARGET_NAME} PRIVATE $<$<NOT:$<CONFIG:Debug>>:/O2> /fp:precise /W3 /wd4244 /wd4267)
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(${TARGET_NAME} PRIVATE $<$<NOT:$<CONFIG:Debug>>:/clang:-O3>)
        endif()
    else()
        # Use -iquote so root VERSION never shadows libc++ <version> on case-insensitive APFS.
        target_compile_options(${TARGET_NAME} PRIVATE
            -iquote "${CMAKE_CURRENT_SOURCE_DIR}"
            -ffp-contract=off
            -Wall -Wextra)
    endif()
endfunction()

# Pure C++20 Hardware & Phase Distortion DSP core (zero JUCE dependency)
add_library(cz1_core STATIC
    src/hw/CpuUpd7810.cpp
    src/hw/Upd933.cpp
    src/hw/Hd44780Lcd.cpp
    src/hw/Cz1Chorus.cpp
    src/hw/Cz1Rom.cpp
    src/hw/Cz1Board.cpp
    src/sysex/Cz1Patch.cpp
    src/dsp/Cz1StandaloneEngine.cpp
)
set_target_properties(cz1_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(cz1_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(NOT MSVC)
    target_compile_options(cz1_core PUBLIC -iquote "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
openam_cz1_apply_flags(cz1_core)

if(OPENAM_CZ1_BUILD_TESTS)
    foreach(t IN ITEMS test_upd7810 test_upd933 test_cz1_hw)
        add_executable(${t} "tests/${t}.cpp")
        target_link_libraries(${t} PRIVATE cz1_core)
        target_compile_definitions(${t} PRIVATE CZ1_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets")
        openam_cz1_apply_flags(${t})
        add_test(NAME ${t} COMMAND ${t})
    endforeach()
endif()

if(OPENAM_CZ1_BUILD_PLUGIN OR OPENAM_CZ1_BUILD_SHOT)
    if(OPENAM_CZ1_JUCE_DIR AND EXISTS "${OPENAM_CZ1_JUCE_DIR}/CMakeLists.txt")
        message(STATUS "[OpenAM-CZ1] Using local JUCE at: ${OPENAM_CZ1_JUCE_DIR}")
        add_subdirectory("${OPENAM_CZ1_JUCE_DIR}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(
            JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(JUCE)
    endif()

    set(CZ1_ASSET_FILES
        fonts/Archivo-BoldItalic.ttf
        fonts/Archivo-SemiBoldItalic.ttf
        fonts/ArchivoCondensed-Bold.ttf
        fonts/ArchivoCondensed-BoldItalic.ttf
        fonts/ArchivoSemiCondensed-Bold.ttf
        fonts/JetBrainsMono-Medium.ttf
        fonts/Jost-Bold.ttf
        fonts/Jost-SemiBold.ttf
        fonts/Jost-Medium.ttf
        presets/Alan_M_CZ1_Bank_A.syx
    )

    juce_add_binary_data(OpenAMCZ1Assets
        HEADER_NAME "BinaryData.h"
        NAMESPACE cz1_assets
        SOURCES ${CZ1_ASSET_FILES}
    )
    set_target_properties(OpenAMCZ1Assets PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(NOT MSVC)
        target_compile_options(OpenAMCZ1Assets PRIVATE -iquote "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()

    set(CZ1_PLUGIN_SOURCES
        src/plugin/Cz1Params.h
        src/plugin/PluginProcessor.h
        src/plugin/PluginProcessor.cpp
        src/plugin/PluginEditor.h
        src/plugin/PluginEditor.cpp
        src/ui/Cz1Theme.h
        src/ui/Cz1FasciaPanel.h
        src/ui/Cz1FasciaPanel.cpp
        src/ui/Cz1PdScope.h
        src/ui/Cz1PdScope.cpp
        src/ui/Cz1EnvelopeEditor.h
        src/ui/Cz1EnvelopeEditor.cpp
        src/ui/Cz1StudioDeck.h
        src/ui/Cz1StudioDeck.cpp
        src/ui/Cz1Keybed.h
        src/ui/Cz1Keybed.cpp
    )

    set(CZ1_FORMATS "" CACHE STRING "Plugin formats (default: VST3 Standalone; AU on macOS; LV2 on Linux)")
    if(CZ1_FORMATS)
        set(_formats ${CZ1_FORMATS})
    else()
        set(_formats VST3 Standalone)
        if(APPLE)
            list(APPEND _formats AU)
        elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            list(APPEND _formats LV2)
        endif()
    endif()

    if(OPENAM_CZ1_BUILD_PLUGIN)
        juce_add_plugin(OpenAM_CZ1
            PRODUCT_NAME "OpenAM-CZ1"
            COMPANY_NAME "Alan Marcero"
            COMPANY_WEBSITE "https://github.com/alanmarcero/OpenAM-CZ1"
            BUNDLE_ID "com.alanmarcero.openam-cz1"
            PLUGIN_MANUFACTURER_CODE Amrc
            PLUGIN_CODE Ocz1
            LV2URI "https://github.com/alanmarcero/OpenAM-CZ1"
            IS_SYNTH TRUE
            NEEDS_MIDI_INPUT TRUE
            NEEDS_MIDI_OUTPUT TRUE
            IS_MIDI_EFFECT FALSE
            EDITOR_WANTS_KEYBOARD_FOCUS TRUE
            COPY_PLUGIN_AFTER_BUILD FALSE
            MICROPHONE_PERMISSION_ENABLED FALSE
            AU_MAIN_TYPE kAudioUnitType_MusicDevice
            VST3_CATEGORIES Instrument Synth
            FORMATS ${_formats}
            ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
        )
        target_sources(OpenAM_CZ1 PRIVATE ${CZ1_PLUGIN_SOURCES})
        target_include_directories(OpenAM_CZ1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_definitions(OpenAM_CZ1 PUBLIC
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0
            JUCE_REPORT_APP_USAGE=0
        )
        openam_cz1_apply_flags(OpenAM_CZ1)
        target_link_libraries(OpenAM_CZ1
            PRIVATE
                cz1_core
                OpenAMCZ1Assets
                juce::juce_audio_utils
                juce::juce_audio_processors
                juce::juce_gui_extra
                $<$<PLATFORM_ID:Linux>:atomic>
            PUBLIC
                juce::juce_recommended_config_flags
        )
        openam_configure_audio_drivers(OpenAM_CZ1)
        openam_attach_low_latency_standalone(OpenAM_CZ1 "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
        openam_add_clap_target(OpenAM_CZ1 "com.alanmarcero.openam-cz1" instrument synthesizer polyphonic stereo)
        openam_sign_macos_bundles(OpenAM_CZ1)
    endif()

    set(CZ1_APP_DEFS
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_REPORT_APP_USAGE=0
        JUCE_STANDALONE_APPLICATION=1
        JucePlugin_Build_Standalone=0
        JucePlugin_Name="OpenAM-CZ1"
        JucePlugin_VersionString="${OPENAM_CZ1_VERSION}"
        JucePlugin_IsSynth=1
        JucePlugin_WantsMidiInput=1
        JucePlugin_ProducesMidiOutput=1
        JucePlugin_IsMidiEffect=0
        JucePlugin_EditorRequiresKeyboardFocus=1
    )

    if(OPENAM_CZ1_BUILD_SHOT)
        juce_add_console_app(OpenAMCZ1Shot PRODUCT_NAME "OpenAMCZ1Shot")
        target_sources(OpenAMCZ1Shot PRIVATE tools/render_screenshot.cpp ${CZ1_PLUGIN_SOURCES})
        target_include_directories(OpenAMCZ1Shot PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_definitions(OpenAMCZ1Shot PRIVATE ${CZ1_APP_DEFS})
        openam_cz1_apply_flags(OpenAMCZ1Shot)
        target_link_libraries(OpenAMCZ1Shot PRIVATE
            cz1_core
            OpenAMCZ1Assets
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
            juce::juce_recommended_config_flags
        )
        if(MSVC)
            target_link_options(OpenAMCZ1Shot PRIVATE /STACK:16777216)
        endif()
    endif()

    if(OPENAM_CZ1_BUILD_TESTS AND OPENAM_CZ1_BUILD_PLUGIN)
        juce_add_console_app(test_cz1_sysex_and_ui PRODUCT_NAME "test_cz1_sysex_and_ui")
        target_sources(test_cz1_sysex_and_ui PRIVATE tests/test_cz1_sysex_and_ui.cpp ${CZ1_PLUGIN_SOURCES})
        target_include_directories(test_cz1_sysex_and_ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_definitions(test_cz1_sysex_and_ui PRIVATE
            ${CZ1_APP_DEFS}
            CZ1_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets"
        )
        openam_cz1_apply_flags(test_cz1_sysex_and_ui)
        target_link_libraries(test_cz1_sysex_and_ui PRIVATE
            cz1_core
            OpenAMCZ1Assets
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
            juce::juce_recommended_config_flags
        )
        if(MSVC)
            target_link_options(test_cz1_sysex_and_ui PRIVATE /STACK:16777216)
        endif()
        add_test(NAME test_cz1_sysex_and_ui COMMAND test_cz1_sysex_and_ui)
    endif()
endif()
