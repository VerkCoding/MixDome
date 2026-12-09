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
    stage/analyzer.h
    stage/analyzer.cpp
    stage/detector.h
    stage/detector.cpp
    stage/estimator.h
    stage/estimator.cpp
    stage/gram.h
    stage/gram.cpp
    stage/gram_avx2.cpp
    stage/nnls.h
    stage/nnls.cpp
    stage/tap.h
    stage/tap.cpp
    measure/fft.h
    measure/fft.cpp
    measure/measurer.h
    measure/measurer.cpp
    measure/records.h
)
target_include_directories(mixdome_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")   # "core/measure/measurer.h"
mixdome_own_flags(mixdome_core)

# Only Gram's AVX2 way is built for AVX2; it runs where Gram::haveAvx2 () finds it.
if(MSVC)
    set_source_files_properties(stage/gram_avx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
else()
    set_source_files_properties(stage/gram_avx2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
endif()
