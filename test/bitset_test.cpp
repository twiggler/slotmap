#include "test_support.hpp"

#include <slotmap/detail/occupancy/bitset.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

using slotmap_test::testSeed;

namespace {

// A bitset together with the model it should match: one flag per slot, true while the slot is live.
template<class Word>
struct ModeledBitset {
	explicit ModeledBitset(std::size_t size) :
		bitset(size),
		live(size, false) {}

	void toggle(std::size_t slot) {
		live[slot] = !live[slot];
		if (live[slot])
			bitset.unskip(slot);
		else
			bitset.skip(slot);
	}

	Twig::Container::detail::Bitset<std::vector<Word>> bitset;
	std::vector<bool> live;
};

// The slotmap passes as end the number of slots it has used; every slot from there on is free.
std::size_t pastLastLive(const std::vector<bool>& live) {
	const auto last = std::ranges::find(live.rbegin(), live.rend(), true);
	return static_cast<std::size_t>(live.rend() - last);
}

// Answers to every query an iterator can make: next(from, end) for every from up to end, then prev(before) for
// every before past the first live slot.
template<class Next, class Prev>
std::vector<std::size_t> answers(const std::vector<bool>& live, std::size_t end, Next next, Prev prev) {
	std::vector<std::size_t> result;
	for (std::size_t from = 0; from <= end; from++)
		result.push_back(next(from, end));
	const auto firstLive = static_cast<std::size_t>(std::ranges::find(live, true) - live.begin());
	for (auto before = firstLive + 1; before <= end; before++)
		result.push_back(prev(before));
	return result;
}

// The answers found by checking slot by slot.
std::vector<std::size_t> expectedAnswers(const std::vector<bool>& live, std::size_t end) {
	const auto next = [&](std::size_t from, std::size_t until) {
		while (from < until && !live[from])
			from++;
		return from;
	};
	const auto prev = [&](std::size_t before) {
		do
			before--;
		while (!live[before]);
		return before;
	};
	return answers(live, end, next, prev);
}

template<class Word>
std::vector<std::size_t> actualAnswers(const ModeledBitset<Word>& state, std::size_t end) {
	const auto next = [&](std::size_t from, std::size_t until) { return state.bitset.next(from, until); };
	const auto prev = [&](std::size_t before) { return state.bitset.prev(before); };
	return answers(state.live, end, next, prev);
}

// A bitset of 8-bit words in which exactly the slots set in `liveSlots` are live. It takes every slot, then frees
// the others, as a slotmap would.
template<std::size_t Size>
ModeledBitset<std::uint8_t> withLiveSlots(const std::bitset<Size>& liveSlots) {
	ModeledBitset<std::uint8_t> result(Size);
	for (std::size_t slot = 0; slot < Size; slot++)
		result.toggle(slot);
	for (std::size_t slot = 0; slot < Size; slot++)
		if (!liveSlots.test(slot))
			result.toggle(slot);
	return result;
}

// Every pattern of 16 slots in two 8-bit words, with every end the slotmap could pass: live slots in either word,
// in both or in neither, and ends inside a word and on its boundary.
TEST(Bitset, ExhaustivePatterns) {
	constexpr std::size_t size = 16;
	for (unsigned long pattern = 0; pattern < (1ul << size); pattern++) {
		const auto state = withLiveSlots(std::bitset<size>(pattern));
		for (auto end = pastLastLive(state.live); end <= size; end++)
			ASSERT_EQ(actualAnswers(state, end), expectedAnswers(state.live, end))
				<< "live slots " << std::bitset<size>(pattern) << " (slot 0 rightmost), end " << end;
	}
}

// Takes random free slots until all are live, then frees random live slots until none is, so the pattern passes
// through every density, including runs of empty words.
template<class Word>
void expectRandomTogglesFindLiveSlots(std::size_t size) {
	const auto seed = testSeed();
	SCOPED_TRACE("SLOTMAP_TEST_SEED=" + std::to_string(seed));
	std::mt19937 random(seed);
	std::uniform_int_distribution<std::size_t> anySlot(0, size - 1);

	ModeledBitset<Word> state(size);
	for (const bool makeLive : { true, false }) {
		for (std::size_t step = 0; step < size; step++) {
			auto slot = anySlot(random);
			while (state.live[slot] == makeLive)
				slot = anySlot(random);
			state.toggle(slot);
			ASSERT_EQ(actualAnswers(state, size), expectedAnswers(state.live, size)) << "after toggling slot " << slot;
		}
	}
}

TEST(Bitset, RandomTogglesWithSmallWords) {
	expectRandomTogglesFindLiveSlots<std::uint8_t>(300);
}

TEST(Bitset, RandomToggles) {
	expectRandomTogglesFindLiveSlots<std::uint64_t>(500);
}

} // namespace
