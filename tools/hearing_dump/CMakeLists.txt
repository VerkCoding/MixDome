# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# hearing_dump: the Hearing model (core/hearing) on spectra from a file, written out for comparison
# with a reference implementation of the same model (not part of this repository).

add_executable(hearing_dump main.cpp)
target_link_libraries(hearing_dump PRIVATE mixdome_core)
mixdome_own_flags(hearing_dump)

if(MSVC)
    target_compile_definitions(hearing_dump PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
