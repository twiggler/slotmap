#include "test_support.hpp"

#include <slotmap/detail/slotmap.hpp>
#include <slotmap/detail/storage/aggregate.hpp>
#include <slotmap/filtered.hpp>
#include <slotmap/slotmap.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <deque>
#include <iterator>
#include <cstdint>
#include <memory_resource>
#include <random>
#include <ranges>
#include <string>
#include <type_traits>
#include <vector>

using namespace Twig::Container;
using namespace slotmap_test;

namespace {

// ---------------------------------------------------------------------------------------------------------
// Typed tests over every storage layout and iteration mode.
// ---------------------------------------------------------------------------------------------------------

template<class T, unsigned Flags>
using TestSlotmap = Slotmap<T, std::vector, 32, 16, Flags>;

using SlotmapTypes =
	::testing::Types<TestSlotmap<int, 0>, TestSlotmap<int, SlotmapFlags::SKIPFIELD>, TestSlotmap<int, SlotmapFlags::SEGREGATE>,
					 TestSlotmap<int, SlotmapFlags::SKIPFIELD | SlotmapFlags::SEGREGATE>, TestSlotmap<std::string, 0>,
					 TestSlotmap<std::string, SlotmapFlags::SKIPFIELD>, TestSlotmap<int, SlotmapFlags::BITSET>,
					 TestSlotmap<int, SlotmapFlags::BITSET | SlotmapFlags::SEGREGATE>, TestSlotmap<std::string, SlotmapFlags::BITSET>,
					 // Wide ids, whose skipfield entries are not promoted to int: a 24-bit index (32-bit entries),
					 // 32-bit fields (64-bit entries, see Id::UInt) and a 48-bit index (64-bit entries).
					 Slotmap<int, std::vector, 32, 8, SlotmapFlags::SKIPFIELD>, Slotmap<int, std::vector, 64, 32, SlotmapFlags::SKIPFIELD>,
					 Slotmap<int, std::vector, 64, 16, SlotmapFlags::SKIPFIELD>>;

template<class TSlotmap>
class SlotmapTest : public ::testing::Test {};
TYPED_TEST_SUITE(SlotmapTest, SlotmapTypes);

TYPED_TEST(SlotmapTest, SelectsStorageLayout) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	using Aggregate = detail::AggregateStorage<std::vector, T, typename TSlotmap::Id>;
	constexpr bool expectSegregate = TSlotmap::Segregating || !std::is_standard_layout_v<T>;
	static_assert(expectSegregate != std::is_same_v<typename TSlotmap::Storage, Aggregate>);
}

TYPED_TEST(SlotmapTest, InsertDelete) {
	using TSlotmap = TypeParam;
	using TId = typename TSlotmap::Id;
	using T = typename TSlotmap::value_type;
	TSlotmap slotmap(10);
	Model<TSlotmap> model;

	auto first = slotmap.push(makeValue<T>(1));
	EXPECT_TRUE((first == TId{ 0, 1 }));
	model[0] = { first, makeValue<T>(1) };
	expectEqualsModel(slotmap, model);

	auto middle = slotmap.push(makeValue<T>(2));
	EXPECT_TRUE((middle == TId{ 1, 2 }));
	model[1] = { middle, makeValue<T>(2) };
	expectEqualsModel(slotmap, model);

	auto& last = slotmap.alloc();
	last = makeValue<T>(3);
	model[2] = { TId{ 2, 3 }, makeValue<T>(3) };
	expectEqualsModel(slotmap, model);

	EXPECT_TRUE(slotmap.free(middle));
	model.erase(1);
	expectEqualsModel(slotmap, model);

	EXPECT_FALSE(slotmap.free(middle));
	expectEqualsModel(slotmap, model);

	auto reused = slotmap.push(makeValue<T>(4));
	EXPECT_TRUE((reused == TId{ 1, 4 }));
	model[1] = { reused, makeValue<T>(4) };
	expectEqualsModel(slotmap, model);

	EXPECT_TRUE(slotmap.free(last));
	model.erase(2);
	expectEqualsModel(slotmap, model);

	EXPECT_FALSE(slotmap.free(last));
	expectEqualsModel(slotmap, model);

	auto tail = slotmap.push(makeValue<T>(5));
	EXPECT_TRUE((tail == TId{ 2, 5 }));
	model[2] = { tail, makeValue<T>(5) };
	expectEqualsModel(slotmap, model);
}

