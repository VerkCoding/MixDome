# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# stage_window_test: the Stage's window outside any host, with made-up scenes.

add_executable(stage_window_test main.cpp)
target_link_libraries(stage_window_test PRIVATE mixdome_ui mixdome_core user32)
mixdome_own_flags(stage_window_test)
