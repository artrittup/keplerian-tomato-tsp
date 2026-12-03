cmake_minimum_required(VERSION 3.10)

project(KeplerianTomatoTSP LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include_directories(include)

add_library(solution STATIC src/Solution.cpp)
target_include_directories(solution PUBLIC include)

add_executable(keplerian_tsp
    src/main.cpp
    src/Problem.cpp
)
target_link_libraries(keplerian_tsp PRIVATE solution)

add_library(transfer_trace_reader STATIC src/TransferTraceReader.cpp)
target_include_directories(transfer_trace_reader PUBLIC include)

option(KTTSP_ENABLE_TRANSFER_SOLVER "Build the PyKEP v2.6 transfer solver" OFF)
if(KTTSP_ENABLE_TRANSFER_SOLVER)
    if(WIN32 AND NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "KTTSP_ENABLE_TRANSFER_SOLVER on Windows requires the x64 PyKEP toolchain.")
    endif()
    find_package(keplerian_toolbox 2.6 EXACT CONFIG REQUIRED)
    add_library(solution_file STATIC src/SolutionFile.cpp)
    target_link_libraries(solution_file PUBLIC solution)
    add_library(transfer_solver STATIC src/TransferSolver.cpp src/OrbitalDiagnostics.cpp)
    target_include_directories(transfer_solver PUBLIC include)
    target_link_libraries(transfer_solver PRIVATE Keplerian_toolbox::keplerian_toolbox)

    add_library(cpu_transfer_batch STATIC src/CpuTransferBatch.cpp)
    target_link_libraries(cpu_transfer_batch PUBLIC transfer_solver)

    add_library(solution_evaluator STATIC src/SolutionEvaluator.cpp)
    target_link_libraries(solution_evaluator PUBLIC transfer_solver PRIVATE solution)

    add_library(transfer_cache STATIC src/TransferCache.cpp)
    target_link_libraries(transfer_cache PUBLIC transfer_solver)

    add_library(transfer_window_explorer STATIC src/TransferWindowExplorer.cpp)
    target_link_libraries(transfer_window_explorer PUBLIC transfer_cache)

    add_library(fixed_order_scheduler STATIC src/FixedOrderScheduler.cpp)
    target_link_libraries(fixed_order_scheduler PUBLIC transfer_window_explorer PRIVATE solution_evaluator)

    add_library(permutation_screening STATIC src/PermutationScreening.cpp)
    target_link_libraries(permutation_screening PUBLIC transfer_window_explorer)

    add_library(fragment_assembly STATIC src/FragmentAssembly.cpp)
    target_link_libraries(fragment_assembly PUBLIC permutation_screening)

    add_subdirectory(experiments/search)
    target_sources(keplerian_tsp PRIVATE experiments/search/src/BeamSearchCli.cpp experiments/search/src/GraphSearchCli.cpp)
    target_compile_definitions(keplerian_tsp PRIVATE KTTSP_HAS_BEAM_SEARCH)
    target_link_libraries(keplerian_tsp PRIVATE beam_search graph_search)

    function(copy_pykep_runtime target)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:Keplerian_toolbox::keplerian_toolbox>"
                "$<TARGET_FILE_DIR:${target}>"
            VERBATIM
        )
    endfunction()

    add_executable(transfer_window_benchmark EXCLUDE_FROM_ALL benchmarks/phase5j/Benchmark.cpp src/Problem.cpp)
    target_link_libraries(transfer_window_benchmark PRIVATE transfer_window_explorer partial_route)
    add_executable(fixed_order_schedule experiments/order/FixedOrderScheduleCli.cpp src/Problem.cpp)
    target_link_libraries(fixed_order_schedule PRIVATE fixed_order_scheduler)
    add_executable(permutation_screen experiments/order/PermutationScreenCli.cpp src/Problem.cpp)
    target_link_libraries(permutation_screen PRIVATE permutation_screening fixed_order_scheduler)
    add_executable(fragment_assemble experiments/order/FragmentAssemblyCli.cpp src/Problem.cpp)
    target_link_libraries(fragment_assemble PRIVATE fragment_assembly fixed_order_scheduler)
    add_executable(cpu_baseline src/CpuBaselineCli.cpp src/HybridTransferBatch.cpp src/Problem.cpp)
    target_include_directories(cpu_baseline PRIVATE cuda/transfer)
    target_link_libraries(cpu_baseline PRIVATE fragment_assembly fixed_order_scheduler solution_evaluator solution_file)
    add_executable(orbital_batch_benchmark EXCLUDE_FROM_ALL
        benchmarks/phase8c/OrbitalBatchBenchmark.cpp src/Problem.cpp
    )
    target_link_libraries(orbital_batch_benchmark PRIVATE cpu_transfer_batch transfer_trace_reader)
    add_executable(orbital_propagation_reference EXCLUDE_FROM_ALL
        benchmarks/phase8d/PropagationReference.cpp src/Problem.cpp
    )
    target_link_libraries(orbital_propagation_reference PRIVATE
        transfer_trace_reader Keplerian_toolbox::keplerian_toolbox
    )
    add_executable(lambert_reference EXCLUDE_FROM_ALL benchmarks/phase8e/LambertReference.cpp src/Problem.cpp)
    target_link_libraries(lambert_reference PRIVATE transfer_trace_reader Keplerian_toolbox::keplerian_toolbox)
    set_target_properties(lambert_reference PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/lambert")
    if(WIN32)
        add_library(kttsp_cpu_oracle SHARED EXCLUDE_FROM_ALL benchmarks/phase8f/CpuOracle.cpp)
        target_link_libraries(kttsp_cpu_oracle PRIVATE transfer_solver Keplerian_toolbox::keplerian_toolbox)
        set_target_properties(kttsp_cpu_oracle PROPERTIES
            PREFIX ""
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/cuda-oracle"
        )
        copy_pykep_runtime(kttsp_cpu_oracle)
    endif()
    set_target_properties(orbital_batch_benchmark PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/orbital-batch"
    )
    set_target_properties(orbital_propagation_reference PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/orbital-propagation"
    )

    if(WIN32)
        copy_pykep_runtime(keplerian_tsp)
        copy_pykep_runtime(orbital_batch_benchmark)
        copy_pykep_runtime(orbital_propagation_reference)
        copy_pykep_runtime(lambert_reference)
        set_target_properties(fixed_order_schedule PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fixed-order"
        )
        copy_pykep_runtime(fixed_order_schedule)
        set_target_properties(permutation_screen PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/permutation-screen"
        )
        copy_pykep_runtime(permutation_screen)
        set_target_properties(fragment_assemble PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fragment-assembly"
        )
        copy_pykep_runtime(fragment_assemble)
        set_target_properties(cpu_baseline PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/cpu-baseline"
        )
        copy_pykep_runtime(cpu_baseline)
        set_target_properties(transfer_window_benchmark PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/window-benchmark"
        )
        copy_pykep_runtime(transfer_window_benchmark)
    endif()
endif()

include(CTest)
option(KTTSP_ENABLE_OPENGL_VISUALIZATION "Build the optional OpenGL orbit viewer and smoke test" OFF)
option(KTTSP_ENABLE_ORBIT_EXPORTER "Build the CPU PyKEP orbit scene exporter" OFF)
if(KTTSP_ENABLE_ORBIT_EXPORTER AND NOT KTTSP_ENABLE_TRANSFER_SOLVER)
    message(FATAL_ERROR "The orbit exporter requires KTTSP_ENABLE_TRANSFER_SOLVER=ON for pinned PyKEP")
endif()
if(KTTSP_ENABLE_OPENGL_VISUALIZATION OR KTTSP_ENABLE_ORBIT_EXPORTER)
    add_subdirectory(visualization)
endif()

option(KTTSP_ENABLE_CPU_BASELINE_REPLAY "Enable the long ESA easy end-to-end CPU replay test" OFF)
set(KTTSP_CUDA_OPTIMIZER_WORKER "" CACHE FILEPATH "Optional CUDA worker DLL to test hybrid optimizer replay")

if(BUILD_TESTING)
    add_executable(problem_tests
        tests/ProblemTests.cpp
        src/Problem.cpp
    )

    foreach(test_case IN ITEMS valid empty missing_header malformed_header malformed_orbit repeated)
        add_test(
            NAME parser_${test_case}
            COMMAND problem_tests ${test_case} "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
        )
    endforeach()

    add_executable(solution_tests tests/SolutionTests.cpp)
    target_link_libraries(solution_tests PRIVATE solution)

    foreach(test_case IN ITEMS valid permutation lengths timing nonfinite boundaries)
        add_test(NAME solution_${test_case} COMMAND solution_tests ${test_case})
    endforeach()

    add_executable(transfer_trace_reader_tests tests/TransferTraceReaderTests.cpp)
    target_link_libraries(transfer_trace_reader_tests PRIVATE transfer_trace_reader)
    foreach(test_case IN ITEMS bit_patterns block_boundary invalid_header truncated empty_and_io_failure)
        add_test(NAME transfer_trace_${test_case} COMMAND transfer_trace_reader_tests ${test_case})
    endforeach()

    if(KTTSP_ENABLE_TRANSFER_SOLVER)
        add_executable(transfer_batch_tests tests/TransferBatchTests.cpp)
        target_link_libraries(transfer_batch_tests PRIVATE cpu_transfer_batch)
        foreach(test_case IN ITEMS order_and_results budget snapshot)
            add_test(NAME transfer_batch_${test_case} COMMAND transfer_batch_tests ${test_case})
        endforeach()
        add_executable(transfer_solver_tests tests/TransferSolverTests.cpp src/Problem.cpp)
        target_link_libraries(transfer_solver_tests PRIVATE transfer_solver)
        add_executable(solution_evaluator_tests tests/SolutionEvaluatorTests.cpp src/Problem.cpp)
        target_link_libraries(solution_evaluator_tests PRIVATE solution_evaluator)
        add_executable(partial_route_tests tests/PartialRouteTests.cpp src/Problem.cpp)
        target_link_libraries(partial_route_tests PRIVATE partial_route)
        add_executable(beam_search_tests tests/BeamSearchTests.cpp)
        target_link_libraries(beam_search_tests PRIVATE beam_search)
        target_include_directories(beam_search_tests PRIVATE experiments/search/src)
        add_executable(transfer_graph_tests tests/TransferGraphTests.cpp src/Problem.cpp)
        target_link_libraries(transfer_graph_tests PRIVATE transfer_graph partial_route)
        add_executable(graph_search_tests tests/GraphSearchTests.cpp src/Problem.cpp)
        target_link_libraries(graph_search_tests PRIVATE graph_search solution_evaluator)
        add_executable(transfer_window_tests tests/TransferWindowExplorerTests.cpp src/Problem.cpp)
        target_link_libraries(transfer_window_tests PRIVATE transfer_window_explorer)
        add_executable(fixed_order_tests tests/FixedOrderSchedulerTests.cpp src/Problem.cpp)
        target_include_directories(fixed_order_tests PRIVATE src)
        target_link_libraries(fixed_order_tests PRIVATE fixed_order_scheduler solution_evaluator)
        add_executable(permutation_screen_tests tests/PermutationScreeningTests.cpp src/Problem.cpp)
        add_executable(optimizer_batch_tests tests/OptimizerBatchTests.cpp)
        target_link_libraries(optimizer_batch_tests PRIVATE permutation_screening fixed_order_scheduler)
        target_link_libraries(permutation_screen_tests PRIVATE permutation_screening)
        add_executable(fragment_assembly_tests tests/FragmentAssemblyTests.cpp)
        target_link_libraries(fragment_assembly_tests PRIVATE fragment_assembly)
        if(WIN32)
            # Give the app and each test executable its own DLL copy.
            set_target_properties(transfer_batch_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/transfer-batch-tests"
            )
            copy_pykep_runtime(transfer_batch_tests)
            set_target_properties(transfer_solver_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/transfer-tests"
            )
            set_target_properties(solution_evaluator_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/evaluator-tests"
            )
            set_target_properties(partial_route_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/partial-route-tests"
            )
            set_target_properties(beam_search_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/beam-search-tests"
            )
            set_target_properties(transfer_graph_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/transfer-graph-tests"
            )
            set_target_properties(graph_search_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/graph-search-tests"
            )
            set_target_properties(transfer_window_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/transfer-window-tests"
            )
            set_target_properties(fixed_order_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fixed-order-tests"
            )
            set_target_properties(permutation_screen_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/permutation-screen-tests"
            )
            copy_pykep_runtime(permutation_screen_tests)
            set_target_properties(fragment_assembly_tests PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fragment-assembly-tests"
            )
            copy_pykep_runtime(fragment_assembly_tests)
            foreach(test_target IN ITEMS transfer_solver_tests solution_evaluator_tests partial_route_tests beam_search_tests transfer_graph_tests graph_search_tests transfer_window_tests fixed_order_tests)
                copy_pykep_runtime(${test_target})
            endforeach()
        endif()
        add_test(NAME transfer_reference COMMAND transfer_solver_tests reference
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/transfer-reference.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
        )
        add_test(NAME transfer_errors COMMAND transfer_solver_tests errors)
        add_test(NAME transfer_policies COMMAND transfer_solver_tests policies)
        foreach(test_case IN ITEMS structure chronology normal exception budget policies solver_failure singleton)
            add_test(NAME evaluator_${test_case} COMMAND solution_evaluator_tests ${test_case}
                "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
            )
        endforeach()
        foreach(test_case IN ITEMS initial extension duplicate timing exception budget policies transfer_failure sampling completion singleton)
            add_test(NAME partial_route_${test_case} COMMAND partial_route_tests ${test_case}
                "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
            )
        endforeach()
        foreach(test_case IN ITEMS deterministic width budget duplicate failure feasible singleton stratified diagnostics temporal_bins temporal_replay lookahead_budget lookahead_replay lookahead_promotion hybrid_sampling hybrid_budget hybrid_cache hybrid_classification hybrid_replay hybrid_baseline)
            add_test(NAME beam_${test_case} COMMAND beam_search_tests ${test_case})
        endforeach()
        foreach(test_case IN ITEMS reuse timings pairs partial_routes failures policies isolation budget eviction cache_index graph route_constraints)
            add_test(NAME transfer_graph_${test_case} COMMAND transfer_graph_tests ${test_case}
                "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
            )
        endforeach()
        foreach(test_case IN ITEMS backtrack reuse visit_once exceptions replay limits validation)
            add_test(NAME graph_search_${test_case} COMMAND graph_search_tests ${test_case}
                "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
            )
        endforeach()
        foreach(test_case IN ITEMS known narrow none classification policies budget cache replay bounds)
            add_test(NAME transfer_window_${test_case} COMMAND transfer_window_tests ${test_case}
                "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
            )
        endforeach()
        foreach(test_case IN ITEMS chronology exceptions fixed_order failure budget replay order_input)
            add_test(NAME fixed_order_${test_case} COMMAND fixed_order_tests ${test_case})
        endforeach()
        add_test(NAME fixed_order_seed0_reference COMMAND fixed_order_tests seed0_reference
            "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
            "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.order"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/esa-easy-fixed-order-seed0-earliest.sol"
        )
        add_test(NAME fixed_order_cli COMMAND fixed_order_schedule
            "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp" "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.order"
            --max-evaluations 96 --seed 7
        )
        set_tests_properties(fixed_order_cli PROPERTIES PASS_REGULAR_EXPRESSION "Discovery calls: 48")
        foreach(test_case IN ITEMS validity operators evidence chronology score limits reproducibility)
            add_test(NAME permutation_screen_${test_case} COMMAND permutation_screen_tests ${test_case}
                "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp"
            )
        endforeach()
        add_test(NAME permutation_screen_cli COMMAND permutation_screen
            "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp" "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.order" 0 49 8
        )
        set_tests_properties(permutation_screen_cli PROPERTIES PASS_REGULAR_EXPRESSION "Orbital calls: 49")
        foreach(test_case IN ITEMS direction insertion repair failure fallback replay invalid)
            add_test(NAME fragment_assembly_${test_case} COMMAND fragment_assembly_tests ${test_case})
        endforeach()
        add_test(NAME fragment_assembly_cli COMMAND fragment_assemble
            "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp" - 0 49 8 1 0
        )
        set_tests_properties(fragment_assembly_cli PROPERTIES PASS_REGULAR_EXPRESSION "Matrix calls: 49")
        foreach(test_case IN ITEMS smoke fixture)
            add_test(NAME cpu_baseline_${test_case} COMMAND "${CMAKE_COMMAND}"
                "-DPROGRAM=$<TARGET_FILE:cpu_baseline>" "-DMODE=${test_case}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cpu-baseline-tests"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/CpuBaselineRegression.cmake"
            )
        endforeach()
        foreach(test_case IN ITEMS matrix adaptive_matrix cache schedule)
            add_test(NAME optimizer_batch_${test_case} COMMAND optimizer_batch_tests ${test_case})
        endforeach()
        if(WIN32 AND KTTSP_CUDA_OPTIMIZER_WORKER)
            add_test(NAME cuda_optimizer_easy_replay COMMAND "${CMAKE_COMMAND}"
                "-DPROGRAM=$<TARGET_FILE:cpu_baseline>" -DMODE=replay
                "-DWORKER=${KTTSP_CUDA_OPTIMIZER_WORKER}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cuda-optimizer-tests"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/CpuBaselineRegression.cmake"
            )
            set_tests_properties(cuda_optimizer_easy_replay PROPERTIES LABELS "cuda;long" RUN_SERIAL TRUE TIMEOUT 300)
            add_test(NAME cuda_optimizer_adaptive_matrix_replay COMMAND "${CMAKE_COMMAND}"
                "-DPROGRAM=$<TARGET_FILE:cpu_baseline>" -DMODE=replay -DADAPTIVE_MATRIX=ON
                "-DWORKER=${KTTSP_CUDA_OPTIMIZER_WORKER}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cuda-adaptive-matrix-tests"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/CpuBaselineRegression.cmake"
            )
            set_tests_properties(cuda_optimizer_adaptive_matrix_replay PROPERTIES LABELS "cuda;long" RUN_SERIAL TRUE TIMEOUT 600)
        endif()
        if(KTTSP_ENABLE_CPU_BASELINE_REPLAY)
            add_test(NAME cpu_baseline_easy_replay COMMAND "${CMAKE_COMMAND}"
                "-DPROGRAM=$<TARGET_FILE:cpu_baseline>" -DMODE=replay
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cpu-baseline-tests"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/CpuBaselineRegression.cmake"
            )
            set_tests_properties(cpu_baseline_easy_replay PROPERTIES LABELS long RUN_SERIAL TRUE TIMEOUT 300)
        endif()
        add_test(NAME graph_search_cli COMMAND keplerian_tsp --graph-search
            --input "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp" --max-evaluations 5 --seed 11
        )
        set_tests_properties(graph_search_cli PROPERTIES PASS_REGULAR_EXPRESSION "Orbital evaluations: 5 / 5")
        add_test(NAME beam_cli COMMAND keplerian_tsp --beam-search
            --input "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp" --max-evaluations 5 --seed 11
        )
        set_tests_properties(beam_cli PROPERTIES PASS_REGULAR_EXPRESSION "Orbital evaluations: 5 / 5")
        add_test(NAME beam_hybrid_cli COMMAND keplerian_tsp --beam-search
            --input "${CMAKE_CURRENT_SOURCE_DIR}/data/easy.kttsp" --timing hybrid
            --max-evaluations 5 --seed 11 --hybrid-refinement-percent 0 --transfer-stats
        )
        set_tests_properties(beam_hybrid_cli PROPERTIES PASS_REGULAR_EXPRESSION "Broad orbital evaluations: 5")
    endif()
endif()
