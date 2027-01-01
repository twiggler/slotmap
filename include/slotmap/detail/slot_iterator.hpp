#pragma once

#include "attributes.hpp"
#include "occupancy/bitset.hpp"
#include "occupancy/skipfield.hpp"

#include <compare>
#include <cstddef>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>

namespace Twig::Container::detail {

// Gives iterators and views access to a slotmap's internals; Slotmap befriends it.
struct SlotmapAccess {
	template<class Map>
	static auto& storage(Map& map) {
		return map._storage;
	}

	template<class Map>
	static const auto& occupancy(const Map& map) {
		return map._occupancy;
	}

	template<class Map>
	static std::size_t top(const Map& map) {
		return map._top;
	}
};

// Advance policies decide which slots in [0, top) an iterator visits. What a policy keeps between steps is its
// State, which each iterator holds.

struct NoState {};

// Visits every slot, including free ones.
struct RawAdvance {
	using State = NoState;

	static std::size_t first(const auto& /*map*/, std::size_t /*end*/, State& /*state*/) {
		return 0;
	}

	static std::size_t next(const auto& /*map*/, std::size_t index, std::size_t /*end*/, State& /*state*/) {
		return index + 1;
	}

	static std::size_t prev(const auto& /*map*/, std::size_t index, State& /*state*/) {
		return index - 1;
	}
};

// Visits slots whose stored id is valid, checking each slot.
struct IdCheckAdvance {
	using State = NoState;

	static bool live(const auto& map, std::size_t index) {
		return SlotmapAccess::storage(map).id(index).valid();
	}

	static std::size_t first(const auto& map, std::size_t end, State& /*state*/) {
		std::size_t index = 0;
		while (index < end && !live(map, index))
			index++;
		return index;
	}

	static std::size_t next(const auto& map, std::size_t index, std::size_t end, State& /*state*/) {
		do
			index++;
		while (index < end && !live(map, index));
		return index;
	}

	static std::size_t prev(const auto& map, std::size_t index, State& /*state*/) {
		do
			index--;
		while (!live(map, index));
		return index;
	}
};

// Jumps over runs of free slots using the skipfield, where the first slot of a run holds its length and the others
// their position in it, counting from 2, so that both ends hold the length. The skipfield has a sentinel entry at
// index top, which is never part of a run.
//
// The iterator's own slot may have been freed since it got there, joining a run. Its entry then tells where that run
// starts, and the run's first entry where it ends.
struct SkipAdvance {
	using State = NoState;

	static std::size_t first(const auto& map, std::size_t /*end*/, State& /*state*/) {
		return SlotmapAccess::occupancy(map)[0];
	}

	static std::size_t next(const auto& map, std::size_t index, std::size_t /*end*/, State& /*state*/) {
		const auto& skipfield = SlotmapAccess::occupancy(map);
		if (skipfield[index] != 0) {
			const auto start = runStart(skipfield, index);
			return start + skipfield[start];
		}
		index++;
		return index + skipfield[index];
	}

	static std::size_t prev(const auto& map, std::size_t index, State& /*state*/) {
		const auto& skipfield = SlotmapAccess::occupancy(map);
		if (skipfield[index] != 0)
			return runStart(skipfield, index) - 1;
		index--;
		return index - skipfield[index];
	}

private:
	// The first slot of the run that holds the free slot `index`: that slot itself, unless the one before is free.
	static std::size_t runStart(const auto& skipfield, std::size_t index) {
		return index > 0 && skipfield[index - 1] != 0 ? index - skipfield[index] + 1 : index;
	}
};

// Finds live slots in the bitset, a word of slots at a time.
struct BitsetAdvance {
	using State = BitsetCursor;

	static std::size_t first(const auto& map, std::size_t end, State& cursor) {
		return SlotmapAccess::occupancy(map).first(cursor, end);
	}

	static std::size_t next(const auto& map, std::size_t /*index*/, std::size_t end, State& cursor) {
		return SlotmapAccess::occupancy(map).next(cursor, end);
	}

