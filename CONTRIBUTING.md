# Contributing

Open [GitHub Issues](https://github.com/almeidajr/ProcessScope/issues) for bugs, feature requests, and specs. See the [issue tracker workflow](docs/agents/issue-tracker.md) and [triage labels](docs/agents/triage-labels.md). Use the [README](README.md#build-and-run) to build and run ProcessScope.

## Pull requests

Open a pull request against `main` and use a [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/) title such as `fix(ui): correct column alignment`. Pull requests are squash-merged after all required checks pass. Use `feat` for features and `fix` for fixes, with an optional scope. Mark breaking changes with `!` in the title or a `BREAKING CHANGE:` footer in the PR description.

The full CI runs when a pull request, including a draft, is opened, reopened or gets new commits, and on every push to `main`. A new commit cancels the older run of the same pull request. Editing the title or description reruns only the title check, and marking a draft ready runs nothing. Every Friday, CI also checks `main` without SonarQube to show when a new CI image breaks something.

Format C and C++ files with the repository's `.clang-format` configuration and the clang-format that comes with Visual Studio. The repository uses LF for text files, including on Windows. Dependabot checks the vcpkg registry baseline and the pinned GitHub Actions weekly. Its pull requests merge automatically once the required checks pass.

Follow the [C++ guidelines](docs/cpp-guidelines.md) for naming, ownership, error handling, and Windows API boundaries.

In every language, tests and workflows included, let names and structure explain the code and write no comment by default. Add one only when it tells the reader something important that the code can't show, such as a Windows quirk or the reason for a surprising choice. Before adding a lint suppression, prove that the check fails without it.

## Local check

`Test-Repository.ps1` runs everything that CI would reject and a PC can check. [AGENTS.md](AGENTS.md#local-check) says when to run its quick and full forms, and when `--no-verify` is allowed. The rules there apply to everyone.

Both use the same scripts and presets as CI to check the formatting, lint and test the PowerShell scripts, lint the workflows, configure, build, run the tests, and run clang-tidy. The full form runs clang-tidy with every check and then SonarQube. A failed configure or build stops the check. After any other failure it carries on, so one run shows every problem. It lists the failed steps and the tool versions at the end. CI prints its versions too, so compare them when the results differ.

The check includes files that are not added to Git yet, and it never edits source files. For a formatting problem, it prints the command that fixes it. Only one check runs at a time on a PC. A second one, also in another worktree, waits for the first.

### Pre-push hook

`git push` stops when the pushed files have not passed the full check. The hook in `.githooks` only compares, so it takes about half a second. Either form of the check turns it on for the whole clone by installing a `pre-push` hook in `.git/hooks` and pointing `core.hooksPath` there. That hook runs the `.githooks/pre-push` of the worktree that pushes, so a branch without one pushes freely.

A full check that passes records the ID of the files it checked, including new ones. Commit exactly those files, before or after the check. Any other change, also one made while the check runs, needs a new check. A branch that changes only `.md` files compared with `origin/main` needs none.

### SonarQube in the full check

`Invoke-SonarQube.ps1` runs SonarQube's C++ analyzer on every file in `src` and `tests`, without the editor, a sign-in or telemetry. Any finding fails it, and so does an analysis that did not cover every file. It leaves out 41 slow rules, which CI runs.

It needs the [GitHub CLI](https://cli.github.com/), signed in. Each run asks GitHub for the latest release of SonarQube for VS Code, downloads it when it is new and verifies it. One copy in `%LOCALAPPDATA%\ProcessScope-SonarQube` serves all worktrees and is separate from the extension in your editor. It takes about 340 MB. When the latest release can't be downloaded, for example without a connection, the check uses that copy and says so next to the version.

Only C and C++ are turned on. Keep it that way, because SonarSource's licence excludes AI use for some of its other analyzers.

## PowerShell scripts

Use PowerShell 7.6 LTS or newer (`pwsh`) for repository scripts. The exception is `.githooks/pre-push`, because Git runs hooks with `sh` and starting PowerShell would slow every push. Use PascalCase `Verb-SingularNoun` for function names and runnable `.ps1` filenames, with [verbs approved by PowerShell](https://learn.microsoft.com/en-us/powershell/scripting/developer/cmdlet/approved-verbs-for-windows-powershell-commands). Use PascalCase parameter names, camelCase local variables, and full cmdlet names. Format scripts with `Invoke-Formatter` and the repository's four-space indentation.

Use the same PascalCase name for a module directory, script module, and manifest, such as `ProcessScopeTools/ProcessScopeTools.psm1` and `ProcessScopeTools/ProcessScopeTools.psd1`. Name a Pester test after its target when the file covers one script or function, such as `Test-ConventionalCommit.Tests.ps1`.

The PowerShell lint job checks `.ps1`, `.psm1`, and `.psd1` files with PSScriptAnalyzer's built-in rules and fails on warnings, errors, and parse errors. It then runs the Pester tests in `.github/scripts`. The script installs the right versions of PSScriptAnalyzer and Pester for the current user if they are missing. Run it from the repository root:

```powershell
./.github/scripts/Test-PowerShellScript.ps1
```

The same job runs `Test-Workflow.ps1`, which checks the GitHub workflows with actionlint.

## Static analysis

The Windows x64 Debug job runs CTest under Microsoft.CodeCoverage.Console. When a test of the message bar's colors fails, the job's `window-pictures` artifact has the picture that the test saw. Run the tests locally after building with `ctest --preset x64-debug`.

On pushes to main and same-repository PRs, GitHub Actions authenticates to SonarQube Cloud with OIDC. Keep secretless analysis enabled for the organization and automatic analysis disabled for ProcessScope. The scanner uses the Debug compilation database and imports `out/coverage.xml`. Tests and CI scripts are analyzed for issues and excluded from coverage metrics.

Every PR, including Dependabot updates, must pass the SonarQube quality gate and introduce zero issues of any severity. Sonar way requires 80% coverage on new production code, subject to the small-change exemption. The separate issue check verifies the analyzed commit and blocks new bugs, vulnerabilities and code smells even when the ratings pass. Both also run when a test fails, as long as the build succeeded. Coverage may then read low.

Fork PRs run the build and tests without SonarQube authentication. A maintainer must review the changes and resubmit them on a branch in this repository for analysis before merging.

CI requires clang-tidy to pass against the Windows x64 Debug configuration. Use the clang-tidy bundled with your Visual Studio C++ toolchain so it can read the MSVC standard library headers. CodeQL runs as an advisory check and publishes results to GitHub code scanning.

`Invoke-ClangTidy.ps1` checks every file in `src` and `tests` and lists all findings at the end. CI runs the full form, which analyzes each file twice: once with every check, and once with only `clang-analyzer-*` and a setting that finds other bugs. The quick form leaves out `clang-analyzer-*` and runs each file once. Run either from the repository root:

```powershell
. ./.github/scripts/Initialize-WindowsDebugBuild.ps1
$clangTidy = "$visualStudioPath/VC/Tools/Llvm/x64/bin/clang-tidy.exe"
./.github/scripts/Invoke-ClangTidy.ps1 $clangTidy
./.github/scripts/Invoke-ClangTidy.ps1 $clangTidy -Quick
```

`.clang-tidy` enables checks by default and treats findings in first-party code as errors. Document the reason for each repository-wide exclusion next to it in the config. Before suppressing a finding, check whether the standard library or an existing dependency offers a clearer solution. For a local exception, use a check-specific `NOLINT` or `NOLINTNEXTLINE` with a reason. Apply the same policy to application code and tests.

First-party C++ targets treat MSVC `/W4` compiler warnings as errors in both Debug and Release. Apply this policy to new first-party targets, including tests.

To compare clang-tidy and Cppcheck locally, use PowerShell 7.6 LTS or newer with the Visual Studio x64 developer environment. From the repository root, set `VCPKG_ROOT` as described in the build instructions and put both analyzers on `PATH`.

```powershell
cmake --preset x64-debug
(Measure-Command { ./.github/scripts/Invoke-ClangTidy.ps1 | Out-Host }).TotalSeconds
(Measure-Command { cppcheck --project=out/build/x64-debug/compile_commands.json --platform=win64 --enable=warning | Out-Host }).TotalSeconds
```

Compare first-party findings and record the analyzer versions and elapsed times on the same revision. Use [the security reporting process](SECURITY.md) for vulnerability details.
