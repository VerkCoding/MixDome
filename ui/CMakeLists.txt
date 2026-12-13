# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# The Stage's window: ui/web, the page, bundled into the binary; ui/host, the window
# that shows it (Windows, choc's WebView). No VST3 type here: the plug-in and the test program
# both link it.

set(mixdome_page_files
    index.html
    stage.js
    stage_map.js
    strings.js
    vendor/three/three.module.min.js
    vendor/three/LICENSE
)
set(mixdome_page_inputs "")
foreach(f IN LISTS mixdome_page_files)
    list(APPEND mixdome_page_inputs "${CMAKE_CURRENT_SOURCE_DIR}/web/${f}")
endforeach()
set(mixdome_page_bundle "${CMAKE_CURRENT_BINARY_DIR}/generated/page_bundle.cpp")
string(REPLACE ";" "|" mixdome_page_list "${mixdome_page_files}") # a list cannot pass through a command line whole
add_custom_command(
    OUTPUT "${mixdome_page_bundle}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND "${CMAKE_COMMAND}" "-DBASE=${CMAKE_CURRENT_SOURCE_DIR}/web" "-DFILES=${mixdome_page_list}" "-DOUT=${mixdome_page_bundle}"
            -P "${PROJECT_SOURCE_DIR}/cmake/embed_page.cmake"
    DEPENDS ${mixdome_page_inputs} "${PROJECT_SOURCE_DIR}/cmake/embed_page.cmake"
    COMMENT "Bundling the Stage's page"
    VERBATIM
)

add_library(mixdome_ui STATIC
    host/stage_window.h
    host/stage_window.cpp
    host/page_bundle.h
    "${mixdome_page_bundle}"
)
target_link_libraries(mixdome_ui PUBLIC mixdome_core PRIVATE ole32 shell32 user32 gdi32)
# choc is someone else's code: its warnings are not ours (/external:W0 with MSVC)
target_include_directories(mixdome_ui SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/external/choc")
mixdome_own_flags(mixdome_ui)
if(MSVC)
    target_compile_options(mixdome_ui PRIVATE /external:W0 /bigobj)
endif()
