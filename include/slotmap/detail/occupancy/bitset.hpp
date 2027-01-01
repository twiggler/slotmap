#pragma once

#include <algorithm>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace Twig::Container::detail {

// An iterator's position in a bitset. next() takes the following live slot in the word straight from `after`,
// and loads the next words only once `after` runs out.
struct BitsetCursor {
	std::size_t word = 0;    // index of the word that holds the current slot
	std::uint64_t after = 0; // the live slots in that word after the current one
};

// One bit per slot, set while the slot is live. Freeing or reusing a slot changes only its bit, and iterators find
// live slots a whole word at a time.
template<class Vector>
class Bitset {
public:
	using Allocator = typename Vector::allocator_type;
	using Word = typename Vector::value_type;
	static_assert(std::unsigned_integral<Word> && std::numeric_limits<Word>::digits <= 64);

	explicit Bitset(std::size_t capacity, const Allocator& allocator = Allocator()) :
		_words(wordCount(capacity), allocator) {}

	void clear() {
		std::ranges::fill(_words, Word{ 0 });
	}

	// The element in the slot was freed.
	void free(std::size_t index) {
		_words[index / WordBits] &= static_cast<Word>(~bit(index));
	}

	// A freed slot was taken again.
	void reuse(std::size_t index) {
		_words[index / WordBits] |= bit(index);
	}

	// A slot past all slots used so far was taken.
	void append(std::size_t index) {
		_words[index / WordBits] |= bit(index);
	}

	void grow(std::size_t capacity) {
		_words.resize(wordCount(capacity));
	}

	// Moves the cursor to the first live slot and returns the slot's index, or end if there is none. Every slot from
	// end on must be free.
	std::size_t first(BitsetCursor& cursor, std::size_t end) const {
		if (end == 0)
			return end;
		cursor = { .word = 0, .after = ~std::uint64_t{ 0 } };
		return next(cursor, end);
	}

	// Moves the cursor to the next live slot and returns the slot's index, or end if there is none. Slots freed since
	// the cursor last moved are skipped; whether slots taken since then are visited depends on where they are.
	std::size_t next(BitsetCursor& cursor, std::size_t end) const {
		// The vector's size bounds the last word too, which shows GCC that the loop below stays within the vector;
		// otherwise, once it has inlined a small slotmap, it warns (-Warray-bounds).
		const auto lastWord = std::min((end - 1) / WordBits, _words.size() - 1);
		auto bits = static_cast<Word>(_words[cursor.word] & cursor.after);
		while (bits == 0) {
			if (cursor.word == lastWord)
				return end;
			bits = _words[++cursor.word];
		}
		cursor.after = static_cast<Word>(bits & (bits - 1)); // drop the slot found
		return cursor.word * WordBits + static_cast<std::size_t>(std::countr_zero(bits));
	}

	// Moves the cursor to the last live slot before `before` and returns the slot's index. There must be one.
	std::size_t prev(BitsetCursor& cursor, std::size_t before) const {
		const auto last = before - 1;
		cursor.word = last / WordBits;
		auto bits = static_cast<Word>(_words[cursor.word] & (AllOnes >> (WordBits - 1 - last % WordBits))); // up to last
		while (bits == 0)
			bits = _words[--cursor.word];

		const auto offset = static_cast<std::size_t>(std::bit_width(bits)) - 1;
		cursor.after = static_cast<Word>(_words[cursor.word] & ((AllOnes << offset) << 1)); // after offset
		return cursor.word * WordBits + offset;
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
