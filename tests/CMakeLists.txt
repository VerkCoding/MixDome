# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# The core's tests: doctest (MIT, external/doctest), no DAW, no SDK, no Python.

add_executable(mixdome_tests
    test_main.cpp
    record_ring.h
    test_support.h
    made_session.h
    watched_host.h
    test_fft.cpp
    test_link.cpp
    test_sound.cpp
    test_measurer.cpp
    test_stage.cpp
    test_estimator.cpp
    test_hearing.cpp
    test_parents.cpp
    test_shares.cpp
    test_watch.cpp
    test_scene.cpp
    test_math.cpp
)
target_include_directories(mixdome_tests PRIVATE "${PROJECT_SOURCE_DIR}/external/doctest")
target_link_libraries(mixdome_tests PRIVATE mixdome_core)
mixdome_own_flags(mixdome_tests)

add_test(NAME mixdome_tests COMMAND mixdome_tests)

# link_stress: writers and a reader hammering a link, in one process or two. A long run takes it
# for 10 minutes with every slot; here a few seconds, as a test that it still works.
add_executable(link_stress link_stress.cpp)
target_link_libraries(link_stress PRIVATE mixdome_core)
mixdome_own_flags(link_stress)
add_test(NAME link_stress_short COMMAND link_stress 3 64)

# sound_stress: writers keeping their sound and a reader taking it, in one process or two
add_executable(sound_stress sound_stress.cpp)
target_link_libraries(sound_stress PRIVATE mixdome_core)
mixdome_own_flags(sound_stress)
add_test(NAME sound_stress_short COMMAND sound_stress 3 4)

# watch_stress: a session's instances writing in real time on one thread as a host's would, and the
# work by the sound beside them on its own
add_executable(watch_stress watch_stress.cpp)
target_link_libraries(watch_stress PRIVATE mixdome_core)
mixdome_own_flags(watch_stress)
add_test(NAME watch_stress_short COMMAND watch_stress 14 8)

# labels_stress: two writers of one slot's settings and a reader, in one process or more
add_executable(labels_stress labels_stress.cpp)
target_link_libraries(labels_stress PRIVATE mixdome_core)
mixdome_own_flags(labels_stress)
add_test(NAME labels_stress_short COMMAND labels_stress 3)

# The Stage's page: its axes (ui/web/stage_map.js) without a browser, where Node.js is installed
find_program(MIXDOME_NODE node)
if(MIXDOME_NODE)
    add_test(NAME stage_map COMMAND "${MIXDOME_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/stage_map_test.mjs")
endif()
