# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# MixDome: five VST3 plug-ins (MixDome Node, MixDome FX Return, MixDome Bus First, MixDome Bus Last, MixDome Stage)
# in one MixDome.vst3, on a measuring core that knows no host.
#
#   tools\build.cmd [Release|Debug]         everything: core, tests, benchmark, plug-in
#   tools\build.cmd [Release|Debug] core    the core, its tests and tools alone (no VST3 SDK)
#
# The plug-in is built on Steinberg's VST3 SDK 3.8.1 (MIT), the way its project generator lays
# a plug-in out. The SDK is not part of this repository: point MIXDOME_VST3SDK at it (default:
# a folder VST_SDK\vst3sdk beside this repository).

cmake_minimum_required(VERSION 3.25.0)

option(MIXDOME_BUILD_PLUGIN "Build the VST3 plug-in (needs the VST3 SDK)" ON)
option(MIXDOME_BUILD_TESTS "Build the core's tests, benchmark and tools" ON)
# Every read and write checked (out of bounds, after free) at about twice the time. With MSVC,
# build RelWithDebInfo or Release: Debug's /RTC checks do not go with it.
option(MIXDOME_SANITIZE "Build with AddressSanitizer" OFF)

if(MIXDOME_BUILD_PLUGIN)
    set(MIXDOME_VST3SDK "${CMAKE_CURRENT_SOURCE_DIR}/../VST_SDK/vst3sdk" CACHE PATH "Steinberg VST3 SDK 3.8.1")
    if(NOT EXISTS "${MIXDOME_VST3SDK}/pluginterfaces/vst/vsttypes.h")
        message(FATAL_ERROR "VST3 SDK not found at '${MIXDOME_VST3SDK}': set MIXDOME_VST3SDK")
    endif()

    # What the SDK builds: no examples, no VSTGUI; the validator always (it runs after each build).
    option(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES "Enable VST 3 Plug-in Examples" OFF)
    option(SMTG_ENABLE_VST3_HOSTING_EXAMPLES "Enable VST 3 Hosting Examples" OFF)
    option(SMTG_ENABLE_VSTGUI_SUPPORT "Enable VSTGUI Support" OFF)
    option(SMTG_CREATE_PLUGIN_LINK "Create symbolic link for each Plug-in" OFF)   # tools/dev_link.py instead
    option(SMTG_RUN_VST_VALIDATOR "Run VST validator on VST3 Plug-ins" ON)
    option(SMTG_USE_STATIC_CRT "use static CRuntime on Windows (option /MT)" ON)   # no Visual C++ runtime to install
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")           # the same for MixDome's own code

project(MixDome
    VERSION 0.0.3.0
    DESCRIPTION "MixDome: the stage of a mix, read and drawn in 3D"
)

if(MIXDOME_SANITIZE)
    if(MSVC)
        add_compile_options(/fsanitize=address /Zi)
        add_link_options(/INCREMENTAL:NO /DEBUG)
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address)
    endif()
endif()

# MixDome's own code outside the plug-in's adapter: the highest common warning level, and
# floating point as written (the SDK's CMake builds its targets with /fp:fast; the measuring
# must equal its reference and give the same records whatever the block size).
function(mixdome_own_flags target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /fp:precise)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -ffp-contract=off)
    endif()
endfunction()

# The core and what tests it come first: the SDK's settings below must not reach them.
add_subdirectory(core)
add_subdirectory(ui)
if(MIXDOME_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
    add_subdirectory(bench)
    add_subdirectory(tools/measure_dump)
    add_subdirectory(tools/hearing_dump)
    add_subdirectory(tools/est_replay)
    add_subdirectory(tools/parents_replay)
    add_subdirectory(tools/link_dump)
    add_subdirectory(tools/link_record)
    add_subdirectory(tools/stage_window_test)
endif()

if(MIXDOME_BUILD_PLUGIN)
    set(vst3sdk_SOURCE_DIR "${MIXDOME_VST3SDK}")
    set(SMTG_VSTGUI_ROOT "${MIXDOME_VST3SDK}")
    add_subdirectory("${MIXDOME_VST3SDK}" "${PROJECT_BINARY_DIR}/vst3sdk")
    smtg_enable_vst3_sdk()

    set(mixdome_sources
        adapters/vst3/ids.h
        adapters/vst3/version.h
        adapters/vst3/processor.h
        adapters/vst3/processor.cpp
        adapters/vst3/controller.h
        adapters/vst3/controller.cpp
        adapters/vst3/stage_view.h
        adapters/vst3/stage_view.cpp
        adapters/vst3/factory.cpp
    )

    smtg_add_vst3plugin(MixDome
        PACKAGE_NAME "MixDome"
        SOURCES_LIST ${mixdome_sources}
    )

    target_compile_features(MixDome PRIVATE cxx_std_20)
    target_link_libraries(MixDome PRIVATE sdk mixdome_core mixdome_ui)
    smtg_target_configure_version_file(MixDome)

    if(SMTG_WIN)
        target_sources(MixDome PRIVATE resource/win32resource.rc)
    endif()

    # The adapter at the highest common warning level; the SDK keeps its own settings.
    # The SDK's toolset gives this target /W3 too: taken out here, or every file of ours draws
    # "D9025: overriding '/W3' with '/W4'". (The SDK's own "D9025: overriding '/EHs' with '/EHa'"
    # in Release is its choice of exception model over CMake's default, left as it is.)
    if(MSVC)
        get_target_property(mixdome_options MixDome COMPILE_OPTIONS)
        list(REMOVE_ITEM mixdome_options "/W3")
        set_target_properties(MixDome PROPERTIES COMPILE_OPTIONS "${mixdome_options}")
        set_source_files_properties(
            adapters/vst3/processor.cpp adapters/vst3/controller.cpp adapters/vst3/stage_view.cpp adapters/vst3/factory.cpp
            PROPERTIES COMPILE_OPTIONS "/W4"
        )
    endif()

    # the plug-in hosted with no DAW
    if(MIXDOME_BUILD_TESTS)
        add_subdirectory(tools/activation_test)
    endif()
endif()
