#pragma once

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

// Advance policies decide which slots in [0, top) an iterator visits.

// Visits every slot, including free ones.
struct RawAdvance {
	static std::size_t first(const auto& /*map*/, std::size_t /*end*/) {
		return 0;
	}

	static std::size_t next(const auto& /*map*/, std::size_t index, std::size_t /*end*/) {
		return index + 1;
	}

	static std::size_t prev(const auto& /*map*/, std::size_t index) {
		return index - 1;
	}
};

// Visits slots whose stored id is valid, checking each slot.
struct IdCheckAdvance {
	static bool live(const auto& map, std::size_t index) {
		return SlotmapAccess::storage(map).id(index).valid();
	}

	static std::size_t first(const auto& map, std::size_t end) {
		std::size_t index = 0;
		while (index < end && !live(map, index))
			index++;
		return index;
	}

	static std::size_t next(const auto& map, std::size_t index, std::size_t end) {
		do
			index++;
		while (index < end && !live(map, index));
		return index;
	}

	static std::size_t prev(const auto& map, std::size_t index) {
		do
			index--;
		while (!live(map, index));
		return index;
	}
};

// Jumps over runs of free slots using the skipfield, where both ends of a run hold its length.
// The skipfield has a sentinel entry at index top, which is never part of a run.
struct SkipAdvance {
	static std::size_t first(const auto& map, std::size_t /*end*/) {
		return SlotmapAccess::occupancy(map)[0];
	}

	static std::size_t next(const auto& map, std::size_t index, std::size_t /*end*/) {
		index++;
		return index + SlotmapAccess::occupancy(map)[index];
	}

	static std::size_t prev(const auto& map, std::size_t index) {
		index--;
		return index - SlotmapAccess::occupancy(map)[index];
	}
};

// Finds live slots in the bitset, a word of slots at a time.
struct BitsetAdvance {
	static std::size_t first(const auto& map, std::size_t end) {
		return SlotmapAccess::occupancy(map).next(0, end);
	}

	static std::size_t next(const auto& map, std::size_t index, std::size_t end) {
		return SlotmapAccess::occupancy(map).next(index + 1, end);
	}

	static std::size_t prev(const auto& map, std::size_t index) {
		return SlotmapAccess::occupancy(map).prev(index);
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
// index differs between iterators of the same range, so only it is compared.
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
		_end(other._end) {}

	static SlotIterator begin(Map& map) {
		const auto end = SlotmapAccess::top(map);
		return SlotIterator(map, Advance::first(map, end), end);
	}

	static SlotIterator end(Map& map) {
		const auto end = SlotmapAccess::top(map);
		return SlotIterator(map, end, end);
	}

	reference operator*() const {
		return SlotmapAccess::storage(*_map).value(_index);
	}

	pointer operator->() const {
		return std::addressof(**this);
	}

	SlotIterator& operator++() {
		_index = Advance::next(*_map, _index, _end);
		return *this;
	}

	SlotIterator operator++(int) {
		auto previous = *this;
		++*this;
		return previous;
	}

	SlotIterator& operator--() {
		_index = Advance::prev(*_map, _index);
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

	SlotIterator(Map& map, std::size_t index, std::size_t end) :
		_map(&map),
		_index(index),
		_end(end) {}

	Map* _map = nullptr;
	std::size_t _index = 0;
	std::size_t _end = 0;
};

} // namespace Twig::Container::detail
