cmake_minimum_required(VERSION 3.16)
project(ltlf_ek LANGUAGES CXX)

# LTLf synthesis with external information (see main.tex).
# Thin domain wrappers over Spot; custom types for the non-standard
# lambda-split transducers and NFAs that have no native Spot equivalent.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# --- Spot (via pkg-config: libspot) ---
# Spot >= 2.15 is REQUIRED, not preferred: before 2.15,
# mtdfa_winning_strategy(backprop_nodes=true) segfaults on a product MTDFA
# (upstream bug, Spot issue #639, fixed by e4452735e).  src/solve_mtdfa.cpp
# depends on that call, so an older Spot does not fail a test --- it crashes.
#
# SPOT_ROOT points at a Spot install to prefer over the system one; it also
# pins the RUNTIME loader (below), which matters because a stray
# LD_LIBRARY_PATH can otherwise shadow the library this build was compiled
# against and silently pair 2.15 headers with an older .so.
set(SPOT_ROOT "" CACHE PATH "Root of the Spot install to build and run against")
if(SPOT_ROOT)
  set(ENV{PKG_CONFIG_PATH} "${SPOT_ROOT}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SPOT REQUIRED IMPORTED_TARGET libspot>=2.15)

if(SPOT_ROOT)
  # DT_RPATH, not DT_RUNPATH: only DT_RPATH takes precedence over
  # LD_LIBRARY_PATH, so this build cannot be hijacked by another Spot install.
  add_link_options(-Wl,--disable-new-dtags)
  set(CMAKE_BUILD_RPATH "${SPOT_ROOT}/lib")
  set(CMAKE_INSTALL_RPATH "${SPOT_ROOT}/lib")
endif()

# --- core library ---
add_library(ltlf_ek
  src/variables.cpp
  src/consistency.cpp
  src/output_labeled_transducer.cpp
  src/transducer_io.cpp
  src/role.cpp
  src/bounded_trace_check.cpp
  src/ltlf_to_dfa.cpp
  src/mona_dfa.cpp
  src/past_ltlf_to_dfa.cpp
  src/reverse_dfa_to_nfa.cpp
  src/ltlf_to_nfa.cpp
  src/nfa_to_dfa.cpp
  src/solve_dfa.cpp
  src/product.cpp
  src/dfa_product.cpp
  src/nfa_product.cpp
  src/emits_dfa.cpp
  src/turn_order.cpp
  src/solve_mtdfa.cpp
  src/mtdfa_product.cpp
  src/state_set_pool.cpp
  src/mtnfa.cpp
  src/mtnfa_product.cpp
  src/progression.cpp
  src/otf_mtdfa_product.cpp
  src/otf_mtdfa_agg_product.cpp
  src/synthesis.cpp
  src/verify_controller.cpp
  src/produced_trace_equivalence.cpp
  src/cli.cpp
  src/bench.cpp
  src/bench_suite.cpp
  src/ltlfsynt_verbose.cpp
  src/window_source.cpp
  src/detail/acceptance.cpp
  src/detail/dependency_core.cpp
  src/dependent_outputs.cpp
  src/dependent_inputs.cpp
)
target_include_directories(ltlf_ek
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ltlf_ek PUBLIC PkgConfig::SPOT)

# --- ltlf-ek-synth: CLI front end (docs/prd/cli-wrapper.md) ---
add_executable(ltlf-ek-synth src/ltlf_ek_synth.cpp)
target_link_libraries(ltlf-ek-synth PRIVATE ltlf_ek)

# --- ltlf-ek-deps: output-dependency extraction CLI
# (docs/prd/output-dependencies-tool.md "Phase 3 -- the binary") ---
add_executable(ltlf-ek-deps src/ltlf_ek_deps.cpp)
target_link_libraries(ltlf-ek-deps PRIVATE ltlf_ek)

# --- prune-ratio-probe: data source of docs/research/2026-11-22-syntcomp-fin-prune-ratio.md.
# Not built by default; the prune_ratio_probe_builds ctest builds it so API
# drift is caught. ---
add_executable(prune-ratio-probe EXCLUDE_FROM_ALL scripts/prune_ratio_probe.cpp)
target_link_libraries(prune-ratio-probe PRIVATE ltlf_ek)

# --- ltlf-ek-bench: Phase 2 timing runner (docs/prd/benchmark-suite.md
# "Phase 2 (cont.) -- the timing runner") ---
add_executable(ltlf-ek-bench src/ltlf_ek_bench.cpp)
target_link_libraries(ltlf-ek-bench PRIVATE ltlf_ek)
target_compile_definitions(ltlf-ek-bench PRIVATE
  "LTLF_EK_REPO_ROOT=\"${CMAKE_CURRENT_SOURCE_DIR}\""
  "LTLF_EK_BENCH_XLSX_SCRIPT=\"${CMAKE_CURRENT_SOURCE_DIR}/scripts/bench_xlsx_export.py\""
  "LTLF_EK_BUILD_TYPE=\"${CMAKE_BUILD_TYPE}\"")

# --- ltlfsynt (Spot's own CLI synthesizer) ---
# Located for tests/ltlfsynt_oracle_test.cpp's external realizability oracle
# (docs/prd/ltlfsynt-oracle.md).  Optional: a clean box without Spot's CLI
# tools still builds and tests green (that suite GTEST_SKIP()s instead).
# SPOT_ROOT first: the oracle must come from the same Spot as the linked
# library, or it silently compares against a different version's semantics.
find_program(LTLFSYNT_EXECUTABLE ltlfsynt
  HINTS ${SPOT_ROOT}/bin)
# ltlf-ek-bench's T1 race (docs/prd/benchmark-suite.md "The ltlfsynt T1
# race") wants the same resolved path as a compile-time default, so
# --ltlfsynt=PATH can be omitted on this box; the runtime --ltlfsynt flag
# still takes precedence (src/ltlf_ek_bench.cpp ResolveLtlfsyntBinary).
if(LTLFSYNT_EXECUTABLE)
  target_compile_definitions(ltlf-ek-bench PRIVATE
    "LTLFSYNT_BINARY=\"${LTLFSYNT_EXECUTABLE}\"")
endif()

# --- mona (docs/prd/ltlf-to-nfa.md Method 1, PastLtlfToDfa) ---
# Located for tests/mona_dfa_test.cpp's MONA-subprocess round-trip (P1).
# Optional, same policy as LTLFSYNT_EXECUTABLE: a clean box without mona
# still builds and tests green (that suite GTEST_SKIP()s instead).
find_program(MONA_EXECUTABLE mona)

# --- tests ---
option(LTLF_EK_BUILD_TESTS "Build unit tests" ON)
if(LTLF_EK_BUILD_TESTS)
  enable_testing()
  include(FetchContent)
  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
  )
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)

  add_executable(unit_tests
    tests/variables_test.cpp
    tests/consistency_test.cpp
    tests/output_labeled_transducer_test.cpp
    tests/symbolic_transducer_contract_test.cpp
    tests/transducer_io_test.cpp
    tests/undetermined_variable_test.cpp
    tests/dependent_outputs_test.cpp
    tests/dependent_inputs_test.cpp
    tests/output_dependencies_controller_test.cpp
    tests/dependent_inputs_controller_test.cpp
    tests/bounded_trace_check_test.cpp
    tests/ltlf_to_dfa_test.cpp
    tests/mona_dfa_test.cpp
    tests/encode_mirror_ap_names_test.cpp
    tests/reverse_dfa_to_nfa_test.cpp
    tests/nfa_to_dfa_test.cpp
    tests/product_test.cpp
    tests/product_build_equivalence_test.cpp
    tests/dfa_product_test.cpp
    tests/minimized_state_count_test.cpp
    tests/nfa_product_test.cpp
    tests/nfa_bench_test.cpp
    tests/emits_dfa_test.cpp
    tests/turn_order_test.cpp
    tests/mtdfa_product_test.cpp
    tests/mtdfa_bench_test.cpp
    tests/state_set_pool_test.cpp
    tests/mtnfa_test.cpp
    tests/mtnfa_product_test.cpp
    tests/otf_mtdfa_product_test.cpp
    tests/otf_mtdfa_agg_product_test.cpp
    tests/acceptance_test.cpp
    tests/totality_check_test.cpp
    tests/verify_controller_test.cpp
    tests/produced_trace_equivalence_test.cpp
    tests/produced_trace_equivalence_oracles_test.cpp
    tests/cli_test.cpp
    tests/ltlf_ek_synth_test.cpp
    tests/ltlfsynt_oracle_test.cpp
    tests/ltlf_ek_deps_test.cpp
    tests/ltlf_ek_deps_input_test.cpp
    tests/bench_test.cpp
    tests/bench_size_metric_test.cpp
    tests/bench_suite_test.cpp
    tests/window_source_test.cpp
    tests/slippery_world_test.cpp
    tests/slippery_binary_compact_test.cpp
    tests/bench_runner_isolation_test.cpp
    tests/bench_sweep_test.cpp
    tests/ltlfsynt_verbose_test.cpp
    tests/hidden_counter_test.cpp
  )
  target_link_libraries(unit_tests PRIVATE ltlf_ek GTest::gtest_main)
  # tests/ltlf_ek_synth_test.cpp drives the built ltlf-ek-synth binary as a
  # subprocess (docs/prd/cli-wrapper.md "Test oracles"); it needs the binary
  # built first and its path baked in.
  add_dependencies(unit_tests ltlf-ek-synth)
  target_compile_definitions(unit_tests PRIVATE
    "LTLF_EK_SYNTH_BINARY=\"$<TARGET_FILE:ltlf-ek-synth>\"")
  # tests exercising ltlf-ek-deps as a subprocess (docs/prd/
  # output-dependencies-tool.md O1/O3: end-to-end equirealizability and
  # part-file co-management) need the binary built first and its path baked
  # in, same pattern as LTLF_EK_SYNTH_BINARY above.
  add_dependencies(unit_tests ltlf-ek-deps)
  target_compile_definitions(unit_tests PRIVATE
    "LTLF_EK_DEPS_BINARY=\"$<TARGET_FILE:ltlf-ek-deps>\"")
  # tests/ltlfsynt_oracle_test.cpp drives Spot's own ltlfsynt binary as a
  # subprocess (docs/prd/ltlfsynt-oracle.md); LTLFSYNT_BIN (runtime env)
  # overrides this compile-time path, and the suite GTEST_SKIP()s when
  # neither resolves to a runnable binary.
  if(LTLFSYNT_EXECUTABLE)
    target_compile_definitions(unit_tests PRIVATE
      "LTLFSYNT_BINARY=\"${LTLFSYNT_EXECUTABLE}\"")
  endif()
  if(MONA_EXECUTABLE)
    target_compile_definitions(unit_tests PRIVATE MONA_FOUND=1)
  endif()
  # tests/mona_dfa_test.cpp reads the checked-in .mona fixture
  # (docs/prd/ltlf-to-nfa.md Phase 1) from an absolute path baked in at
  # configure time, so it works regardless of ctest's working directory.
  target_compile_definitions(unit_tests PRIVATE
    "LTLF_EK_TEST_FIXTURES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures\"")
  # tests/slippery_world_test.cpp drives the built ltlf-ek-bench binary as a
  # subprocess for the ltlfsynt T1 race oracle (docs/prd/
  # engineered-domain-families.md "Test oracles" T3), same pattern as
  # LTLF_EK_SYNTH_BINARY / LTLF_EK_DEPS_BINARY above; LTLF_EK_REPO_ROOT lets
  # it build a --out path that resolves inside the repo (ltlf-ek-bench
  # refuses --out under /tmp or $TMPDIR, PRD "Interfaces & types").
  add_dependencies(unit_tests ltlf-ek-bench)
  target_compile_definitions(unit_tests PRIVATE
    "LTLF_EK_BENCH_BINARY=\"$<TARGET_FILE:ltlf-ek-bench>\""
    "LTLF_EK_REPO_ROOT=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

  # tests/mona_dfa_test.cpp's fake `mona` execs this helper: it prints through
  # stdio and aborts, which is what pins run_mona's `stdbuf -o0`.
  add_executable(mona_abort_helper tests/helpers/mona_abort_helper.cpp)
  add_dependencies(unit_tests mona_abort_helper)
  target_compile_definitions(unit_tests PRIVATE
    "LTLF_EK_MONA_ABORT_HELPER=\"$<TARGET_FILE:mona_abort_helper>\"")

  include(GoogleTest)
  gtest_discover_tests(unit_tests)
  add_test(NAME sweep_report_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_sweep_report.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME prune_ratio_sweep_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_prune_ratio_sweep.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME prune_ratio_probe_builds
           COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target prune-ratio-probe)
  add_test(NAME sweep_pairs_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_sweep_pairs.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME summary_paper_tables_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_summary_paper_tables.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME prose_authorship_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_prose_authorship.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME merge_sweep_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_merge_sweep.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME bench_xlsx_export_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_bench_xlsx_export.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME hard_instances_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_hard_instances.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME hard_race_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_hard_race.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME fond_encode_py
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_fond_encode.py
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
  add_test(NAME sweep_sbatch_sh
           COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/hpc/test_sweep_sbatch.sh)
  add_test(NAME hard_race_sbatch_sh
           COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/hpc/test_hard_race_sbatch.sh)
  add_test(NAME no_bare_jobs_sh
           COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_no_bare_jobs.sh)
  add_test(NAME run_sweep_sh
           COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_run_sweep.sh)
  add_test(NAME build_image_sh
           COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/hpc/test_build_image.sh)
  add_test(NAME ek_hpc_sh
           COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/hpc/test_ek_hpc.sh)
endif()