// Decrementing across a run of free slots lands on the last live slot before the run.
TYPED_TEST(SlotmapTest, DecrementSkipsFreeRun) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	TSlotmap slotmap(6);
	std::vector<typename TSlotmap::Id> ids;
	ids.reserve(6);
	for (int n = 0; n < 6; n++)
		ids.push_back(slotmap.push(makeValue<T>(n)));
	slotmap.free(ids[2]);
	slotmap.free(ids[3]);

	auto filtered = make_filtered(slotmap);
	auto it = filtered.begin();
	++it;
	++it; // slot 4
	ASSERT_EQ(*it, makeValue<T>(4));
	--it;
	EXPECT_EQ(*it, makeValue<T>(1));
}

// Elements may be freed during filtered iteration, the current one or ones further on; freed elements are not
// visited. Here every element in a slot that is a multiple of 4 frees the three elements after it, and every element
// in a slot that is a multiple of 3 frees itself, so that freed slots join runs on either side.
TYPED_TEST(SlotmapTest, FreesWhileIterating) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	constexpr std::size_t count = 100;
	TSlotmap slotmap(count);
	std::vector<typename TSlotmap::Id> ids;
	ids.reserve(count);
	for (std::size_t slot = 0; slot < count; slot++)
		ids.push_back(slotmap.push(makeValue<T>(static_cast<int>(slot))));

	const auto freedBy = [&](std::size_t slot) {
		std::vector<std::size_t> freed;
		if (slot % 4 == 0)
			for (auto next = slot + 1; next < std::min(slot + 4, count); next++)
				freed.push_back(next);
		if (slot % 3 == 0)
			freed.push_back(slot);
		return freed;
	};

	std::vector<std::size_t> expected;
	std::vector<bool> isFree(count);
	for (std::size_t slot = 0; slot < count; slot++)
		if (!isFree[slot]) {
			expected.push_back(slot);
			for (auto freed : freedBy(slot))
				isFree[freed] = true;
		}

	std::vector<std::size_t> visited;
	for (auto& element : make_filtered(slotmap)) {
		const auto slot = static_cast<std::size_t>(slotmap.id(element).index);
		visited.push_back(slot);
		for (auto freed : freedBy(slot))
			slotmap.free(ids[freed]);
	}
	EXPECT_EQ(visited, expected);
}

// An iterator whose element was freed still steps to the live elements on either side; here the freed element joins
// the runs of free slots around it into one.
TYPED_TEST(SlotmapTest, StepsFromFreedElement) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	TSlotmap slotmap(10);
	std::vector<typename TSlotmap::Id> ids;
	ids.reserve(10);
	for (int n = 0; n < 10; n++)
		ids.push_back(slotmap.push(makeValue<T>(n)));
	for (auto slot : { 2, 3, 4, 6, 7, 8 })
		slotmap.free(ids[slot]);

	auto filtered = make_filtered(slotmap);
	auto forward = std::ranges::find(filtered, makeValue<T>(5));
	ASSERT_NE(forward, filtered.end());
	auto backward = forward;
	slotmap.free(ids[5]);
	EXPECT_EQ(*++forward, makeValue<T>(9));
	EXPECT_EQ(*--backward, makeValue<T>(1));
}

enum class FreeBy : std::uint8_t { Id, Reference };

// One step of an exploration: a push, or freeing the element in `slot`.
struct Operation {
	enum class Kind : std::uint8_t { Push, Free };

	Kind kind = Kind::Push;
	std::size_t slot = 0;
	FreeBy by = FreeBy::Id;
};

std::string describe(const std::vector<Operation>& history) {
	if (history.empty())
		return "no operations";
	std::string text;
	for (const auto& operation : history) {
		if (!text.empty())
			text += ", ";
		if (operation.kind == Operation::Kind::Push)
			text += "push";
		else
			text += "free slot " + std::to_string(operation.slot) + (operation.by == FreeBy::Id ? " by id" : " by reference");
	}
	return text;
}

