# Contributing

Open [GitHub Issues](https://github.com/almeidajr/ProcessScope/issues) for bugs, feature requests, and specs. See the [issue tracker workflow](docs/agents/issue-tracker.md) and [triage labels](docs/agents/triage-labels.md). Use the [README](README.md#build-and-run) to build and run ProcessScope.

## Pull requests

Open a pull request against `main` and use a [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/) title such as `fix(ui): correct column alignment`. Pull requests are squash-merged after the title, `clang-format`, and Windows x64 Debug build checks pass. Use `feat` for features and `fix` for fixes, with an optional scope. Mark breaking changes with `!` in the title or a `BREAKING CHANGE:` footer in the PR description.

Format C and C++ files with the repository's `.clang-format` configuration. The repository uses LF for text files, including on Windows. Dependabot checks the vcpkg registry baseline weekly.

## Static analysis

CI runs clang-tidy and CodeQL as advisory checks against the Windows x64 Debug build. clang-tidy findings are in the job log. CodeQL publishes results to GitHub code scanning.

To compare clang-tidy and Cppcheck locally, use PowerShell 7 with the Visual Studio x64 developer environment. From the repository root, set `VCPKG_ROOT` as described in the build instructions and put both analyzers on `PATH`.

```powershell
cmake --preset x64-debug
(Measure-Command { ./.github/scripts/run-clang-tidy.ps1 | Out-Host }).TotalSeconds
(Measure-Command { cppcheck --project=out/build/x64-debug/compile_commands.json --platform=win64 --enable=warning | Out-Host }).TotalSeconds
```

Compare first-party findings and record the analyzer versions and elapsed times on the same revision. Use [the security reporting process](SECURITY.md) for vulnerability details.
