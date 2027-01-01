// Updating every live element: the cost of each way to skip free slots, per live element.

#include "bench_support.hpp"

#include <slotmap/filtered.hpp>
#include <slotmap/slotmap.hpp>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

using Twig::Container::make_filtered;
using Twig::Container::SlotmapFlags;

namespace slotmap_bench {
namespace {

// Ways to keep elements and to visit the live ones. Each makes its container from a pattern and calls visit on
// every element it visits.

// Every slot up to the last one used, live or free. Free slots hold stale elements, which are updated too.
struct Raw {
	template<class T>
	using Container = BenchSlotmap<T, 0>;

	template<class T>
	static Container<T> make(const std::vector<bool>& live) {
		return makeSlotmap<Container<T>>(live);
	}

	static void forEach(auto& container, auto visit) {
		for (auto& element : container)
			visit(element);
	}
};

// Only live slots, through make_filtered, which checks ids or uses the skipfield or bitset that Flags selects.
template<unsigned Flags>
struct Filtered {
	template<class T>
	using Container = BenchSlotmap<T, Flags>;

	template<class T>
	static Container<T> make(const std::vector<bool>& live) {
		return makeSlotmap<Container<T>>(live);
	}

	static void forEach(auto& container, auto visit) {
		for (auto& element : make_filtered(container))
			visit(element);
	}
};

// Only the live elements, contiguous in a vector: the lower bound for any way of skipping free slots.
struct Packed {
	template<class T>
	using Container = std::vector<T>;

	template<class T>
	static Container<T> make(const std::vector<bool>& live) {
		Container<T> elements;
		for (std::size_t slot = 0; slot < live.size(); slot++)
			if (live[slot])
				elements.push_back(T::make(slot));
		return elements;
	}

	static void forEach(auto& container, auto visit) {
		for (auto& element : container)
			visit(element);
	}
};

template<class Variant, class T>
void iterate(benchmark::State& state, Pattern pattern) {
	const auto& live = liveSlots(pattern, static_cast<std::size_t>(state.range(0)));
	auto container = Variant::template make<T>(live);

	// Check what the variant visits, outside the timed loop: every slot for Raw, every live element otherwise.
	const auto liveCount = static_cast<std::int64_t>(std::ranges::count(live, true));
	std::int64_t visited = 0;
	Variant::forEach(container, [&](T&) { visited++; });
	if (visited != (std::is_same_v<Variant, Raw> ? state.range(0) : liveCount))
		state.SkipWithError("visited " + std::to_string(visited) + " elements, of " + std::to_string(liveCount) + " live");

	for (auto _ : state) {
		Variant::forEach(container, [](T& element) { element.update(); });
		benchmark::ClobberMemory();
	}
	state.SetItemsProcessed(state.iterations() * liveCount);
}

template<class Variant, class T>
void registerVariant(std::string_view variant, Pattern pattern, std::size_t slots) {
	const auto benchmarkName = "iterate/" + std::string(T::Name) + "/" + std::string(name(pattern)) + "/" + std::string(variant);
	benchmark::RegisterBenchmark(benchmarkName, iterate<Variant, T>, pattern)
		->ArgName("slots")
		->Arg(static_cast<std::int64_t>(slots))
		->Unit(benchmark::kMicrosecond);
}

// Slotmaps of particles of these sizes take 28 KB, 448 KB and 28 MB: about the L1 data cache of one core of a
// current desktop CPU, half its L2, and about the shared L3. Slotmaps of bodies take 2.4 times as much.
template<class T>
void registerVariants() {
	for (auto pattern : { Pattern::Full, Pattern::RandomHalf, Pattern::ClusteredHalf, Pattern::SparseTenth })
		for (std::size_t slots : { 1u << 10, 1u << 14, 1u << 20 }) {
			registerVariant<Raw, T>("raw", pattern, slots);
			registerVariant<Filtered<0>, T>("idcheck", pattern, slots);
			registerVariant<Filtered<SlotmapFlags::SEGREGATE>, T>("idcheck-soa", pattern, slots);
			registerVariant<Filtered<SlotmapFlags::SKIPFIELD>, T>("skipfield", pattern, slots);
			registerVariant<Filtered<SlotmapFlags::BITSET>, T>("bitset", pattern, slots);
			registerVariant<Packed, T>("packed", pattern, slots);
		}
}

} // namespace

void registerIterationBenchmarks() {
	registerVariants<Particle>();
	registerVariants<Body>();
}

} // namespace slotmap_bench