// A 4-slot slotmap together with the model it should match, the ids it has freed, and the operations that led
// here. The operations only change state; checking happens separately, in expectMatchesModel.
template<class TSlotmap>
struct ModeledSlotmap {
	void push() {
		// The number of earlier operations makes every pushed value in one history distinct.
		auto value = makeValue<typename TSlotmap::value_type>(static_cast<int>(history.size()));
		auto id = slotmap.push(value);
		model[id.index] = { id, value };
		history.push_back({ .kind = Operation::Kind::Push });
	}

	void free(std::size_t slot, FreeBy by) {
		auto id = model.at(slot).first;
		if (by == FreeBy::Id)
			slotmap.free(id);
		else
			slotmap.free(*slotmap.find(id));
		model.erase(slot);
		freedIds.push_back(id);
		history.push_back({ .kind = Operation::Kind::Free, .slot = slot, .by = by });
	}

	// Every state one operation away: a push if there is room, and freeing each live slot, by id and by reference.
	std::vector<ModeledSlotmap> successors() const {
		std::vector<ModeledSlotmap> next;
		if (model.size() < slotmap.capacity())
			next.emplace_back(*this).push();
		for (auto slot : model | std::views::keys)
			for (auto by : { FreeBy::Id, FreeBy::Reference })
				next.emplace_back(*this).free(slot, by);
		return next;
	}

	TSlotmap slotmap{ 4 };
	Model<TSlotmap> model;
	std::vector<typename TSlotmap::Id> freedIds;
	std::vector<Operation> history;
};

// The slotmap holds exactly the model's elements, and no freed id finds anything. A free that fails shows up here
// too, because the model has already dropped the element.
template<class TSlotmap>
void expectMatchesModel(const ModeledSlotmap<TSlotmap>& state) {
	expectEqualsModel(state.slotmap, state.model);
	for (auto id : state.freedIds)
		EXPECT_EQ(state.slotmap.find(id), nullptr) << "a freed id still finds an element";
}

// Every sequence of up to 9 operations on a 4-slot slotmap, checked against the model after each operation.
// Breadth-first, so the first failure reported comes from a shortest failing sequence.
TYPED_TEST(SlotmapTest, ExhaustiveOperationSequences) {
	constexpr std::size_t maxOperations = 9;
	std::deque<ModeledSlotmap<TypeParam>> pending(1);
	while (!pending.empty()) {
		const auto state = std::move(pending.front());
		pending.pop_front();

		expectMatchesModel(state);
		if (::testing::Test::HasFailure())
			FAIL() << "the failures above occurred after: " << describe(state.history);

		if (state.history.size() < maxOperations)
			for (auto& next : state.successors())
				pending.push_back(std::move(next));
	}
}

TYPED_TEST(SlotmapTest, RandomOperationSequences) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	const auto seed = testSeed();
	SCOPED_TRACE("SLOTMAP_TEST_SEED=" + std::to_string(seed));
	std::mt19937 random(seed);
	std::uniform_int_distribution<int> operation(0, 9);

	TSlotmap slotmap(200); // more slots than one 64-bit word of a bitset covers
	Model<TSlotmap> model;
	std::vector<typename TSlotmap::Id> stale;
	// Generations come from one counter that wraps. Once it has, a stale id may legitimately match a reused slot,
	// so stale ids are only checked before that.
	const std::size_t distinctGenerations = TSlotmap::Id::limits().generation;
	std::size_t allocations = 0;

	for (int step = 0; step < 20000 && !::testing::Test::HasFailure(); step++) {
		// Phases that mostly push alternate with phases that mostly free, so the slotmap passes through every
		// occupancy, from empty to full.
		const bool filling = step / 1000 % 2 == 0;
		const int op = operation(random);
		if (op < (filling ? 7 : 2) && model.size() < slotmap.capacity()) {
			auto value = makeValue<T>(step);
			auto id = slotmap.push(value);
			model[id.index] = { id, value };
			allocations++;
		} else if (op < 9 && !model.empty()) {
			auto entry = std::next(model.begin(), std::uniform_int_distribution<std::size_t>(0, model.size() - 1)(random));
			auto id = entry->second.first;
			EXPECT_TRUE(op % 2 == 0 ? slotmap.free(id) : slotmap.free(*slotmap.find(id)));
			stale.push_back(id);
			model.erase(entry);
		} else if (!stale.empty() && allocations < distinctGenerations) {
			auto id = stale[std::uniform_int_distribution<std::size_t>(0, stale.size() - 1)(random)];
			EXPECT_FALSE(slotmap.free(id));
			EXPECT_EQ(slotmap.find(id), nullptr);
		}

		if (step % 128 == 0)
			expectEqualsModel(slotmap, model);
	}
	expectEqualsModel(slotmap, model);
}

