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

// What iterators visit: forward from the first live slot to end, then backward from end to the first live slot, and
// one step forward from every slot the backward walk reaches. Every walk ends with end, where an iterator stops.

// The walks found by checking slot by slot.
std::vector<std::size_t> expectedWalks(const std::vector<bool>& live, std::size_t end) {
	const auto nextLive = [&](std::size_t from) {
		while (from < end && !live[from])
			from++;
		return from;
	};

	std::vector<std::size_t> walks;
	for (auto slot = nextLive(0); slot < end; slot = nextLive(slot + 1))
		walks.push_back(slot);
	walks.push_back(end);
	for (auto slot = end; slot-- > 0;)
		if (live[slot]) {
			walks.push_back(slot);
			walks.push_back(nextLive(slot + 1));
		}
	return walks;
}

// The walks the bitset takes. At most end + 1 steps forward, so that a bitset that never reaches end fails the
// comparison instead of looping.
template<class Word>
std::vector<std::size_t> actualWalks(const ModeledBitset<Word>& state, std::size_t end) {
	const auto& bitset = state.bitset;
	Twig::Container::detail::BitsetCursor cursor;
	std::vector<std::size_t> walks{ bitset.first(cursor, end) };
	while (walks.back() != end && walks.size() <= end)
		walks.push_back(bitset.next(cursor, end));

	const auto firstLive = static_cast<std::size_t>(std::ranges::find(state.live, true) - state.live.begin());
	for (auto slot = end; slot > firstLive;) {
		slot = bitset.prev(cursor, slot);
		walks.push_back(slot);
		auto forward = cursor;
		walks.push_back(bitset.next(forward, end));
	}
	return walks;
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
			ASSERT_EQ(actualWalks(state, end), expectedWalks(state.live, end))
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
			ASSERT_EQ(actualWalks(state, size), expectedWalks(state.live, size)) << "after toggling slot " << slot;
		}
	}
}

// The cursor rereads its word at every step, so slots freed while iterating are skipped, even in the current word.
TEST(Bitset, SkipsSlotsFreedWhileIterating) {
	constexpr std::size_t size = 16;
	ModeledBitset<std::uint64_t> state(size);
	for (std::size_t slot = 0; slot < size; slot++)
		state.toggle(slot);

	Twig::Container::detail::BitsetCursor cursor;
	ASSERT_EQ(state.bitset.first(cursor, size), 0u);
	state.toggle(1);
	state.toggle(2);
	EXPECT_EQ(state.bitset.next(cursor, size), 3u);
}

TEST(Bitset, RandomTogglesWithSmallWords) {
	expectRandomTogglesFindLiveSlots<std::uint8_t>(300);
}

TEST(Bitset, RandomToggles) {
	expectRandomTogglesFindLiveSlots<std::uint64_t>(500);
}

} // namespace
