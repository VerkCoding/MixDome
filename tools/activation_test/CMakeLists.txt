# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# activation_test: the built plug-in loaded as a host loads it and called in the orders the
# hosts were seen to call it (Fender Studio Pro's doubled loads, a copy of an inactive Node,
# two Stages), with no DAW. Built with the plug-in, since it hosts it with the SDK's classes.

add_executable(activation_test
    main.cpp
    "${MIXDOME_VST3SDK}/public.sdk/source/common/memorystream.cpp"
)
if(WIN32)
    # the SDK's library leaves the module loader of each platform to the program
    target_sources(activation_test PRIVATE "${MIXDOME_VST3SDK}/public.sdk/source/vst/hosting/module_win32.cpp")
endif()
target_link_libraries(activation_test PRIVATE sdk_hosting mixdome_core)
target_include_directories(activation_test PRIVATE "${PROJECT_SOURCE_DIR}")
target_compile_features(activation_test PRIVATE cxx_std_20)
add_dependencies(activation_test MixDome)
if(MSVC)
    # ours at /W4, as the adapter (the SDK's /W3 taken out, or main.cpp draws D9025); the SDK's
    # own files as the SDK builds them
    get_target_property(activation_options activation_test COMPILE_OPTIONS)
    if(activation_options)
        list(REMOVE_ITEM activation_options "/W3")
        set_target_properties(activation_test PROPERTIES COMPILE_OPTIONS "${activation_options}")
    endif()
    set_source_files_properties(main.cpp PROPERTIES COMPILE_OPTIONS "/W4")
    target_link_libraries(activation_test PRIVATE psapi)
endif()

add_test(NAME activation COMMAND activation_test "${PROJECT_BINARY_DIR}/VST3/$<CONFIG>/MixDome.vst3")
