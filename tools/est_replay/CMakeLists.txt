# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# est_replay: files of raw samples through the core's measuring and the Estimated layer's
# solve, as Nodes on the parts and the Stage on the mix would see them; its output for
# comparison with the Python reference (not part of this repository).

add_executable(est_replay main.cpp)
target_link_libraries(est_replay PRIVATE mixdome_core)
mixdome_own_flags(est_replay)

# fopen is the portable call here; MSVC would rather have its own fopen_s
if(MSVC)
    target_compile_definitions(est_replay PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
