# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# MixDome's core: plain C++20, no host types, no SDK.

if(NOT WIN32)
    message(FATAL_ERROR "core/link has its operating-system file for Windows only so far (core/link/os_win.cpp)")
endif()

add_library(mixdome_core STATIC
    hearing/hearing.h
    hearing/hearing.cpp
    link/layout.h
    link/link.h
    link/link.cpp
    link/os.h
    link/os_win.cpp
    link/record_check.h
    link/record_check.cpp
    link/slot_io.h
    link/sound.h
    link/sound.cpp
    stage/analyzer.h
    stage/analyzer.cpp
    stage/bus_pairs.h
    stage/bus_pairs.cpp
    stage/chain.h
    stage/chain.cpp
    stage/detector.h
    stage/detector.cpp
    stage/estimator.h
    stage/estimator.cpp
    stage/fast_fft.h
    stage/fast_fft.cpp
    stage/fast_fft_avx2.cpp
    stage/gram.h
    stage/gram.cpp
    stage/gram_avx2.cpp
    stage/line_up.h
    stage/line_up.cpp
    stage/nnls.h
    stage/nnls.cpp
    stage/parents.h
    stage/parents.cpp
    stage/shares.h
    stage/shares.cpp
    stage/sound_math.h
    stage/sound_math.cpp
    stage/sound_math_avx2.cpp
    stage/sound_scene.h
    stage/sound_scene.cpp
    stage/sound_tree.h
    stage/sound_tree.cpp
    stage/sound_watch.h
    stage/sound_watch.cpp
    stage/tap.h
    stage/tap.cpp
    measure/fft.h
    measure/fft.cpp
    measure/measurer.h
    measure/silence.h
    measure/measurer.cpp
    measure/records.h
)
target_include_directories(mixdome_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")   # "core/measure/measurer.h"
mixdome_own_flags(mixdome_core)

# Only the files of the AVX2 ways are built for AVX2; they run where Gram::haveAvx2 () finds it.
if(MSVC)
    set_source_files_properties(stage/gram_avx2.cpp stage/fast_fft_avx2.cpp stage/sound_math_avx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
else()
    set_source_files_properties(stage/gram_avx2.cpp stage/fast_fft_avx2.cpp stage/sound_math_avx2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
endif()
