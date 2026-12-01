# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# link_record: every frame and hop of every slot of a session's link, copied into a file
# while the host plays, to study what a position means in each host.

add_executable(link_record main.cpp)
target_link_libraries(link_record PRIVATE mixdome_core)
mixdome_own_flags(link_record)

# fopen is the portable call here; MSVC would rather have its own fopen_s
if(MSVC)
    target_compile_definitions(link_record PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
