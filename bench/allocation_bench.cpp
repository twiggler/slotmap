// Allocating and freeing: what keeping a skipfield or bitset up to date costs.

#include "bench_support.hpp"

#include <slotmap/filtered.hpp>
#include <slotmap/slotmap.hpp>

#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using Twig::Container::make_filtered;
using Twig::Container::SlotmapFlags;

namespace slotmap_bench {
namespace {

// Frees a random live element and pushes a new one, which takes the slot just freed, so the pattern stays as it
// is. With a skipfield, freeing merges the runs of free slots on either side, and reusing the slot splits them.
template<unsigned Flags>
void churn(benchmark::State& state, Pattern pattern) {
	using TSlotmap = BenchSlotmap<Particle, Flags>;
	auto slotmap = makeSlotmap<TSlotmap>(liveSlots(pattern, static_cast<std::size_t>(state.range(0))));
	std::vector<typename TSlotmap::Id> ids;
	for (const auto& element : make_filtered(slotmap))
		ids.push_back(slotmap.id(element));

	// Chosen in advance, so that the timed loop does not draw random numbers.
	auto random = fixedRandom();
	std::uniform_int_distribution<std::size_t> anyLive(0, ids.size() - 1);
	std::vector<std::size_t> victims(4096);
	for (auto& victim : victims)
		victim = anyLive(random);

	std::size_t step = 0;
	for (auto _ : state) {
		auto& id = ids[victims[step % victims.size()]];
		slotmap.free(id);
		id = slotmap.push(Particle::make(step));
		step++;
	}
	state.SetItemsProcessed(state.iterations());
}

// Pushes an element into every slot of an empty slotmap, then clears it.
template<unsigned Flags>
void fillAndClear(benchmark::State& state) {
	const auto slots = static_cast<std::size_t>(state.range(0));
	BenchSlotmap<Particle, Flags> slotmap(static_cast<std::uint32_t>(slots));
	for (auto _ : state) {
		for (std::size_t slot = 0; slot < slots; slot++)
			slotmap.push(Particle::make(slot));
		slotmap.clear();
	}
	state.SetItemsProcessed(state.iterations() * state.range(0));
}

template<unsigned Flags>
void registerChurn(std::string_view variant, Pattern pattern, std::size_t slots) {
	benchmark::RegisterBenchmark("churn/" + std::string(name(pattern)) + "/" + std::string(variant), churn<Flags>, pattern)
		->ArgName("slots")
		->Arg(static_cast<std::int64_t>(slots));
}

template<unsigned Flags>
void registerFillAndClear(std::string_view variant, std::size_t slots) {
	benchmark::RegisterBenchmark("fill-clear/" + std::string(variant), fillAndClear<Flags>)
		->ArgName("slots")
		->Arg(static_cast<std::int64_t>(slots))
		->Unit(benchmark::kMicrosecond);
}

} // namespace

void registerAllocationBenchmarks() {
	const std::vector<std::size_t> sizes{ 1u << 10, 1u << 14, 1u << 20 };
	for (auto pattern : { Pattern::RandomHalf, Pattern::ClusteredHalf, Pattern::SparseTenth })
		for (auto slots : sizes) {
			registerChurn<0>("idcheck", pattern, slots);
			registerChurn<SlotmapFlags::SKIPFIELD>("skipfield", pattern, slots);
			registerChurn<SlotmapFlags::BITSET>("bitset", pattern, slots);
		}
	for (auto slots : sizes) {
		registerFillAndClear<0>("idcheck", slots);
		registerFillAndClear<SlotmapFlags::SKIPFIELD>("skipfield", slots);
		registerFillAndClear<SlotmapFlags::BITSET>("bitset", slots);
	}
}

} // namespace slotmap_bench
