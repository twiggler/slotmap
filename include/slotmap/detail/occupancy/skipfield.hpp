#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>

namespace Twig::Container::detail {

// Jump-counting skipfield: live slots hold 0; a run of n free slots holds n in its first slot and
// 2, 3, ..., n in the following ones, so iterators can jump over a run from either end. One more entry, past the
// last slot, is a sentinel that is never part of a run, so iterators can read the entry after any slot.
template<class Vector>
class Skipfield {
public:
	using Allocator = typename Vector::allocator_type;
	using Index = typename Vector::value_type;
	using const_iterator = typename Vector::const_iterator;

	// The + 1 is the sentinel. Stepping forward from the last slot reads the entry after it.
	explicit Skipfield(typename Vector::size_type capacity, const Allocator& allocator = Allocator()) :
		_data(capacity + 1, allocator) {}

	void clear() {
		std::fill(_data.begin(), _data.end(), 0);
	}

	void skip(Index index) {
		const unsigned char leftBlock = index && _data[index - 1];
		const unsigned char rightBlock = index < _data.size() - 1 && _data[index + 1];

		switch (leftBlock | rightBlock << 1) {
			case 0: // No block to the left nor right
				{
					_data[index] = 1;
					break;
				}
			case 1: // Block to the left; index is a tail node.
				{
					const auto blockStartOffset = _data[index - 1];
					const auto newBlockSize = toIndex(blockStartOffset + 1);
					_data[index] = newBlockSize;
					_data[index - blockStartOffset] = newBlockSize;
					break;
				}
			case 2: // Block to the right; index is a head node.
				{
					const auto blockSize = toIndex(_data[index + 1] + 1);
					createSkipBlock(index, blockSize);
					break;
				}
			case 3: // Block to the left and right.
				{
					const auto blockStartOffset = _data[index - 1];
					const auto combinedBlockSize = toIndex(blockStartOffset + _data[index + 1] + 1);
					_data[index - blockStartOffset] = combinedBlockSize;
					fillSkipBlock(index, combinedBlockSize, toIndex(blockStartOffset + 1));
				}
		}
	}

	void unskip(Index index) {
		const unsigned char leftBlock = index && _data[index - 1];
		const unsigned char rightBlock = index < _data.size() - 1 && _data[index + 1];

		switch (leftBlock | rightBlock << 1) {
			case 0: // No block to the left nor right
				{
					_data[index] = 0;
					break;
				}
			case 1: // Block to the left, index is a tail node.
				{
					const auto leftBlockLength = toIndex(_data[index] - 1);
					_data[index] = 0;
					_data[index - leftBlockLength] = leftBlockLength;
					break;
				}
			case 2: // Block to the right, index is a head node.
				{
					auto blockLength = toIndex(_data[index] - 1);
					_data[index] = 0;
					createSkipBlock(toIndex(index + 1), blockLength);
					break;
				}
			case 3: // Node is within a skip block
				{
					auto x = _data[index];
					auto leftBlockLength = toIndex(x - 1);
					const auto rightBlockLength = toIndex(_data[index - leftBlockLength] - x);
					_data[index - leftBlockLength] = leftBlockLength;
					_data[index] = 0;
					createSkipBlock(toIndex(index + 1), rightBlockLength);
					break;
				}
		}
	}

	// Slots past the ones used so far already hold 0, live.
	void append(Index) {}

	void grow(typename Vector::size_type capacity) {
		_data.resize(capacity + 1);
	}

	const_iterator begin() const {
		return _data.begin();
	}

	const_iterator end() const {
		return _data.end();
	}

	Index operator[](std::size_t index) const {
		return _data[index];
	}

private:
	// Arithmetic on an Index narrower than int yields an int; this converts such results back explicitly, so that
	// compilers warning about narrowing (MSVC at /W4) accept it. Wider Index types pass through unchanged. The
	// values always fit, because run lengths and positions are bounded by the capacity.
	static Index toIndex(std::integral auto value) {
		return static_cast<Index>(value);
	}

	void createSkipBlock(Index index, Index length) {
		_data[index] = length;
		fillSkipBlock(toIndex(index + 1), length);
	}

	void fillSkipBlock(Index index, Index length, Index start = 2) {
		auto i = index;
		auto x = start;

		while (x <= length) {
			_data[i++] = x++;
		}
	}

	Vector _data;
};

} // namespace Twig::Container::detail
