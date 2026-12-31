# Which SonarQube C++ findings are available before a pull request

Research for [#172](https://github.com/almeidajr/ProcessScope/issues/172), 31 December 2026. SonarQube Cloud runs about 15 minutes into a pull request and has caused most failed runs. The question is whether a coding agent can get the same findings on Windows before pushing.

## Answer

**There is no free, supported command that gives the full SonarQube result. There are two promising free routes, and neither is ready to use yet.**

1. **Run SonarQube's own analyzer through SonarQube for VS Code.** It is free, it accepts our `compile_commands.json`, and its current release uses the same C++ analyzer build as our CI. It runs inside an editor, but it also answers requests from other programs on the same PC. This is the closest match to CI. It needs a hands-on trial, and a sign-in if it is to use the project's own rule selection.
2. **Get more out of clang-tidy, which we already run.** Turning on three compiler warnings and adding a few small checks of our own could catch part of the past issues. A trial over all our sources took 7 seconds. This covers fewer rules and never proves that SonarQube will pass.

The official command-line product, `sonar analyze`, does what we want for C++, but it needs a paid plan and a separate subscription. That breaks the map's rule of using only free services.

In this document, **documented** means a source says so, **tested** means I ran it on this PC, and **inferred** means I concluded it.

## Official options

| Option | Works from a command line on Windows | Needs | Same result as the pull request analysis |
| --- | --- | --- | --- |
| `sonar analyze` (SonarQube CLI, "Vortex" analysis) | Yes | Paid plan, subscription, sign-in, upload | Closest claim: "full CI analysis precision" |
| SonarQube MCP Server with Vortex | Yes | The same, and one file per call | As above |
| SonarQube MCP Server without Vortex | Yes, but **not for C++** | Sign-in | No C++ analysis |
| SonarQube for VS Code | Only while the editor runs | Editor. Sign-in optional | Same analyzer. Some rules may be left out |
| SonarQube for Visual Studio | I found no documented way | Editor. Sign-in optional | Same analyzer family. Some rules are left out |
| Scanner run from this PC | Yes | Sign-in token, upload, and a plan with branch analysis | Same scanner. It publishes the result |
| Scanner without publishing | No longer exists | | |

### `sonar analyze`: right tool, wrong price

- It analyzes uncommitted changes, or everything that differs from `main` with `--base main`, and exits with code 51 when it finds issues ([CLI docs](https://docs.sonarsource.com/sonarqube-cli/analysis/analyzing-local-changes.md)). It supports [Windows x86-64](https://github.com/SonarSource/sonarqube-cli#prerequisites).
- C++ is [on the list of supported languages](https://docs.sonarsource.com/agent-centric-development-cycle/inside-your-agent-the-agentic-loop/sonar-vortex-analysis.md). The changed files are uploaded. SonarSource's servers analyze them with the build settings saved from an earlier CI analysis, so no local build is needed ([Sonar staff, June 2026](https://community.sonarsource.com/t/does-sonarqube-agent-plugins-support-build-less-c-c-on-developer-edition/183132)). The docs promise results "in seconds". I found no C++ timing.
- It is [not available on the Free plan](https://docs.sonarsource.com/sonarqube-cloud/administering-sonarcloud/managing-subscription/subscription-plans.md). It needs an Enterprise or annual Team plan, a [separate subscription](https://docs.sonarsource.com/agent-centric-development-cycle/inside-your-agent-the-agentic-loop/how-to-guides/vortex-prerequisites.md) and a personal user token. SonarQube's [public API](https://sonarcloud.io/api/navigation/organization?organization=almeidajr) reports our organization as `FREE`.
- Without that subscription, `sonar analyze` still looks for leaked secrets but not for C++ issues.

### MCP server: no local C++

Without Vortex, the server analyzes code locally with a [fixed list of analyzers](https://github.com/SonarSource/sonarqube-mcp-server/blob/c73219d3b690/src/main/java/org/sonarsource/sonarqube/mcp/analysis/LanguageUtils.java) that does not contain the C++ one. Its other local tool, `analyze_file_list`, only [passes files to a running SonarQube for IDE](https://docs.sonarsource.com/sonarqube-mcp-server/setup/integrate-with-sonarqube-for-ide.md).

### SonarQube for VS Code: the best free candidate

**What matches CI**

- It supports C++23, Microsoft's compiler and Windows, and takes the [path to a compilation database](https://docs.sonarsource.com/sonarqube-for-vs-code/getting-started/running-an-analysis.md#analyze-c-and-cpp-code).
- Release 6.6 uses [C++ analyzer 6.87](https://github.com/SonarSource/sonarlint-vscode/blob/e22a59e6bb78/CHANGELOG.md), pinned in its core library as [build 6.87.0.114102](https://github.com/SonarSource/sonarlint-core/blob/3df3a92cf9cb/pom.xml#L93). A [CI run on `main`](https://github.com/almeidajr/ProcessScope/actions/runs/53018173484) on 31 December logged the same build. The two can drift apart whenever either side updates.
- Connected to SonarQube Cloud, it uses [the project's quality profile](https://docs.sonarsource.com/sonarqube-for-vs-code/connect-your-ide/connected-mode.md), which is the list of active rules. That needs a user token. Public projects are free.

**What differs**

- *Rule selection without a sign-in.* Our project uses the profile "Sonar way comprehensive", with 466 C++ rules. SonarQube Cloud's default, "Sonar way core", has 176 and includes only 4 of the 37 rules that have failed here. Every rule can be [switched on by hand](https://docs.sonarsource.com/sonarqube-for-vs-code/using/rules.md#rule-selection) in the `sonarlint.rules` setting, so a list copied from the public API could replace the sign-in. I could not confirm which rules the extension enables by default.
- *Rules left out.* The Visual Studio edition's docs say that [some advanced bug detection rules](https://docs.sonarsource.com/sonarqube-for-visual-studio/using/rules.md) do not run in the editor. I found no list for C++. None of the 37 rules carries the `symbolic-execution` tag, which marks the slow path-following rules, so the past failures are probably unaffected (inferred).
- *New issues only.* The pull request check counts only new issues. `main` has no open C++ issues, so any finding would be new (inferred).

**Using it from a command line**

- While it runs, the extension's core library listens on the PC and accepts a list of files at [`/sonarlint/api/analysis/files`](https://github.com/SonarSource/sonarlint-core/blob/3df3a92cf9cb/backend/core/src/main/java/org/sonarsource/sonarlint/core/embedded/server/EmbeddedServer.java). It returns rule, message, file and position. The MCP server uses this route, but the address itself is not documented for others.
- The extension's [language server](https://github.com/SonarSource/sonarlint-language-server/blob/115bea0ac29e/src/main/java/org/sonarsource/sonarlint/ls/ServerMain.java) is a separate Java program that starts with `-stdio`. A script could probably run it without the editor (inferred). SonarSource does not document that use, and the terms of the C++ analyzer would have to be read first.

VS Code is installed on this PC. The SonarQube extension is not.

### Scanner from this PC

- The scanner always publishes. The old "preview" mode is gone, and Sonar staff answered "no" when asked for [a way to run without publishing](https://community.sonarsource.com/t/preview-mode-is-gone-how-to-report-issues-without-committing-them-to-database/97898) (2023). I found no such option in the [current parameters](https://docs.sonarsource.com/sonarqube-cloud/analyzing-source-code/analysis-parameters/parameters-not-settable-in-ui.md).
- On the Free plan, [only `main` and pull requests into `main`](https://docs.sonarsource.com/sonarqube-cloud/administering-sonarcloud/managing-subscription/subscription-plans.md) can be analyzed, so there is nowhere to send a local analysis before the pull request exists.
- The free [OSS plan](https://docs.sonarsource.com/sonarqube-cloud/administering-sonarcloud/managing-subscription/subscription-plans.md#oss-plan) for open source organizations allows unlimited branch analysis. With it, an agent could analyze a branch from this PC with the same rules and compilation database, using a token with the Execute Analysis permission. I could not confirm that this organization qualifies.
- A self-hosted server does not help for free: [the free Community Build has no C++](https://docs.sonarsource.com/sonarqube-community-build/analyzing-source-code/languages/overview.md).

## How long it takes

| Analysis | Time | Source |
| --- | --- | --- |
| C++ analysis in CI, 26 files, 16 of them unchanged | 7.0 minutes | [CI log](https://github.com/almeidajr/ProcessScope/actions/runs/53018173484) |
| `tests/main_window_test.cpp` alone in that run | 6.8 minutes | Same log |
| Most C++ rules in Visual Studio | Under a second, some over ten seconds | [Docs](https://docs.sonarsource.com/sonarqube-for-visual-studio/using/scan-my-project.md) |
| Extra clang-tidy checks below, all of `src` and `tests`, 16 at a time | 7 seconds | Tested on this PC |

In that CI run, following execution paths took 1,180 of about 1,351 seconds of work spread over four threads. Parsing took 159 and all other rules took 9. The 73 path-following rules reported nothing. An analysis without them could be quick, but I found no documented switch for the scanner beyond a [shallow mode](https://docs.sonarsource.com/sonarqube-cloud/analyzing-source-code/languages/c-family/customizing-the-analysis.md), and I do not know what the editor does.

## Which past issues a local tool can find

The [public issues API](https://sonarcloud.io/api/issues/search?componentKeys=almeidajr_ProcessScope&pullRequest=130&ps=500) holds 193 issues from 37 rules. I wrote a small example of each rule and ran it through clang-tidy 22.1.3 from Visual Studio with our `.clang-tidy` and all Clang warnings on, and through MSVC `/Wall`. An example is not proof that every real case is caught.

| Group | Rules | Issues |
| --- | --- | --- |
| A Clang warning we do not turn on finds it | 3 | 17 |
| A text search finds it | 1 | 18 |
| A small check of our own finds it, with no false alarm on current code | 6 | 23 |
| A small check of our own finds it, but also flags code SonarQube accepts | 7 | 76 |
| No local match, or only a partial one | 20 | 59 |
| **Total** | **37** | **193** |

So about 58 of 193 issues (30%) look cheap to catch. Up to 134 (69%) might be, if the noisy checks can be made precise.

### Clang warnings to turn on

`.clang-tidy` enables every check, but a Clang warning appears only when the compiler option for it is also on. That explains these gaps. All three were tested on examples.

| Rule | Issues | Option | Note |
| --- | --- | --- | --- |
| S3806 letter case in `#include` | 14 | [`-Wnonportable-system-include-path`](https://clang.llvm.org/docs/DiagnosticsReference.html#wnonportable-system-include-path) | Same message text as SonarQube |
| S1117 shadowed names | 2 | [`-Wshadow-all`](https://clang.llvm.org/docs/DiagnosticsReference.html#wshadow-all) | Finds a constructor parameter that hides a field. MSVC did not |
| S5271 missing `[[noreturn]]` | 1 | [`-Wmissing-noreturn`](https://clang.llvm.org/docs/DiagnosticsReference.html#wmissing-noreturn) | Same message text. Also flags 3 lambdas on `main` that SonarQube accepts |

### Checks we could write

- **S7040 (18), escape sequences.** No clang-tidy check exists. Old-style escapes such as `\x1b` have a fixed shape, so a text search should do (inferred, not tested).
- **Other rules.** clang-tidy 22 can load [checks written as short queries](https://clang.llvm.org/extra/clang-tidy/QueryBasedCustomChecks.html) in `.clang-tidy`. The feature is experimental and needs `--experimental-custom-checks`. SonarQube has no open C++ issue on `main`, so every hit there is a false alarm.

| Rule | Issues | False alarms on `main` with a first draft |
| --- | --- | --- |
| S3608 default lambda capture | 10 | 0 |
| S1669 names such as `module` | 6 | 0 |
| S112 generic `throw` | 4 | 0 |
| S5205 function pointer parameter | 1 | 0 |
| S8460 `std::async` | 1 | 0 |
| S8467 `std::condition_variable_any` | 1 | 0 |
| S3574 lambda return type | 39 | 25, because it also flags return types that are needed |
| S7172 `has_value()` | 10 | 28, because it ignores the type of the value |
| S5008 `void*` | 9 | 7 |
| S936 function name without `&` | 6 | 44 |
| S2738 `catch (...)` | 4 | 6 |
| S5213 `std::function` parameter | 4 | 6 |
| S1181 generic `catch` | 4 | 3 |

S3574 is the most frequent rule. The existing check `modernize-use-trailing-return-type` works in the opposite direction, which is why `.clang-tidy` turns it off for lambdas.

The first six queries, as tested:

```yaml
CustomChecks:
  - Name: s3608
    Query: match lambdaExpr(forEachLambdaCapture(lambdaCapture(isImplicit()))).bind("x")
  - Name: s1669
    Query: match namedDecl(hasAnyName("module","import","final","override")).bind("x")
  - Name: s112
    Query: match cxxThrowExpr(has(expr(hasType(cxxRecordDecl(hasAnyName("::std::runtime_error","::std::logic_error","::std::exception")))))).bind("x")
  - Name: s5205
    Query: match parmVarDecl(hasType(pointerType(pointee(ignoringParens(functionType()))))).bind("x")
  - Name: s8460
    Query: match callExpr(callee(functionDecl(hasName("::std::async")))).bind("x")
  - Name: s8467
    Query: match varDecl(hasType(cxxRecordDecl(hasName("::std::condition_variable_any")))).bind("x")
  # Each entry also needs: Diagnostic: [{BindName: x, Message: "..."}]
```

### Rules with no full local match

| Rule | Issues | Closest check, already on | Why it misses |
| --- | --- | --- | --- |
| S6177 `using enum` | 17 | None found | |
| S6004 `if` initializer | 9 | None found | |
| S1238 large value parameters | 5 | [`performance-unnecessary-value-param`](https://clang.llvm.org/extra/clang-tidy/checks/performance/unnecessary-value-param.html) | Ignores large types that are trivial to copy |
| S5827 `auto` | 5 | [`modernize-use-auto`](https://clang.llvm.org/extra/clang-tidy/checks/modernize/use-auto.html) | Covers a few patterns, not a macro such as `RGB` |
| S1448 methods per class | 3 | None found | |
| S3230 in-class initializers | 2 | [`modernize-use-default-member-init`](https://clang.llvm.org/extra/clang-tidy/checks/modernize/use-default-member-init.html) | Found the example, so the real cases differ. Cause not confirmed |
| S5421 global variables | 2 | [`cppcoreguidelines-avoid-non-const-global-variables`](https://clang.llvm.org/extra/clang-tidy/checks/cppcoreguidelines/avoid-non-const-global-variables.html) | **Same finding.** A `NOLINT` had silenced it |
| S1188 lambda length | 2 | [`readability-function-size`](https://clang.llvm.org/extra/clang-tidy/checks/readability/function-size.html) | With a line limit, it flagged the enclosing function and not the lambda |
| S1820 fields per class | 2 | None found | |
| S5180 address of a library function | 2 | None found | |
| S3630 `reinterpret_cast` | 1 | [`cppcoreguidelines-pro-type-reinterpret-cast`](https://clang.llvm.org/extra/clang-tidy/checks/cppcoreguidelines/pro-type-reinterpret-cast.html) | **Same finding.** A `NOLINT` had silenced it |
| S3776 cognitive complexity | 1 | [`readability-function-cognitive-complexity`](https://clang.llvm.org/extra/clang-tidy/checks/readability/function-cognitive-complexity.html) | Same limit of 25. SonarQube counted 26, so the counts must differ slightly |
| S995 `const` parameters | 1 | [`readability-non-const-parameter`](https://clang.llvm.org/extra/clang-tidy/checks/readability/non-const-parameter.html) | Pointers only. Ours was a reference |
| S5350 `const` local pointers | 1 | [`misc-const-correctness`](https://clang.llvm.org/extra/clang-tidy/checks/misc/const-correctness.html) | Found `big* r` but missed `auto* q` in the example |
| S6032 needless copy | 1 | [`performance-unnecessary-copy-initialization`](https://clang.llvm.org/extra/clang-tidy/checks/performance/unnecessary-copy-initialization.html) | Found the example, so the real case differs. Cause not confirmed |
| S108, S886, S1186, S6012, S7042 | 5 | None found | |

LLVM 23, the current release, adds [no check that closes these gaps](https://releases.llvm.org/23.1.0/tools/clang/tools/extra/docs/ReleaseNotes.html), judging by the names and summaries of its new checks.

A `NOLINT` never silences SonarQube. An agent that adds one for a rule both tools share will still fail the pull request.

## Not confirmed

- Whether SonarQube for VS Code reports every one of the 37 rules on this code, how long it takes, and whether it runs without the editor.
- Whether this organization can move to the free OSS plan.
- Whether CI's clang-tidy is new enough for checks written as queries. Its log does not print a version.
- Whether the local checks would have caught the original issues. I tested examples and today's `main` ([`8ca4822`](https://github.com/almeidajr/ProcessScope/commit/8ca4822)), not the old pull requests. In that run, `tests/main_window_test.cpp` had two errors from my test setup and may be only partly checked.
- Whether Microsoft's own [`/analyze`](https://learn.microsoft.com/en-us/cpp/code-quality/code-analysis-for-c-cpp-overview) finds more. I did not test it.

## Suggested follow-ups

1. **Trial SonarQube for VS Code.** Install the extension, point it at `compile_commands.json`, enable the project's rules, and check out the commits behind [#22](https://github.com/almeidajr/ProcessScope/pull/22), [#45](https://github.com/almeidajr/ProcessScope/pull/45), [#78](https://github.com/almeidajr/ProcessScope/pull/78) and [#130](https://github.com/almeidajr/ProcessScope/pull/130), which hold 175 of the 193 issues. Compare the findings and the time.
2. **Test the clang-tidy additions on the same commits.** Keep only checks that agree with SonarQube.
3. **Update CMake on this PC.** The project needs CMake 4.5 and Visual Studio's copy here is 4.3.1, so `cmake --preset x64-debug` fails in a fresh checkout. Any local check that needs `compile_commands.json` depends on this.
