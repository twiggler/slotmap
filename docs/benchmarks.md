# Benchmarks

How fast a slotmap iterates and allocates, depending on how it skips free slots. The benchmarks are in
[bench/](../bench); [CONTRIBUTING.md](../CONTRIBUTING.md#benchmarks) explains how to run them.

## Summary

- **The bitset is the fastest way to skip free slots in almost every case**, and keeps allocation and deallocation
  constant time, at one bit per slot. Up to 2^14 slots it stays within 0.1–0.6 ns per live particle of the lower bound
  (a vector of only the live elements), whatever the pattern of free slots.
- **In these patterns, the skipfield is never more than 3% faster than the bitset**, and often much slower. It is
  the slowest filter when the slotmap is full, its frees and pushes cost the most, and it takes 16 or 32 bits per
  slot. It wins only in far sparser slotmaps (see the notes).
- **Checking each slot's id** needs no extra memory and allocates fastest. With GCC it iterates a full slotmap fastest.
  With unpredictable holes in a large slotmap, though, its branch mispredicts and it falls to 5–6 ns per live particle,
  five times the bitset.
- **Raw iteration** (every slot, including free ones) pays off only for a full slotmap of elements with a light update.
  Every free slot costs as much as a live one, so with half the slots live each live element costs twice as much, and
  with a tenth live about ten times as much.

Updating particles, ns per live element (GCC / Clang):

| pattern       | slots | raw         | idcheck     | skipfield   | bitset      | packed      |
|---------------|------:|------------:|------------:|------------:|------------:|------------:|
| full          |  2^14 | 0.75 / 0.45 | 0.64 / 0.88 | 1.37 / 1.57 | 0.85 / 0.85 | 0.69 / 0.43 |
| random-50%    |  2^14 | 1.48 / 0.91 | 1.36 / 1.36 | 1.42 / 1.63 | 0.84 / 0.86 | 0.69 / 0.43 |
| random-50%    |  2^20 | 1.58 / 1.06 | 5.43 / 6.03 | 1.68 / 1.96 | 1.05 / 1.14 | 0.71 / 0.46 |
| clustered-50% |  2^20 | 1.55 / 1.02 | 1.29 / 1.36 | 1.71 / 1.91 | 1.17 / 1.19 | 0.70 / 0.45 |
| sparse-10%    |  2^14 | 7.44 / 4.55 | 4.45 / 3.79 | 1.60 / 1.73 | 0.97 / 1.00 | 0.70 / 0.43 |
| sparse-10%    |  2^20 | 7.62 / 5.10 | 8.13 / 8.97 | 1.97 / 2.24 | 1.77 / 1.59 | 0.70 / 0.46 |

Freeing a random element and pushing a new one into its slot, ns per free + push (GCC / Clang):

| pattern    | slots | idcheck     | skipfield   | bitset      |
|------------|------:|------------:|------------:|------------:|
| random-50% |  2^14 | 8.24 / 3.40 | 9.98 / 14.7 | 8.52 / 4.93 |
| random-50% |  2^20 | 8.49 / 5.54 | 17.4 / 22.3 | 9.12 / 8.27 |
| sparse-10% |  2^20 | 8.34 / 5.11 | 24.1 / 24.6 | 8.81 / 7.69 |

With the heavier update of a 64-byte body, the update dominates. With half the slots live or more, the filters stay
within 12% of each other up to 2^14 slots. With a tenth live, checking ids costs 1.1–2.1 times as much as the
skipfield or bitset, which stay level with each other. Raw iteration still pays for every free slot.

## What is measured

Ways to visit the live elements:

| variant       | how                                                                                              |
|---------------|--------------------------------------------------------------------------------------------------|
| `raw`         | the slotmap's own iterators: every slot up to the last one used; free slots hold stale elements, which are updated too |
| `idcheck`     | `make_filtered` without an occupancy structure: checks the id stored next to each element         |
| `idcheck-soa` | the same, with ids and elements in separate arrays (`SlotmapFlags::SEGREGATE`)                    |
| `skipfield`   | `make_filtered` with `SlotmapFlags::SKIPFIELD`: jumps over runs of free slots                      |
| `bitset`      | `make_filtered` with `SlotmapFlags::BITSET` (experimental): one bit per slot, scanned a word at a time |
| `packed`      | a `std::vector` of only the live elements: the lower bound for any way of skipping free slots      |

- **Elements:** a 24-byte particle that moves along its velocity, and a 64-byte body that also integrates its
  velocity and spin and renormalizes its orientation.
- **Patterns:**
  - `full`;
  - `random-50%`, each slot live with probability 1/2;
  - `clustered-50%`, runs of 1 to 128 live slots alternating with runs of 1 to 128 free ones;
  - `sparse-10%`, each slot live with probability 1/10: what is left after a spike.
- **Sizes:** 2^10, 2^14 and 2^20 slots. A slotmap of particles then takes 28 KB, 448 KB and 28 MB: about the L1 data
  cache of one core of the test machine, half its L2, and about its shared L3. A slotmap of bodies takes 2.4 times as
  much.
- **churn:** frees a random live element and pushes a new one, which takes the slot just freed, so the pattern stays
  the same. **fill-clear:** pushes an element into every slot of an empty slotmap, then clears it.

Times are per live element (per free + push for churn), the median of 5 repetitions.

Memory per slot, beyond the element and its id: nothing for `idcheck`; for `skipfield`, one entry of the id's index
type (2 bytes with the default 32-bit ids, 4 bytes for the 24-bit indices used here); for `bitset`, one bit.

## Setup

| | |
|---|---|
| CPU | AMD Ryzen 7 7700X (Zen 4), 8 cores; 32 KiB L1d and 1 MiB L2 per core, 32 MiB L3 |
| OS | Linux 7.3 (Fedora 45), benchmarks run in the Fedora 44 dev container |
| Compilers | GCC 16.2.1; Clang 22.1.8 with libstdc++ 16 |
| Flags | CMake Release: `-O3 -DNDEBUG`, no `-march` |
| Run | `taskset -c 6 slotmap_benchmarks --benchmark_repetitions=5 --benchmark_report_aggregates_only=true` |

The CPU ran with its default frequency scaling and boost. Of the 180 benchmarks, 3 per compiler varied by more than
5% across repetitions, all of them bodies at 2^20 slots and a tenth live.

## Notes

- **The CPU learns small patterns of free slots.** Every iteration of a benchmark visits the same pattern. Up to 2^14
  slots the CPU's branch predictor learns it, so checking ids looks better than it would with patterns that change.
  At 2^20 slots it cannot learn the pattern.
- **GCC's churn times include a stall common to all three variants.** GCC writes an id's index and generation fields
  with two separate stores, and the next read of the whole id cannot be forwarded from them. Clang writes the id at
  once, so its churn times show the differences between the variants more clearly.
- **The bitset iterator keeps its position within the current word.** A first version recomputed it from the slot
  index at every step, so each step waited for a load whose address came from the step before. It took 1.8–2.1 ns
  per live particle at 2^14 slots, slower than the skipfield.
- **Very sparse slotmaps favor the skipfield.** It jumps over a run of free slots at once, where the bitset reads
  one word per 64 slots. A quick check outside these benchmarks, with 2^20 slots of particles, put the break-even at
  about 0.1% live; at 0.01% live the skipfield was about ten times as fast per live element. The bitset's extra cost
  is bounded by its size, though: under 4 µs per pass over 2^20 slots.
- **A packed vector is a lower bound, not an alternative.** Keeping elements packed moves them when others are
  freed, so lookups need another indirection, and references to elements do not stay valid.

## Full results

<details>
<summary>GCC 16.2</summary>

Updating particles, ns per live element:

| pattern | slots | raw | idcheck | idcheck-soa | skipfield | bitset | packed |
|---|---:|---:|---:|---:|---:|---:|---:|
| full | 2^10 | 0.73 | 0.62 | 0.78 | 1.30 | 0.82 | 0.69 |
| full | 2^14 | 0.75 | 0.64 | 0.80 | 1.37 | 0.85 | 0.69 |
| full | 2^20 | 0.77 | 0.69 | 0.86 | 1.43 | 0.87 | 0.71 |
| random-50% | 2^10 | 1.46 | 1.30 | 1.71 | 1.28 | 0.82 | 0.69 |
| random-50% | 2^14 | 1.48 | 1.36 | 1.73 | 1.42 | 0.84 | 0.69 |
| random-50% | 2^20 | 1.58 | 5.43 | 5.33 | 1.68 | 1.05 | 0.71 |
| clustered-50% | 2^10 | 1.52 | 1.06 | 1.38 | 1.27 | 0.82 | 0.69 |
| clustered-50% | 2^14 | 1.51 | 1.07 | 1.38 | 1.38 | 0.83 | 0.69 |
| clustered-50% | 2^20 | 1.55 | 1.29 | 1.71 | 1.71 | 1.17 | 0.70 |
| sparse-10% | 2^10 | 9.12 | 5.26 | 7.51 | 1.20 | 0.85 | 0.69 |
| sparse-10% | 2^14 | 7.44 | 4.45 | 5.95 | 1.60 | 0.97 | 0.70 |
| sparse-10% | 2^20 | 7.62 | 8.13 | 10.3 | 1.97 | 1.77 | 0.70 |

Updating bodys, ns per live element:

| pattern | slots | raw | idcheck | idcheck-soa | skipfield | bitset | packed |
|---|---:|---:|---:|---:|---:|---:|---:|
| full | 2^10 | 4.27 | 4.36 | 4.30 | 4.39 | 4.41 | 4.26 |
| full | 2^14 | 4.40 | 4.39 | 4.37 | 4.45 | 4.39 | 4.28 |
| full | 2^20 | 4.31 | 4.38 | 4.56 | 4.38 | 4.37 | 4.32 |
| random-50% | 2^10 | 8.66 | 4.38 | 4.35 | 4.52 | 4.40 | 4.25 |
| random-50% | 2^14 | 8.70 | 4.41 | 4.41 | 4.51 | 4.46 | 4.27 |
| random-50% | 2^20 | 8.59 | 7.17 | 7.22 | 7.81 | 7.01 | 4.30 |
| clustered-50% | 2^10 | 9.00 | 4.86 | 4.71 | 4.41 | 4.36 | 4.25 |
| clustered-50% | 2^14 | 8.84 | 4.94 | 4.73 | 4.45 | 4.41 | 4.30 |
| clustered-50% | 2^20 | 8.80 | 5.42 | 8.13 | 7.98 | 7.73 | 4.43 |
| sparse-10% | 2^10 | 54.8 | 8.92 | 6.72 | 4.30 | 4.31 | 4.32 |
| sparse-10% | 2^14 | 44.5 | 8.44 | 6.76 | 4.97 | 4.93 | 4.29 |
| sparse-10% | 2^20 | 43.1 | 14.5 | 17.6 | 9.88 | 10.0 | 4.33 |

Freeing and pushing (churn), ns per free + push:

| pattern | slots | idcheck | skipfield | bitset |
|---|---:|---:|---:|---:|
| random-50% | 2^10 | 8.18 | 9.68 | 8.37 |
| random-50% | 2^14 | 8.24 | 9.98 | 8.52 |
| random-50% | 2^20 | 8.49 | 17.4 | 9.12 |
| clustered-50% | 2^10 | 8.16 | 9.38 | 8.33 |
| clustered-50% | 2^14 | 8.22 | 10.3 | 8.53 |
| clustered-50% | 2^20 | 8.47 | 15.6 | 9.14 |
| sparse-10% | 2^10 | 8.19 | 12.9 | 8.39 |
| sparse-10% | 2^14 | 8.17 | 13.0 | 8.43 |
| sparse-10% | 2^20 | 8.34 | 24.1 | 8.81 |

Filling and clearing (fill-clear), ns per element:

| slots | idcheck | skipfield | bitset |
|---:|---:|---:|---:|
| 2^10 | 1.70 | 1.73 | 1.88 |
| 2^14 | 1.71 | 1.74 | 1.89 |
| 2^20 | 1.86 | 1.95 | 2.02 |

</details>

<details>
<summary>Clang 22.1</summary>

Updating particles, ns per live element:

| pattern | slots | raw | idcheck | idcheck-soa | skipfield | bitset | packed |
|---|---:|---:|---:|---:|---:|---:|---:|
| full | 2^10 | 0.45 | 0.88 | 0.82 | 1.49 | 0.78 | 0.40 |
| full | 2^14 | 0.45 | 0.88 | 0.82 | 1.57 | 0.85 | 0.43 |
| full | 2^20 | 0.52 | 0.91 | 0.87 | 1.66 | 0.86 | 0.48 |
| random-50% | 2^10 | 0.89 | 1.26 | 1.27 | 1.52 | 0.78 | 0.40 |
| random-50% | 2^14 | 0.91 | 1.36 | 1.36 | 1.63 | 0.86 | 0.43 |
| random-50% | 2^20 | 1.06 | 6.03 | 5.87 | 1.96 | 1.14 | 0.46 |
| clustered-50% | 2^10 | 0.93 | 1.19 | 1.03 | 1.45 | 0.78 | 0.41 |
| clustered-50% | 2^14 | 0.94 | 1.23 | 1.04 | 1.56 | 0.84 | 0.43 |
| clustered-50% | 2^20 | 1.02 | 1.36 | 1.45 | 1.91 | 1.19 | 0.45 |
| sparse-10% | 2^10 | 5.58 | 4.39 | 3.33 | 1.39 | 0.78 | 0.40 |
| sparse-10% | 2^14 | 4.55 | 3.79 | 2.97 | 1.73 | 1.00 | 0.43 |
| sparse-10% | 2^20 | 5.10 | 8.97 | 8.52 | 2.24 | 1.59 | 0.46 |

Updating bodys, ns per live element:

| pattern | slots | raw | idcheck | idcheck-soa | skipfield | bitset | packed |
|---|---:|---:|---:|---:|---:|---:|---:|
| full | 2^10 | 4.37 | 4.40 | 4.49 | 4.52 | 4.57 | 3.83 |
| full | 2^14 | 4.37 | 4.43 | 4.49 | 4.52 | 4.61 | 3.86 |
| full | 2^20 | 4.38 | 4.43 | 4.64 | 4.52 | 4.60 | 3.85 |
| random-50% | 2^10 | 8.69 | 4.46 | 4.51 | 4.56 | 4.63 | 3.85 |
| random-50% | 2^14 | 8.88 | 4.64 | 4.81 | 4.73 | 4.78 | 3.75 |
| random-50% | 2^20 | 8.88 | 8.10 | 8.14 | 7.69 | 7.05 | 3.83 |
| clustered-50% | 2^10 | 9.12 | 4.76 | 4.86 | 4.56 | 4.59 | 3.77 |
| clustered-50% | 2^14 | 8.98 | 4.91 | 4.88 | 4.56 | 4.61 | 3.73 |
| clustered-50% | 2^20 | 8.77 | 5.38 | 8.20 | 7.87 | 7.79 | 3.84 |
| sparse-10% | 2^10 | 54.8 | 7.22 | 7.01 | 4.55 | 4.54 | 3.95 |
| sparse-10% | 2^14 | 44.6 | 7.47 | 6.78 | 5.08 | 5.23 | 3.80 |
| sparse-10% | 2^20 | 44.7 | 14.4 | 20.8 | 13.0 | 9.52 | 3.75 |

Freeing and pushing (churn), ns per free + push:

| pattern | slots | idcheck | skipfield | bitset |
|---|---:|---:|---:|---:|
| random-50% | 2^10 | 2.68 | 12.4 | 4.11 |
| random-50% | 2^14 | 3.40 | 14.7 | 4.93 |
| random-50% | 2^20 | 5.54 | 22.3 | 8.27 |
| clustered-50% | 2^10 | 2.65 | 5.85 | 4.06 |
| clustered-50% | 2^14 | 3.26 | 6.87 | 4.97 |
| clustered-50% | 2^20 | 5.53 | 13.2 | 8.61 |
| sparse-10% | 2^10 | 2.65 | 11.0 | 4.06 |
| sparse-10% | 2^14 | 2.97 | 12.7 | 4.42 |
| sparse-10% | 2^20 | 5.11 | 24.6 | 7.69 |

Filling and clearing (fill-clear), ns per element:

| slots | idcheck | skipfield | bitset |
|---:|---:|---:|---:|
| 2^10 | 1.80 | 1.93 | 2.06 |
| 2^14 | 1.82 | 1.93 | 2.05 |
| 2^20 | 2.00 | 2.26 | 2.27 |

</details>