// Id::null() is the natural "no element" key (no missile target, no selection). It must never resolve, not on a
// new slotmap, not after slots were used, and not after clear().
TYPED_TEST(SlotmapTest, NullIdFindsNothing) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	const auto null = TSlotmap::Id::null();
	TSlotmap slotmap(4);
	EXPECT_EQ(slotmap.find(null), nullptr);
	EXPECT_FALSE(slotmap.free(null));

	auto first = slotmap.push(makeValue<T>(1));
	slotmap.push(makeValue<T>(2));
	EXPECT_EQ(slotmap.find(null), nullptr);
	slotmap.free(first);
	EXPECT_EQ(slotmap.find(null), nullptr);
	EXPECT_FALSE(slotmap.free(null));

	slotmap.clear();
	EXPECT_EQ(slotmap.find(null), nullptr);
	EXPECT_FALSE(slotmap.free(null));
	EXPECT_EQ(slotmap.size(), 0u);
}

TYPED_TEST(SlotmapTest, WorksWithStdRanges) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	using FilteredRange = decltype(make_filtered(std::declval<TSlotmap&>()));
	static_assert(std::bidirectional_iterator<typename TSlotmap::iterator>);
	static_assert(std::convertible_to<typename TSlotmap::iterator, typename TSlotmap::const_iterator>);
	static_assert(std::ranges::bidirectional_range<TSlotmap> && std::ranges::common_range<TSlotmap>);
	static_assert(std::ranges::bidirectional_range<const TSlotmap>);
	static_assert(std::ranges::bidirectional_range<FilteredRange> && std::ranges::view<FilteredRange>);
	static_assert(std::ranges::borrowed_range<FilteredRange>);
	// Raw iteration visits every slot and is random access, as in v1; skipping free slots can only step.
	static_assert(std::random_access_iterator<typename TSlotmap::iterator>);
	static_assert(std::random_access_iterator<typename TSlotmap::const_iterator>);
	static_assert(std::ranges::random_access_range<TSlotmap> && std::ranges::random_access_range<const TSlotmap>);
	static_assert(!std::random_access_iterator<std::ranges::iterator_t<FilteredRange>>);

	TSlotmap slotmap(8);
	std::vector<typename TSlotmap::Id> ids;
	ids.reserve(6);
	for (int n = 0; n < 6; n++)
		ids.push_back(slotmap.push(makeValue<T>(n)));
	slotmap.free(ids[1]);
	slotmap.free(ids[2]);
	slotmap.free(ids[4]);

	const std::vector<T> live{ makeValue<T>(0), makeValue<T>(3), makeValue<T>(5) };
	EXPECT_TRUE(std::ranges::equal(make_filtered(slotmap), live));
	EXPECT_TRUE(std::ranges::equal(make_filtered(slotmap) | std::views::reverse, live | std::views::reverse));
	EXPECT_EQ(std::ranges::distance(make_filtered(slotmap)), 3);

	auto found = std::ranges::find(make_filtered(slotmap), makeValue<T>(3)); // borrowed: outlives the view
	ASSERT_NE(found, make_filtered(slotmap).end());
	EXPECT_EQ(slotmap.id(*found), ids[3]);

	typename TSlotmap::const_iterator first = slotmap.begin();
	EXPECT_TRUE(first == slotmap.begin());
}

