# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
#
# measure_bench: what the measurer costs, as a share of one core (DESIGN.md section 10).

add_executable(measure_bench measure_bench.cpp)
target_link_libraries(measure_bench PRIVATE mixdome_core)
mixdome_own_flags(measure_bench)

# estimator_bench: what the Estimated layer's solve costs.
add_executable(estimator_bench estimator_bench.cpp)
target_link_libraries(estimator_bench PRIVATE mixdome_core)
mixdome_own_flags(estimator_bench)

# analyzer_bench: what the Stage's whole analysis costs, the estimate in it.
add_executable(analyzer_bench analyzer_bench.cpp)
target_link_libraries(analyzer_bench PRIVATE mixdome_core)
mixdome_own_flags(analyzer_bench)

# tree_bench: what finding every part's bus, fader and pan by the sound costs.
add_executable(tree_bench tree_bench.cpp)
target_link_libraries(tree_bench PRIVATE mixdome_core)
mixdome_own_flags(tree_bench)
