# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# link_dump: a DAW session's link read from outside: what every Node and the Stage wrote.

add_executable(link_dump main.cpp)
target_link_libraries(link_dump PRIVATE mixdome_core)
mixdome_own_flags(link_dump)

# freopen is the portable call here; MSVC would rather have its own freopen_s
if(MSVC)
    target_compile_definitions(link_dump PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