TYPED_TEST(SlotmapTest, RawIterationIsRandomAccess) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	TSlotmap slotmap(8);
	for (int n : { 5, 3, 7, 1 })
		slotmap.push(makeValue<T>(n));

	const auto begin = slotmap.begin();
	EXPECT_EQ(slotmap.end() - begin, 4);
	EXPECT_EQ(begin[2], makeValue<T>(7));
	EXPECT_EQ(*(begin + 3), makeValue<T>(1));
	EXPECT_EQ(*(slotmap.end() - 1), makeValue<T>(1));
	EXPECT_TRUE(begin < begin + 1);

	const TSlotmap& constSlotmap = slotmap;
	EXPECT_EQ(constSlotmap.begin()[1], makeValue<T>(3));

	std::ranges::sort(slotmap);
	EXPECT_TRUE(std::ranges::is_sorted(slotmap));
	EXPECT_EQ(slotmap.begin()[0], makeValue<T>(1));
}

TYPED_TEST(SlotmapTest, IteratesConstSlotmap) {
	using TSlotmap = TypeParam;
	using T = typename TSlotmap::value_type;
	TSlotmap slotmap(4);
	auto id = slotmap.push(makeValue<T>(1));
	slotmap.push(makeValue<T>(2));
	slotmap.free(id);

	const TSlotmap& constSlotmap = slotmap;
	EXPECT_EQ(collectForward(constSlotmap).size(), 2u); // raw iteration includes the free slot
	EXPECT_EQ(collectForward(make_filtered(constSlotmap)), std::vector<T>{ makeValue<T>(2) });
}

// ---------------------------------------------------------------------------------------------------------
// Growth.
// ---------------------------------------------------------------------------------------------------------

struct Element {
	static constexpr std::uint32_t Magic = 0xFEFEFEFE;
	Element() :
		x(Magic) {}
	Element(std::uint32_t v) :
		x(v) {}

	bool operator==(const Element& other) const = default;

	std::uint32_t x;
};

template<unsigned Flags>
using GrowSlotmap = Slotmap<Element, std::vector, 32, 16, SlotmapFlags::GROW | Flags>;

using GrowSlotmapTypes =
	::testing::Types<GrowSlotmap<0>, GrowSlotmap<SlotmapFlags::SKIPFIELD>, GrowSlotmap<SlotmapFlags::SEGREGATE>,
					 GrowSlotmap<SlotmapFlags::SKIPFIELD | SlotmapFlags::SEGREGATE>, GrowSlotmap<SlotmapFlags::BITSET>>;

template<class TSlotmap>
class GrowSlotmapTest : public ::testing::Test {};
TYPED_TEST_SUITE(GrowSlotmapTest, GrowSlotmapTypes);

TYPED_TEST(GrowSlotmapTest, GrowsWhenFull) {
	using TSlotmap = TypeParam;
	TSlotmap slotmap(4);
	const auto initialCapacity = slotmap.capacity();

	std::uint32_t itemCount = 0;
	do {
		slotmap.push(itemCount++);
	} while (slotmap.size() < slotmap.capacity());
	slotmap.push(itemCount++);
	EXPECT_GT(slotmap.capacity(), initialCapacity + 1);

	std::uint32_t i = 0;
	for (auto&& element : slotmap) {
		auto id = slotmap.id(element);
		EXPECT_EQ(id.index, i);
		EXPECT_EQ(element, Element(i));
		EXPECT_EQ(id.generation, ++i);
	}

	do {
		const auto& item = slotmap.alloc();
		EXPECT_EQ(item.x, Element::Magic); // new slots are value-initialized
		itemCount++;
	} while (itemCount < slotmap.capacity());
}