	static std::size_t prev(const auto& map, std::size_t index, State& cursor) {
		return SlotmapAccess::occupancy(map).prev(cursor, index);
	}
};

// The advance that uses a slotmap's occupancy policy. Without a policy, iterators check each slot's id.
template<class Occupancy>
struct OccupancyAdvance {
	using type = IdCheckAdvance;
};

template<class Vector>
struct OccupancyAdvance<Skipfield<Vector>> {
	using type = SkipAdvance;
};

template<class Vector>
struct OccupancyAdvance<Bitset<Vector>> {
	using type = BitsetAdvance;
};

// Iterator over the values of a slotmap. Map is the slotmap type, const-qualified for a const iterator. Only the
// index differs between iterators of the same range (the advance policy's state follows from it), so only it is
// compared.
//
// Raw iteration visits every slot, so it is random access: moving n slots is index arithmetic. Iteration that skips
// free slots is bidirectional, because how far the next live slot is depends on the slots in between.
template<class Map, class Advance>
class SlotIterator {
	static constexpr bool RandomAccess = std::is_same_v<Advance, RawAdvance>;

public:
	using reference = decltype(SlotmapAccess::storage(std::declval<Map&>()).value(std::size_t{}));
	using value_type = std::remove_cvref_t<reference>;
	using pointer = std::add_pointer_t<reference>;
	using difference_type = std::ptrdiff_t;
	using iterator_category = std::conditional_t<RandomAccess, std::random_access_iterator_tag, std::bidirectional_iterator_tag>;
	using iterator_concept = iterator_category;

	SlotIterator() = default;

	// A const iterator can be made from a mutable one.
	template<class MutableMap>
		requires(std::is_const_v<Map> && std::is_same_v<const MutableMap, Map>)
	SlotIterator(const SlotIterator<MutableMap, Advance>& other) :
		_map(other._map),
		_index(other._index),
		_end(other._end),
		_state(other._state) {}

	static SlotIterator begin(Map& map) {
		const auto end = SlotmapAccess::top(map);
		SlotIterator it(map, end);
		it._index = Advance::first(map, end, it._state);
		return it;
	}

	static SlotIterator end(Map& map) {
		const auto end = SlotmapAccess::top(map);
		return SlotIterator(map, end);
	}

	reference operator*() const {
		return SlotmapAccess::storage(*_map).value(_index);
	}

	pointer operator->() const {
		return std::addressof(**this);
	}

	SlotIterator& operator++() {
		_index = Advance::next(*_map, _index, _end, _state);
		return *this;
	}

	SlotIterator operator++(int) {
		auto previous = *this;
		++*this;
		return previous;
	}

	SlotIterator& operator--() {
		_index = Advance::prev(*_map, _index, _state);
		return *this;
	}

	SlotIterator operator--(int) {
		auto previous = *this;
		--*this;
		return previous;
	}

	friend bool operator==(const SlotIterator& a, const SlotIterator& b) {
		return a._index == b._index;
	}

	SlotIterator& operator+=(difference_type n)
		requires RandomAccess
	{
		_index = static_cast<std::size_t>(static_cast<difference_type>(_index) + n);
		return *this;
	}

	SlotIterator& operator-=(difference_type n)
		requires RandomAccess
	{
		return *this += -n;
	}

	friend SlotIterator operator+(SlotIterator it, difference_type n)
		requires RandomAccess
	{
		return it += n;
	}

	friend SlotIterator operator+(difference_type n, SlotIterator it)
		requires RandomAccess
	{
		return it += n;
	}

	friend SlotIterator operator-(SlotIterator it, difference_type n)
		requires RandomAccess
	{
		return it -= n;
	}

	friend difference_type operator-(const SlotIterator& a, const SlotIterator& b)
		requires RandomAccess
	{
		return static_cast<difference_type>(a._index) - static_cast<difference_type>(b._index);
	}

	reference operator[](difference_type n) const
		requires RandomAccess
	{
		return *(*this + n);
	}

	friend std::strong_ordering operator<=>(const SlotIterator& a, const SlotIterator& b)
		requires RandomAccess
	{
		return a._index <=> b._index;
	}

	// Slot index the iterator points at.
	std::size_t index() const {
		return _index;
	}

private:
	template<class, class>
	friend class SlotIterator;

	// At end; begin() then moves the iterator to its first slot.
	SlotIterator(Map& map, std::size_t end) :
		_map(&map),
		_index(end),
		_end(end) {}

	Map* _map = nullptr;
	std::size_t _index = 0;
	std::size_t _end = 0;
	SLOTMAP_NO_UNIQUE_ADDRESS typename Advance::State _state{};
};

} // namespace Twig::Container::detail
