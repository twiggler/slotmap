#include "bench_support.hpp"

#include <benchmark/benchmark.h>

int main(int argc, char** argv) {
	slotmap_bench::registerIterationBenchmarks();
	slotmap_bench::registerAllocationBenchmarks();

	benchmark::Initialize(&argc, argv);
	if (benchmark::ReportUnrecognizedArguments(argc, argv))
		return 1;
	benchmark::RunSpecifiedBenchmarks();
	benchmark::Shutdown();
	return 0;
}
