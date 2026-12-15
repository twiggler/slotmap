# Contributing

## Building and testing
Builds use CMake presets. `cmake --workflow --preset <name>` configures, builds and tests in Debug and Release.

| Preset         | Toolchain                                                   |
|----------------|-------------------------------------------------------------|
| `gcc`          | GCC                                                         |
| `clang`        | Clang with libstdc++                                        |
| `clang-libcxx` | Clang with libc++                                           |
| `msvc`         | MSVC (Windows)                                              |
| `asan`         | Clang with AddressSanitizer and UndefinedBehaviorSanitizer  |
| `tidy`         | Clang with clang-tidy, benchmarks included (build only)     |
| `bench-gcc`    | GCC, benchmarks only (Release)                              |
| `bench-clang`  | Clang with libstdc++, benchmarks only (Release)             |

Visual Studio, VS Code (CMake Tools) and CLion pick up the presets directly.

Randomized tests use a fixed seed. Set `SLOTMAP_TEST_SEED` to replay a failure or to try other sequences.

## Benchmarks
The benchmarks in `bench/` use [Google Benchmark](https://github.com/google/benchmark). The `bench-gcc` and
`bench-clang` workflows build them and run each one once, as a smoke test. To measure, run the executable:
```sh
cmake --workflow --preset bench-gcc
build/bench-gcc/bench/Release/slotmap_benchmarks --benchmark_repetitions=5 --benchmark_report_aggregates_only=true
```
`--benchmark_filter=<regex>` selects benchmarks, for example `iterate/particle`. [docs/benchmarks.md](docs/benchmarks.md)
describes the benchmarks and records results.

## Dev container
The [dev container](.devcontainer) has every toolchain the presets need, so nothing has to be installed on the host.

- **VS Code:** "Dev Containers: Reopen in Container". With podman, set the user setting `"dev.containers.dockerPath": "podman"`.
- **Command line:**
  ```sh
  podman build --target toolchain -t slotmap-dev .devcontainer
  podman run --rm --userns=keep-id -v "$PWD":"$PWD":z -w "$PWD" slotmap-dev cmake --workflow --preset gcc
  ```

[.devcontainer/README.md](.devcontainer/README.md) describes what the container contains and how it works with Claude Code.

## Style
Formatting follows `.clang-format` and is checked in CI. `.clang-tidy` is the linter; run it with the `tidy` preset.
Formatting-only commits are listed in `.git-blame-ignore-revs`, so `git blame` skips them
(`git config blame.ignoreRevsFile .git-blame-ignore-revs`).

## Continuous integration
CI runs the newest GCC and Clang, the sanitizers, clang-tidy, clang-format and the benchmarks' smoke test in the dev
container's toolchain stage, and GCC 14 and Clang 18 (the oldest supported compilers), Apple Clang and MSVC on
GitHub's runners.

The actions the workflow uses are locked to exact commits in `.github/workflows/actions.lock`, which CI verifies.
After changing any `uses:`, regenerate it with [gh-actions-lock](https://github.com/github/gh-actions-lock)
(`gh extension install github/gh-actions-lock`, then `gh actions-lock`) and commit it.
[zizmor](https://docs.zizmor.sh) checks the workflows in CI. Dependabot proposes monthly updates for the actions and the
dev container's base image, skipping releases younger than a week.
