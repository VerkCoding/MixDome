# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# measure_dump: the core's measurer over a file of raw samples, its records written out for
# comparison with the Python reference (not part of this repository).

add_executable(measure_dump main.cpp)
target_link_libraries(measure_dump PRIVATE mixdome_core)
mixdome_own_flags(measure_dump)

# fopen is the portable call here; MSVC would rather have its own fopen_s
if(MSVC)
    target_compile_definitions(measure_dump PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
