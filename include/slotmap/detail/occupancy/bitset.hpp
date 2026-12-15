#pragma once

#include <algorithm>
#include <bit>
#include <concepts>
#include <cstddef>
#include <limits>

namespace Twig::Container::detail {

// One bit per slot, set while the slot is live. Freeing or reusing a slot changes only its bit, where the skipfield
// rewrites the run of free slots around it, and iterators look for the next live slot a whole word at a time.
template<class Vector>
class Bitset {
public:
	using Allocator = typename Vector::allocator_type;
	using Word = typename Vector::value_type;
	static_assert(std::unsigned_integral<Word>);

	explicit Bitset(std::size_t capacity, const Allocator& allocator = Allocator()) :
		_words(wordCount(capacity), allocator) {}

	void clear() {
		std::ranges::fill(_words, Word{ 0 });
	}

	// The slot was freed.
	void skip(std::size_t index) {
		_words[index / WordBits] &= static_cast<Word>(~bit(index));
	}

	// The freed slot was reused.
	void unskip(std::size_t index) {
		_words[index / WordBits] |= bit(index);
	}

	// The slot, past all slots used so far, was taken.
	void append(std::size_t index) {
		unskip(index);
	}

	void grow(std::size_t capacity) {
		_words.resize(wordCount(capacity));
	}

	// The first live slot in [from, end), or end if there is none. Every slot from end on must be free.
	std::size_t next(std::size_t from, std::size_t end) const {
		if (from >= end)
			return end;

		// The word with slot end - 1. The vector's size bounds it too, which shows GCC that the loop below stays
		// within the vector; otherwise, once it has inlined a small slotmap, it warns (-Warray-bounds).
		const auto lastWord = std::min((end - 1) / WordBits, _words.size() - 1);
		auto word = from / WordBits;
		auto bits = static_cast<Word>(_words[word] & (AllOnes << (from % WordBits))); // drop the slots before from
		while (bits == 0) {
			if (word == lastWord)
				return end;
			bits = _words[++word];
		}
		return word * WordBits + static_cast<std::size_t>(std::countr_zero(bits));
	}

	// The last live slot before `before`. There must be one.
	std::size_t prev(std::size_t before) const {
		const auto last = before - 1;
		auto word = last / WordBits;
		auto bits = static_cast<Word>(_words[word] & (AllOnes >> (WordBits - 1 - last % WordBits))); // drop the slots after last
		while (bits == 0)
			bits = _words[--word];
		return word * WordBits + static_cast<std::size_t>(std::bit_width(bits)) - 1;
	}

private:
	static constexpr std::size_t WordBits = std::numeric_limits<Word>::digits;
	static constexpr Word AllOnes = std::numeric_limits<Word>::max();

	static std::size_t wordCount(std::size_t capacity) {
		return (capacity + WordBits - 1) / WordBits;
	}

	static Word bit(std::size_t index) {
		return static_cast<Word>(Word{ 1 } << (index % WordBits));
	}

	Vector _words;
};

} // namespace Twig::Container::detail
