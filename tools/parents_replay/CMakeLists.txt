# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# parents_replay: the search for each part's bus, its fader and pan (core/stage/parents) on sounds
# from files, written out for comparison with a reference implementation or a known answer.

add_executable(parents_replay main.cpp)
target_link_libraries(parents_replay PRIVATE mixdome_core)
mixdome_own_flags(parents_replay)

if(MSVC)
    target_compile_definitions(parents_replay PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
