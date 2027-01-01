include(FetchContent)

# Pinned by release tarball and hash, like GoogleTest; SYSTEM keeps its headers out of our -Werror warnings.
FetchContent_Declare(benchmark
	URL https://github.com/google/benchmark/archive/refs/tags/v1.10.0.tar.gz
	URL_HASH SHA256=acc5c7c0fbed855c4aaa2d7c3c36fb82b0c15c28f4e151e3f679c2fc0aa404af
	SYSTEM)
set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(benchmark)

add_executable(slotmap_benchmarks
	main.cpp
	iteration_bench.cpp
	allocation_bench.cpp)
target_link_libraries(slotmap_benchmarks PRIVATE slotmap::slotmap benchmark::benchmark)
slotmap_configure_target(slotmap_benchmarks)

# One iteration of the smallest benchmarks, so that the tests catch benchmarks that no longer run, or that visit the
# wrong elements (they report an error).
add_test(NAME benchmarks COMMAND slotmap_benchmarks --benchmark_filter=slots:1024$ --benchmark_min_time=1x)
set_tests_properties(benchmarks PROPERTIES FAIL_REGULAR_EXPRESSION "ERROR OCCURRED")