// Starting from no slots, the first growth steps are the smallest, which once left the skipfield without an entry
// for the sentinel past the last slot.
TYPED_TEST(GrowSlotmapTest, GrowsFromZeroCapacity) {
	using TSlotmap = TypeParam;
	TSlotmap slotmap(0);
	Model<TSlotmap> model;
	std::vector<typename TSlotmap::Id> ids;
	for (std::uint32_t n = 0; n < 20; n++) {
		auto id = slotmap.push(n);
		ids.push_back(id);
		model[id.index] = { id, n };
		expectEqualsModel(slotmap, model);
	}
	for (std::size_t n = 1; n < ids.size(); n += 2) {
		slotmap.free(ids[n]);
		model.erase(ids[n].index);
		expectEqualsModel(slotmap, model);
	}
}

// ---------------------------------------------------------------------------------------------------------
// Individual behaviors.
// ---------------------------------------------------------------------------------------------------------

// Ids stay compact: both fields share one integer of the smallest suitable type.
TEST(Slotmap, IdLayout) {
	using detail::Id;
	static_assert(std::is_same_v<Id<16, 8>::UInt, std::uint_least8_t> && sizeof(Id<16, 8>) == 2);
	static_assert(std::is_same_v<Id<32, 16>::UInt, std::uint_least16_t> && sizeof(Id<32, 16>) == 4);
	static_assert(std::is_same_v<Id<32, 8>::UInt, std::uint_least32_t> && sizeof(Id<32, 8>) == 4);
	static_assert(std::is_same_v<Id<64, 32>::UInt, std::uint_least64_t> && sizeof(Id<64, 32>) == 8);
	static_assert(std::is_same_v<Id<64, 16>::UInt, std::uint_least64_t> && sizeof(Id<64, 16>) == 8);
	using ThirtyTwoBitFields = Id<64, 32>;
	using FortyEightBitIndex = Id<64, 16>;
	EXPECT_EQ(ThirtyTwoBitFields::limits().index, 0xFFFFFFFFu);
	EXPECT_EQ(FortyEightBitIndex::limits().index, 0xFFFFFFFFFFFFu);
}

// Generations cycle through 1 … max, skipping 0, which marks invalid ids.
TEST(Slotmap, IdGenerationsCycle) {
	using detail::Id;
	using ThreeBitGeneration = Id<8, 3>; // generations 1 … 7
	constexpr auto cycle = [] {
		std::array<unsigned, 8> generations{};
		ThreeBitGeneration::UInt generation = 1;
		for (auto& entry : generations) {
			entry = generation;
			generation = ThreeBitGeneration::evolve(generation);
		}
		return generations;
	}();
	static_assert(cycle == std::array<unsigned, 8>{ 1, 2, 3, 4, 5, 6, 7, 1 });

	using OneBitGeneration = Id<2, 1>; // only generation 1
	static_assert(OneBitGeneration::evolve(1) == 1);

	using ThirtyTwoBitGeneration = Id<64, 32>; // fields not promoted to int
	static_assert(ThirtyTwoBitGeneration::evolve(0xFFFFFFFEu) == 0xFFFFFFFFu);
	static_assert(ThirtyTwoBitGeneration::evolve(0xFFFFFFFFu) == 1);
}

TEST(Slotmap, HandlesGenerationCycle) {
	using TSlotmap = Slotmap<std::uint8_t, std::vector, 2>; // one index bit, one generation bit
	TSlotmap slotmap(1);
	auto& element = slotmap.alloc();
	auto beforeCycleId = slotmap.id(element);

	slotmap.free(element);
	auto& elementAfterCycle = slotmap.alloc();
	auto afterCycleId = slotmap.id(elementAfterCycle);

	EXPECT_EQ(beforeCycleId.index, afterCycleId.index);
	EXPECT_EQ(beforeCycleId.generation, afterCycleId.generation);
}

TEST(Slotmap, SupportsSixtyFourBitIds) {
	using TSlotmap = Slotmap<int, std::vector, 64, 32>;
	TSlotmap slotmap(4);
	auto first = slotmap.push(1);
	EXPECT_TRUE(slotmap.free(first));
	auto second = slotmap.push(2);

	EXPECT_EQ(second.index, first.index);
	EXPECT_EQ(second.generation, first.generation + 1);
	EXPECT_EQ(slotmap.find(first), nullptr);
	ASSERT_NE(slotmap.find(second), nullptr);
	EXPECT_EQ(*slotmap.find(second), 2);
}

