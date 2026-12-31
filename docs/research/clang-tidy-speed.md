# How C++ projects keep clang-tidy fast

Research for [#173](https://github.com/almeidajr/ProcessScope/issues/173), done on 31 December 2026 with the clang-tidy 22.1.3 that ships with Visual Studio 18 Insiders. LLVM source links point at that version.

## Short answer

1. **The large test files are probably slow because of one group of checks, `clang-analyzer-*`.** The analyzer walks through every possible path of each `TEST` body and follows calls into GoogleTest and the standard library. On a small made-up GoogleTest file it took 39.7 s, and all other checks together took 1.7 s. LLVM has had an [open issue about this pattern](https://github.com/llvm/llvm-project/issues/59747) since 2022.
2. **The analyzer can be given a smaller budget without turning any check off.** On made-up files, one setting for tests made it 2.6 times faster and another 11 times faster. The first lost none of the bugs we planted, the second lost one.
3. **Run one clang-tidy process per file, as many at once as the PC allows, largest files first.** Visual Studio does not ship LLVM's script for this, but PowerShell 7 can do it.
4. **For the quick check, analyze whole changed files plus the files that include a changed header.** Checking only changed lines saves no time and misses findings.
5. **Precompiled headers are not worth trying.** Reading the headers took about 1 s per file. A cache helps repeat runs, but not the first run or a run after a widely used header changed.

None of the timings here come from ProcessScope's own files. [#175](https://github.com/almeidajr/ProcessScope/issues/175) should confirm points 1 and 2 on `main_window_test.cpp` before anyone relies on them.

In the sections below, **Documented** means a source says it, **Tested** means we ran it on a made-up file, and **Inference** means we concluded it.

## Why GoogleTest files are slow

**Documented**

- The analyzer explores paths through a function until it hits a budget. The main budget is `max-nodes`, 225,000 steps for each function it starts from ([source](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang/include/clang/StaticAnalyzer/Core/AnalyzerOptions.def#L487-L491)).
- `EXPECT_*` and `ASSERT_*` expand into an `if` with several constructor calls ([source](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang/lib/StaticAnalyzer/Checkers/GTestChecker.cpp)).
- In [llvm-project#59747](https://github.com/llvm/llvm-project/issues/59747), one GoogleTest file takes almost 6 minutes. Nearly all of it is path exploration, at about 4 to 5 s for each test body. An analyzer maintainer says 2 to 3 times the compile time is typical. The issue is still open.
- In [llvm-project#227329](https://github.com/llvm/llvm-project/issues/227329) (September 2026, open), 50 lines of `std::ostream` output take about 90 s on Windows with clang-tidy 23. A clang-tidy maintainer reproduced it and traced it to the analyzer. GoogleTest [builds its failure messages with streams](https://github.com/google/googletest/blob/main/googletest/include/gtest/gtest-message.h).
- Since version 22, ordinary checks skip code in system headers, "greatly improving performance" ([release notes](https://releases.llvm.org/22.1.0/tools/clang/tools/extra/docs/ReleaseNotes.html)). Code expanded from a macro counts as part of the file that uses the macro ([source](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang/lib/Basic/SourceManager.cpp#L1386-L1389)), so expanded assertions are still checked.

**Tested** on made-up files with the project's GoogleTest package. Each run is one process, measured once:

| File | Header reading and one trivial check | All checks except the analyzer | Analyzer only |
| --- | ---: | ---: | ---: |
| 20 tests with 5 `EXPECT_EQ` each | 1.3 s | 1.7 s | 39.7 s |
| 80 tests with 5 `EXPECT_EQ` each | not timed | 1.9 s | stopped at 100 s |
| 1 test with 100 `EXPECT_EQ` | not timed | 1.2 s | 2.4 s |

The cost follows the number of tests, not the number of assertions: five tests took 10.3 s with one `EXPECT_EQ` each and 10.3 s with five each. Five tests without assertions took 0.8 s.

**Inference:** one assertion is enough to use up the budget of a test body, so each `TEST` costs about the same, about 2 s on this PC. `main_window_test.cpp` has 76 `TEST*` macros and `monitoring_view_test.cpp` has 101, far more than any other test file, which fits their being the slowest.

## Making the analyzer cheaper

The analyzer options below can go in `.clang-tidy`. A `tests/.clang-tidy` with `InheritParentConfig: true` would limit them to tests ([documentation](https://clang.llvm.org/extra/clang-tidy/)).

```yaml
InheritParentConfig: true
ExtraArgs: ['-Xclang', '-analyzer-config', '-Xclang', 'max-nodes=75000']
```

**Tested** on 5 tests with 5 `EXPECT_EQ` each, and on a second file with 10 planted bugs. The default settings find 6 of the 10.

| Setting | Time | Planted bugs still found |
| --- | ---: | --- |
| Default | 10.2 s | 6 |
| `max-nodes=75000` | 3.9 s | 6 |
| `max-nodes=10000` | 1.1 s | 6 |
| `c++-stdlib-inlining=false` (do not follow calls into the standard library) | 0.9 s | 5, lost a use of memory freed by `unique_ptr::reset` |
| `mode=shallow` | 0.9 s | 5, lost an uninitialized value |

- Ten planted bugs are a small sample. A smaller budget can lose deeper bugs, so this is a trade and not a free win.
- An analyzer maintainer suggests `mode=shallow` as the workaround and advises against changing single budgets, because the results can be hard to predict ([comment in #59747](https://github.com/llvm/llvm-project/issues/59747)).
- **Do not set these through `CheckOptions`.** The documented form `clang-analyzer-<option>` is applied after the options have been read ([clang-tidy source](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang-tools-extra/clang-tidy/ClangTidy.cpp#L363-L374), [parser](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang/lib/Frontend/CompilerInvocation.cpp#L1156-L1244)). In our test, `max-nodes: 100` set that way changed nothing. `ExtraArgs` worked.
- Turning off single `clang-analyzer-*` checks saves less than expected. The `core` checks always run when any analyzer check is on ([source](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang-tools-extra/clang-tidy/ClangTidy.cpp#L393-L411)), and alone they took 26.5 s of the 39.7 s.

## Finding the slow checks

- `--enable-check-profile` prints the time for each ordinary check. **It leaves out the analyzer.** Only the ordinary checks are given a timer ([source](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang-tools-extra/clang-tidy/ClangTidy.cpp#L434-L483)), and our analyzer-only runs printed no profile at all.
- To measure the analyzer, time a run with `--checks=-clang-analyzer-*` and compare it with a full run. `--extra-arg=-Xclang --extra-arg=-analyzer-display-progress` prints the time for each function. An analyzer maintainer recommends that flag in #59747, and it works in clang-tidy 22.1.3.
- Ordinary checks with reported speed problems:

| Check | Evidence |
| --- | --- |
| `misc-const-correctness` | Adds 67% to parsing time in [clangd's list](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang-tools-extra/clangd/TidyFastChecks.inc), the highest. LLVM, PyTorch and ClickHouse turn it off. Took half the time on a 1,000-line test file in versions 16 and 17, [fixed since](https://github.com/llvm/llvm-project/issues/71786). |
| `altera-id-dependent-backward-branch`, `readability-container-size-empty`, `misc-header-include-cycle` | The other three checks clangd calls slow, at 10% to 13% each. |
| `bugprone-exception-escape` | [Open issue from September 2026](https://github.com/llvm/llvm-project/issues/224308): 25 minutes on one very large file, about 100 s without it. |
| `bugprone-unchecked-optional-access` | [Very slow in LLVM builds with assertions](https://github.com/llvm/llvm-project/issues/205713). clangd [turns it off](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang-tools-extra/clangd/TidyProvider.cpp#L222-L225) because it may hang on incomplete code. |

- **Checks that run twice.** With `Checks: '*'`, this project turns on 86 checks that are [listed as aliases](https://clang.llvm.org/extra/clang-tidy/checks/list.html) of another check that is also on. clang-tidy runs both and [removes duplicate messages afterwards](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang-tools-extra/clang-tidy/ClangTidyDiagnosticConsumer.cpp#L789). Turning an alias off loses nothing only if its options match. Some `cert-*` aliases [have their own defaults](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang-tools-extra/clang-tidy/cert/CERTTidyModule.cpp#L345-L360). On our test files the gain would be well under a second.
- **A newer version helps a little.** Version 23 [removed the `hicpp-*` group](https://releases.llvm.org/23.1.0/tools/clang/tools/extra/docs/ReleaseNotes.html) and made several checks faster, for example [`modernize-use-nullptr`](https://github.com/llvm/llvm-project/pull/178829) and [`readability-container-contains`](https://github.com/llvm/llvm-project/pull/175121). We found no fix for the GoogleTest slowdown in it.

## Running files in parallel

- One clang-tidy process handles its files [one after another](https://clang.llvm.org/extra/clang-tidy/#running-clang-tidy-in-parallel). LLVM's answer is `run-clang-tidy.py`, which starts one process per file and uses all hardware threads by default since version 22.
- Visual Studio's LLVM folder contains `clang-tidy.exe` and no Python scripts. We searched the whole Visual Studio installation. The script needs Python and is not tied to Linux.
- `ForEach-Object -Parallel -ThrottleLimit 16` does the same in [PowerShell 7](https://learn.microsoft.com/powershell/module/microsoft.powershell.core/foreach-object), which `Invoke-ClangTidy.ps1` already requires. **Inference:** this is the smallest change here.
- The LLVM script holds its files in a [Python set](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.3/clang-tools-extra/clang-tidy/tool/run-clang-tidy.py#L677), so the order is [arbitrary](https://github.com/llvm/llvm-project/issues/73357). **Inference:** with two very slow files, starting the largest first avoids waiting for one that started last.
- Electron warns that clang-tidy [uses a lot of memory](https://github.com/electron/electron/blob/main/docs/development/clang-tidy.md) and defaults to one job locally. Watch memory with 16 processes.
- **Splitting the large files** lets their tests run at the same time. It does not reduce the total work, because the cost is per test, and each new file adds about 1 s for headers (inference from the tests above).

## Checking only what changed

- **Changed lines only.** LLVM's `clang-tidy-diff.py` still analyzes the whole file and then hides other lines, "so this does not improve performance". The documentation lists what it misses: findings reported on an unchanged line, and findings in files that include a changed header ([documentation](https://clang.llvm.org/extra/clang-tidy/#running-clang-tidy-on-diff)).
- **Changed files.** This does save time. A header has no entry of its own in the compile list, so a change to a header needs the files that include it.
- How others handle a changed header:
  - DuckDB [follows `#include` lines backwards](https://github.com/duckdb/duckdb/blob/main/scripts/run-clang-tidy.py) to every affected file, and checks everything when `.clang-tidy` or a CMake file changes.
  - ClickHouse [checks the matching `.cpp`, or up to three files that include the header](https://github.com/ClickHouse/ClickHouse/blob/master/ci/jobs/scripts/clang_tidy_changed_files.py), and relies on the full run for the rest.
- **Inference:** Ninja already records which headers each file uses. A quick check could read that instead of parsing `#include` lines.

## Keeping results between runs

- **Ninja steps.** Electron [generates one Ninja step per file](https://github.com/electron/electron/blob/main/script/gen-clang-tidy-ninja.py), so unchanged files are skipped and header changes are noticed. It handles `clang-cl` commands, and runs them on Linux.
- **CMake.** [`CMAKE_CXX_CLANG_TIDY`](https://cmake.org/cmake/help/latest/prop_tgt/LANG_CLANG_TIDY.html) runs clang-tidy with each compile. **Inference:** unchanged files are skipped, but every normal build becomes slower.
- **ctcache.** [This tool](https://github.com/matus-chochlik/ctcache) remembers clean results by a hash of the preprocessed source and settings. It is maintained, ClickHouse supports it, and its [code handles `cl.exe` and `clang-cl.exe`](https://github.com/matus-chochlik/ctcache/blob/main/src/ctcache/clang_tidy_cache.py). It needs Python. Comments are left out of the hash unless `CTCACHE_KEEP_COMMENTS` is set, so by default a removed `NOLINT` could go unnoticed (inference).
- LLVM has no built-in cache. [The request](https://github.com/llvm/llvm-project/issues/64615) is open.
- **Precompiled headers.** A report that clang-tidy [fails with MSVC precompiled headers](https://github.com/llvm/llvm-project/issues/62451) was closed as not planned. PrismLauncher [turns them off for clang-tidy](https://github.com/PrismLauncher/PrismLauncher/blob/develop/.github/workflows/clang-tidy.yml). At about 1 s per file there is little to gain.

## What established projects run

| Project | Pull requests | Main branch | Tests |
| --- | --- | --- | --- |
| [LLVM](https://github.com/llvm/llvm-project/blob/main/.github/workflows/pr-code-lint.yml) | Changed lines, only for clang-tidy's own folder | Not found | Configured without tests |
| [Chromium](https://chromium.googlesource.com/chromium/src/+/main/docs/clang_tidy.md) | Review comments on changed lines, Linux builds only | Not a goal: "making Chromium clang-tidy clean is an explicit non-goal" | Not confirmed |
| [ClickHouse](https://github.com/ClickHouse/ClickHouse/blob/master/ci/defs/job_configs.py) | Full run in 4 parallel jobs, which takes hours. Changed files only in the merge queue | Full run | Not confirmed |
| [DuckDB](https://github.com/duckdb/duckdb/blob/main/.github/workflows/Main.yml) | Changed files and the files that include them | Not found in this workflow | Not confirmed |
| [PyTorch](https://github.com/pytorch/pytorch/blob/main/.github/workflows/lint.yml) | Changed files | All files | [Leaves out](https://github.com/pytorch/pytorch/blob/main/.lintrunner.toml) `c10/test` |
| [Bitcoin Core](https://github.com/bitcoin/bitcoin/blob/master/ci/test/03_test_script.sh) | Full run with `run-clang-tidy` | Full run | Builds tests, same settings |
| [Envoy](https://github.com/envoyproxy/envoy/blob/main/.clang-tidy) | Not checked | Not checked | Same settings, `test/` is in the header filter |

- **Most of these projects list the checks they want.** Only ClickHouse starts from `*` as ProcessScope does, and it [turns many off](https://github.com/ClickHouse/ClickHouse/blob/master/.clang-tidy), some with the reason "slow" or "alias of". LLVM and Bitcoin Core run no analyzer checks. ClickHouse, PyTorch, Chromium and Envoy run some or most of them.
- **We found no scheduled clang-tidy run** in the files we read.
- **Some smaller projects relax the rules for tests.** [toml++](https://github.com/marzer/tomlplusplus/blob/master/tests/.clang-tidy) turns off the whole analyzer and several other groups for its tests. [unodb](https://github.com/unodb-dev/unodb/blob/master/test/.clang-tidy) turns off 13 checks because "Google Test forces to disable the following". Neither file gives speed as the reason.
- **We found no large project that runs clang-tidy on Windows in CI.** Microsoft's STL and Terminal repositories have no `.clang-tidy` file. Electron analyzes its Windows code on Linux.

## Not confirmed

- That the analyzer dominates ProcessScope's own large files, and how much the settings above save there.
- That a smaller budget keeps every finding that matters. The planted bugs are a small sample.
- Why one assertion is enough to use up the budget. The cost is in following standard library calls, but we did not trace it further.
- Whether a newer Visual Studio or clang-tidy 23 changes the GoogleTest timing. We could test only 22.1.3.
- That ctcache works with this project's `--removed-arg` and `--extra-arg` flags.

## Repeat the test

Save this as `small.cpp`, and repeat the `TEST` 20 times with different names:

```cpp
#include <gtest/gtest.h>
int Opaque(int value);
TEST(Synthetic, Case0) {
    EXPECT_EQ(Opaque(0), 0);
    EXPECT_EQ(Opaque(1), 1);
    EXPECT_EQ(Opaque(2), 2);
    EXPECT_EQ(Opaque(3), 3);
    EXPECT_EQ(Opaque(4), 4);
}
```

```powershell
$include = "$PWD/out/build/x64-debug/vcpkg_installed/x64-windows/include"
Measure-Command { clang-tidy small.cpp "--config={Checks: '-*,clang-analyzer-*'}" --quiet -- --driver-mode=cl -DGTEST_LINKED_AS_SHARED_LIBRARY=1 "-external:I$include" -external:W0 /EHsc /clang:-std=c++23 }
```
