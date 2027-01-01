#pragma once

// What the benchmarks share: the element types, the patterns of live and free slots, and the slotmap configuration.

#include <slotmap/slotmap.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <string_view>
#include <utility>
#include <vector>

namespace slotmap_bench {

inline constexpr float timeStep = 1.0f / 60;

// 24 bytes, a typical particle: moves along its velocity.
struct Particle {
	static constexpr std::string_view Name = "particle";

	static Particle make(std::size_t n) {
		const auto offset = static_cast<float>(n);
		return { .position = { offset, offset, offset }, .velocity = { 1, 2, 3 } };
	}

	void update() {
		for (std::size_t axis = 0; axis < 3; axis++)
			position[axis] += velocity[axis] * timeStep;
	}

	std::array<float, 3> position;
	std::array<float, 3> velocity;
};

// 64 bytes, with a heavier update: integrates acceleration, velocity and spin, and renormalizes its orientation.
struct Body {
	static constexpr std::string_view Name = "body";

	static Body make(std::size_t n) {
		const auto offset = static_cast<float>(n);
		return {
			.position = { offset, offset, offset },
			.velocity = { 1, 2, 3 },
			.acceleration = { 0, -9.8f, 0 },
			.orientation = { 1, 0, 0, 0 },
			.spin = { 0.1f, 0.2f, 0.3f },
		};
	}

	void update() {
		for (std::size_t axis = 0; axis < 3; axis++) {
			velocity[axis] += acceleration[axis] * timeStep;
			position[axis] += velocity[axis] * timeStep;
		}

		// The orientation changes by (0, spin) * orientation / 2 per unit of time (quaternion product).
		const auto [w, x, y, z] = orientation;
		const auto [sx, sy, sz] = spin;
		const auto half = timeStep / 2;
		std::array<float, 4> next{
			w - half * (sx * x + sy * y + sz * z),
			x + half * (sx * w + sy * z - sz * y),
			y + half * (sy * w + sz * x - sx * z),
			z + half * (sz * w + sx * y - sy * x),
		};
		const auto length = std::sqrt(next[0] * next[0] + next[1] * next[1] + next[2] * next[2] + next[3] * next[3]);
		for (auto& component : next)
			component /= length;
		orientation = next;
	}

	std::array<float, 3> position;
	std::array<float, 3> velocity;
	std::array<float, 3> acceleration;
	std::array<float, 4> orientation;
	std::array<float, 3> spin;
};

static_assert(sizeof(Particle) == 24 && sizeof(Body) == 64);

// Random numbers from a fixed seed, so that every variant and every run gets the same patterns and choices.
inline std::mt19937 fixedRandom() {
	return std::mt19937(20170910u); // NOLINT(bugprone-random-generator-seed): reproducible on purpose
}

// Which slots hold an element.
enum class Pattern : std::uint8_t {
	Full,
	RandomHalf,    // each slot live with probability 1/2
	ClusteredHalf, // runs of 1 to 128 live slots alternate with runs of 1 to 128 free ones
	SparseTenth,   // each slot live with probability 1/10: what is left after a spike
};

inline std::string_view name(Pattern pattern) {
	switch (pattern) {
		case Pattern::Full:
			return "full";
		case Pattern::RandomHalf:
			return "random-50%";
		case Pattern::ClusteredHalf:
			return "clustered-50%";
		case Pattern::SparseTenth:
			return "sparse-10%";
	}
	return "?";
}

// One flag per slot, true for live slots. The seed is fixed, so that every variant and every run gets the same
// pattern; patterns are computed once.
inline const std::vector<bool>& liveSlots(Pattern pattern, std::size_t slots) {
	static std::map<std::pair<Pattern, std::size_t>, std::vector<bool>> cache;
	auto& live = cache[{ pattern, slots }];
	if (!live.empty() || slots == 0)
		return live;

	auto random = fixedRandom();
	live.resize(slots);
	switch (pattern) {
		case Pattern::Full:
			live.flip();
			break;
		case Pattern::RandomHalf:
		case Pattern::SparseTenth:
			{
				std::bernoulli_distribution isLive(pattern == Pattern::RandomHalf ? 0.5 : 0.1);
				for (auto&& slot : live)
					slot = isLive(random);
				break;
			}
		case Pattern::ClusteredHalf:
			{
				std::uniform_int_distribution<std::size_t> runLength(1, 128);
				bool runIsLive = true;
				for (std::size_t slot = 0; slot < slots; runIsLive = !runIsLive)
					for (auto end = std::min(slots, slot + runLength(random)); slot < end; slot++)
						live[slot] = runIsLive;
				break;
			}
	}
	return live;
}

// 24-bit indices: room for the largest benchmarks, 2^20 slots.
template<class T, unsigned Flags>
using BenchSlotmap = Twig::Container::Slotmap<T, std::vector, 32, 8, Flags>;

// Pushes an element into every slot, then frees the slots that the pattern leaves free.
template<class TSlotmap>
TSlotmap makeSlotmap(const std::vector<bool>& live) {
	using T = typename TSlotmap::value_type;
	TSlotmap slotmap(static_cast<typename TSlotmap::Id::UInt>(live.size()));
	std::vector<typename TSlotmap::Id> ids;
	ids.reserve(live.size());
	for (std::size_t slot = 0; slot < live.size(); slot++)
		ids.push_back(slotmap.push(T::make(slot)));
	for (std::size_t slot = 0; slot < live.size(); slot++)
		if (!live[slot])
			slotmap.free(ids[slot]);
	return slotmap;
}

void registerIterationBenchmarks();
void registerAllocationBenchmarks();

} // namespace slotmap_bench