TEST(Slotmap, NullIdOnEmptyGrowableSlotmap) {
	using TSlotmap = Slotmap<int, std::vector, 32, 16, SlotmapFlags::GROW>;
	TSlotmap slotmap(0);
	EXPECT_EQ(slotmap.find(TSlotmap::Id::null()), nullptr);

	auto id = slotmap.push(7);
	EXPECT_EQ(slotmap.find(TSlotmap::Id::null()), nullptr);
	ASSERT_NE(slotmap.find(id), nullptr);
	EXPECT_EQ(*slotmap.find(id), 7);
}

TEST(Slotmap, ThrowsWhenOutOfSlots) {
	using TSlotmap = Slotmap<unsigned, std::vector, 4>;
	TSlotmap slotmap(0);

	EXPECT_THROW(slotmap.alloc(), OutOfSlots);
}

TEST(Slotmap, Clear) {
	using TSlotmap = Slotmap<std::uint8_t, std::vector, 2>;
	TSlotmap slotmap(2);
	auto capacity = slotmap.capacity();
	auto id = slotmap.id(slotmap.alloc());

	slotmap.clear();

	EXPECT_EQ(slotmap.find(id), nullptr);
	EXPECT_EQ(slotmap.size(), 0u);
	EXPECT_EQ(slotmap.capacity(), capacity);
}

// Memory resource that counts allocations, to check that the slotmap allocates through the given allocator.
class CountingResource : public std::pmr::memory_resource {
public:
	std::size_t bytesAllocated = 0;

private:
	void* do_allocate(std::size_t bytes, std::size_t alignment) override {
		bytesAllocated += bytes;
		return std::pmr::new_delete_resource()->allocate(bytes, alignment);
	}

	void do_deallocate(void* p, std::size_t bytes, std::size_t alignment) override {
		std::pmr::new_delete_resource()->deallocate(p, bytes, alignment);
	}

	bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
		return this == &other;
	}
};

// Bytes that a 4-slot slotmap holding one element allocates through its allocator.
template<unsigned Flags>
std::size_t bytesAllocated() {
	CountingResource resource;
	Slotmap<std::uint8_t, std::pmr::vector, 16, 8, Flags> slotmap(4, 1, &resource);
	auto id = slotmap.push(7);
	EXPECT_NE(slotmap.find(id), nullptr);
	return resource.bytesAllocated;
}

// The storage allocates through the slotmap's allocator, and so does the skipfield or bitset if there is one.
TEST(Slotmap, UsesCustomAllocator) {
	const auto storageOnly = bytesAllocated<0>();
	EXPECT_GT(storageOnly, 0u);
	EXPECT_GT(bytesAllocated<SlotmapFlags::SKIPFIELD>(), storageOnly);
	EXPECT_GT(bytesAllocated<SlotmapFlags::BITSET>(), storageOnly);
}

TEST(Slotmap, IteratorsAreDefaultConstructible) {
	using AggregateSlotmap = Slotmap<std::uint8_t, std::vector, 2>;
	using SegregateSlotmap = Slotmap<std::string, std::vector, 2, 1, SlotmapFlags::SEGREGATE>;
	using SkipfieldSlotmap = Slotmap<std::uint8_t, std::vector, 2, 1, SlotmapFlags::SKIPFIELD>;
	using BitsetSlotmap = Slotmap<std::uint8_t, std::vector, 2, 1, SlotmapFlags::BITSET>;

	static_assert(std::default_initializable<typename AggregateSlotmap::iterator>);
	static_assert(std::default_initializable<typename Filtered<AggregateSlotmap, false>::iterator>);
	static_assert(std::default_initializable<typename SegregateSlotmap::iterator>);
	static_assert(std::default_initializable<typename Filtered<SegregateSlotmap, false>::iterator>);
	static_assert(std::default_initializable<typename Filtered<SkipfieldSlotmap, true>::iterator>);
	static_assert(std::default_initializable<typename Filtered<BitsetSlotmap, true>::iterator>);
}

} // namespace
