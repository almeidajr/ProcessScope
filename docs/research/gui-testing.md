# Automated testing of a Win32 window in GitHub Actions

Research for [issue 96](https://github.com/almeidajr/ProcessScope/issues/96), checked on 2026-12-29. Claims are marked **Documented** (the owner's docs say so), **Observed** (seen in a log or a local run, may change) or **Inferred** (my conclusion).

## Recommendation

Test the real window in the existing `ProcessScopeTests`, on the existing `windows-2025` job. Show the window, drive it with window messages, and read it back through the control and UI Automation. No workflow change is needed to start. Keep anything that depends on the foreground window, real display scaling or a person's judgment out of the required checks.

| Check | Where |
| --- | --- |
| Sorting, formatting, selection and scroll rules, layout arithmetic for a given DPI, status text | CI, plain GoogleTest without a window |
| Window creation, resize layout, cell text, column click, selection after a refresh, worker-to-window messages, clean close | CI, GoogleTest with a shown window and messages |
| Reaction to a new DPI, a theme change or a high contrast change | CI, by sending the message. Proves the handler, not the appearance |
| Accessible names, roles, row and column counts, status text | CI, UI Automation from a second thread |
| Program entry point | CI, one test that starts the program, finds its window, sends `WM_CLOSE` and expects exit code 0 |
| Screenshots, light and dark | On demand, uploaded for a person to view. Never compared pixel by pixel |
| Real keyboard and mouse input, taking the foreground | On demand at first. Require it only after it has proved stable |
| Real scaling at 125%, 150% and 200%, moving between monitors with different scales, changing the scale while running | Manual |
| Narrator, complete keyboard journey, high contrast and dark appearance, flicker and smooth scrolling | Manual |
| Final acceptance on Windows 11 x64 | Manual, because the runner is Windows Server |

Rules for the window tests:

1. Show the window with `SW_SHOWNOACTIVATE`. A hidden window does not paint.
2. Never assert on the foreground window or on `GetForegroundWindow`.
3. Clear the thread's key state with `SetKeyboardState` before sending keys.
4. Wait for a condition with a deadline, never for a fixed time. Give each test a CTest [`TIMEOUT`](https://cmake.org/cmake/help/latest/prop_test/TIMEOUT.html), so an unexpected message box cannot hold the job.
5. Embed the program's manifest in the test program too. Otherwise the tests exercise the old common controls.
6. If CTest ever runs in parallel, give window tests a shared [`RESOURCE_LOCK`](https://cmake.org/cmake/help/latest/prop_test/RESOURCE_LOCK.html).

## Do hosted runners have an interactive desktop?

Yes in practice, but I found no guarantee in GitHub's documentation.

- **Documented.** Only the window station `WinSta0` can show a user interface or receive input ([window stations](https://learn.microsoft.com/en-us/windows/win32/winstation/window-stations)). Services cannot interact with a user directly ([interactive services](https://learn.microsoft.com/en-us/windows/win32/services/interactive-services)). So a runner installed as a service would not be enough.
- **Documented.** Hosted Windows machines run as administrators with UAC disabled ([GitHub](https://docs.github.com/en/actions/reference/runners/github-hosted-runners)). That page does not mention a desktop session. Microsoft's own [UI testing page](https://learn.microsoft.com/en-us/windows/apps/develop/ai-assisted/testing) says its tests "require a graphical session" and tells readers to use `windows-latest`.
- **Observed.** In 54 job logs of [one public project](https://github.com/gaozhao1989/pyjab/blob/823d3403429c6e0d1ed925ee3a8bc2822888228c/.github/workflows/windows-gui.yml), the runner's session was `console`, user `runneradmin`, session 2, `Active` ([example](https://github.com/gaozhao1989/pyjab/actions/runs/43888242934)). The images were `windows-2025-vs2026` 20260925.250.1 and 20261103.298.1. Our `windows-2025` label currently gives the same image family, version 20261213.340.1 on Windows 10.0.26100 ([our run](https://github.com/almeidajr/ProcessScope/actions/runs/52614679596)).
- **Observed.** A runner-images contributor confirmed `WinSta0` and `UserInteractive=True` on `windows-11-arm`, where `SetForegroundWindow` still fails ([issue 14049](https://github.com/actions/runner-images/issues/14049#issuecomment-5217338266)).
- **Observed.** It has broken before. Larger runners showed a black screen until a fix in 2023 ([issue 7227](https://github.com/actions/runner-images/issues/7227)).

**Windows version.** The standard x64 labels are all Windows Server. Standard Windows 11 runners are Arm64 only. Windows 11 x64 is offered as a base image for larger runners, which are a separate product ([standard](https://docs.github.com/en/actions/reference/runners/github-hosted-runners), [larger](https://docs.github.com/en/actions/reference/runners/larger-runners)). CI therefore cannot be the final evidence for "Windows 11 x64 only".

## Projects that already do this

All observed. Logs expire, so the numbers are recorded here.

| Project | What runs on hosted runners | Result |
| --- | --- | --- |
| [wxWidgets](https://github.com/wxWidgets/wxWidgets/blob/083d5055dde8f8c098bfe93e07b961534952bf4b/.github/workflows/ci_msw.yml) | One test program creating real Win32 controls, with some injected input | 982 test cases passed in 48 s on `windows-2025-vs2026` ([job](https://github.com/wxWidgets/wxWidgets/actions/runs/49998812486/job/154119840649)) |
| [NVDA](https://github.com/nvaccess/nvda/blob/546abb2e154f94c2fdba4d543a3896417cfe0646/.github/workflows/testAndPublish.yml) | The installed screen reader driving Notepad and Chrome | Green on `windows-2022` and `windows-2025-vs2026` ([run](https://github.com/nvaccess/nvda/actions/runs/51328035814)), with the failures described below |
| [Windows Calculator](https://github.com/microsoft/calculator/blob/e6b8a4e94b5a3e8c29d82372366b72fbf4bfdb5c/.github/workflows/action-ci.yml) | WinAppDriver tests after setting 1920x1080 | 162 of 162 passed ([run](https://github.com/microsoft/calculator/actions/runs/47189129006)) |
| [Files](https://github.com/files-community/Files/blob/7bf22234d62fcd442636a160a7fff0093dd02078/.github/workflows/ci.yml) | Appium tests | Passed on the first of three allowed attempts ([run](https://github.com/files-community/Files/actions/runs/52611837044)) |
| [WinHTTrack](https://github.com/xroche/httrack-windows/blob/961ec88734c4754769aac39f23ddada63c9fe46d/tools/screenshots.md) | Walks a Win32 program and captures every screen, light and dark | 22 screens per job on `windows-2022` ([run](https://github.com/xroche/httrack-windows/actions/runs/51826762018)) |

wxWidgets is the closest match: native controls, one test program, no driver or extra service. WinAppDriver and Appium add a server and a second language and would tell us nothing that messages and UI Automation cannot.

## Real windows from GoogleTest

GoogleTest needs nothing special. `gtest_discover_tests` makes each test a [separate CTest test](https://cmake.org/cmake/help/latest/module/GoogleTest.html), so each window test gets its own process. It also runs the program at build time to list the tests, so no window may be created during static initialization.

I ran a throwaway GoogleTest program with a frame and a virtual list view of 500 rows. **Observed** on Windows 11 build 26300.10253, one display at 96 DPI, ten repetitions of each case. A desktop computer is not a hosted runner.

| | Shown | Hidden | Shown, second desktop on `WinSta0` | Shown, noninteractive window station |
| --- | --- | --- | --- | --- |
| Create, resize, cell text, arrow key, column click by message | Works | Works, one failure in ten | Works | Works |
| `RedrawWindow` causes `WM_PAINT` and custom draw | Yes | No | Yes | No |
| `PrintWindow` image | Real content | Blank | Real content | Blank |
| UI Automation row count and cell text | Yes | Yes | No | No |
| UI Automation column headers | 2 | 0 | 2 | 0 |

- **Cost is small.** Creating, using and destroying 100 hidden windows took 0.2 to 0.8 s.
- **The hidden window must be sized first.** It gets its first `WM_SIZE` when shown or resized. Before that the column click did nothing.
- **The single failure** was an arrow key that did not move the selection. Setting Ctrl as held in the thread's key state reproduces that symptom every time, and I was at a shared desktop. That is the likely cause, not a proven one. It is the reason for rule 3.
- **The manifest matters.** The same source without a manifest loaded common controls 5.82 instead of 6.16, and UI Automation lost the row count and cell text.
- **Messages skip the message loop.** Sending `WM_KEYDOWN` straight to the list does not test accelerators or Tab navigation. **Inferred:** post those keys and run them through the program's own message loop function, which therefore needs to be callable from a test.

## UI Automation and accessibility

- **Documented.** A program that inspects its own window should make UI Automation calls from a separate thread that owns no windows and uses the multithreaded COM apartment. Calls from the window's own thread can hang ([threading](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-threading)). The window thread must keep pumping messages meanwhile.
- **Observed.** That arrangement worked in the probe with no extra dependency. It also found a real gap: the list view's accessible name was empty although it had been created with window text. A test for a non-empty name is worth having from the first version.
- **Documented.** Inspecting the tree does not exercise Tab navigation, focus restoration or announcements, and invoking a control through UI Automation does not prove that a keyboard user can reach it ([Microsoft](https://learn.microsoft.com/en-us/windows/apps/develop/ai-assisted/testing)). Microsoft recommends automated checks in CI plus manual screen reader and keyboard validation ([accessibility testing](https://learn.microsoft.com/en-us/windows/apps/design/accessibility/accessibility-testing)).
- [Axe.Windows](https://github.com/microsoft/axe-windows) scans a running process for accessibility errors and has a command line. It is a .NET tool. Leave it for the manual pass until a few direct assertions prove insufficient.

## Display scaling

- **Documented.** `WM_DPICHANGED` carries the new DPI in `wParam` and a suggested rectangle in `lParam` ([reference](https://learn.microsoft.com/en-us/windows/win32/hidpi/wm-dpichanged)), so a test can send it. For a per-monitor aware window `GetDpiForWindow` returns the monitor's DPI ([reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdpiforwindow)).
- **Observed.** Sending the message at 120, 144 and 192 DPI resized the probe correctly, while `GetDpiForWindow` kept returning 96. **Inferred:** the window must use the DPI from the message and pass it to layout and font functions. Code that asks the system again would pass on a runner and still be untested.
- **Observed.** The runner is at 96 DPI. Setting the `LogPixels` registry value to 144 changed nothing for a new process ([run](https://github.com/gaozhao1989/pyjab/actions/runs/38045568494)). The workflow's author attributes this to the sign-out it needs.
- **Documented.** Microsoft asks for tests on displays with different scales, including moving the window and changing the scale while running ([high DPI](https://learn.microsoft.com/en-us/windows/win32/hidpi/high-dpi-desktop-application-development-on-windows)). A simulated message also does not rescale the title bar or theme bitmaps, which Windows does itself. These stay manual.

## Themes and screenshots

- **Observed.** WinHTTrack's workflow sets the `AppsUseLightTheme` registry value to 0 before starting the program. I opened its x64 dark artifact: dark title bar and dark dialog, captured correctly with `PrintWindow`. Some parts, such as the menu and tree, were still light, which a pass or fail test would have missed.
- That registry value is a convention. The [documented way](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-windows-themes) to read the theme is `UISettings`. **Inferred:** pass "dark or light" into the code that picks colors and test both values directly.
- **Documented.** High contrast can be read and set through [`SystemParametersInfo`](https://learn.microsoft.com/en-us/windows/win32/winauto/high-contrast-parameter). It changes the whole user session, so never set it in tests that developers also run locally.
- **Do not compare pixels.** WinHTTrack notes that shots differ across Windows versions because controls are themed differently ([traps](https://github.com/xroche/httrack-windows/blob/961ec88734c4754769aac39f23ddada63c9fe46d/tools/screenshots.md)). Runner images also change without a change on our side. Assert colors in the function that chooses them, and use screenshots only for a person to view.
- `PrintWindow` asks the window to draw itself, so overlapping windows do not matter. It is documented as blocking ([reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-printwindow)). `PW_RENDERFULLCONTENT`, which WinHTTrack uses, is absent from that page. The probe did not need it.

## Flakiness

The risk is in the foreground, injected input and other programs, not in creating windows.

- **Documented.** Windows can refuse `SetForegroundWindow` even when every listed condition is met ([reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow)). `SendInput` goes to the shared input stream and is affected by keys already held ([reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput)).
- **Observed.** The probe never asked for the foreground, yet its window had it in two of six first runs and in none of the 60 later ones.
- **Observed.** wxWidgets skips its injected list item click test and its focus event test when it runs in GitHub Actions. The comments say they fail on build machines but not on developer machines ([list](https://github.com/wxWidgets/wxWidgets/blob/083d5055dde8f8c098bfe93e07b961534952bf4b/tests/controls/listbasetest.cpp#L313-L325), [focus](https://github.com/wxWidgets/wxWidgets/blob/083d5055dde8f8c098bfe93e07b961534952bf4b/tests/controls/windowtest.cpp#L410-L418)).
- **Observed.** NVDA's test that switches between Notepad windows failed on `windows-2022` in two recent runs ([one](https://github.com/nvaccess/nvda/actions/runs/50992182169), [two](https://github.com/nvaccess/nvda/actions/runs/50711594623)). Its [script](https://github.com/nvaccess/nvda/blob/546abb2e154f94c2fdba4d543a3896417cfe0646/ci/scripts/tests/systemTests.ps1) also works around an occasional failure of the first Chrome test and notes the cost of lost confidence.

Do not add automatic retries. They would hide timing faults between the worker thread and the window, which are the faults these tests should find.

## Coverage, clang-tidy and SonarQube

**Coverage.** CI runs `Microsoft.CodeCoverage.Console collect ... ctest` and waits for the quality gate ([ci.yml](../../.github/workflows/ci.yml)). `collect` is documented to include [subprocesses](https://learn.microsoft.com/en-us/visualstudio/test/microsoft-code-coverage-console-tool), so both window tests and a started program count. Sonar's default gate wants at least 80% coverage on new code and ignores coverage below 20 new lines ([quality gates](https://docs.sonarsource.com/sonarqube-cloud/standards/managing-quality-gates/introduction-to-quality-gates)). Pull request 91 reported 99.1%. I did not check which gate this project uses.

**Code that only a visible window exercises** is painting and custom draw. **Observed:** under the same collector, the probe's custom draw branch was covered when the window was shown and not when it was hidden. A shown window on the runner should therefore cover it, and `sonar.coverage.exclusions` should not need an entry for window code. That setting works on [whole files](https://docs.sonarsource.com/sonarqube-cloud/managing-your-projects/project-analysis/setting-analysis-scope/exclude-from-coverage-duplication), so an exclusion would also hide testable code. Coverage shows that drawing code ran, not that it looks right.

**clang-tidy.** I ran the repository's [configuration](../../.clang-tidy) (LLVM 22.1.3) on a 60-line window. The hits that come from Win32 itself:

| Check | Hits | Cause |
| --- | ---: | --- |
| `misc-include-cleaner` | 23 | `IgnoreHeaders` does not list `winuser.h` and related headers |
| `cppcoreguidelines-pro-type-reinterpret-cast` | 6 | Pointers carried in `LPARAM` and window data |
| `performance-no-int-to-ptr` | 5 | The same casts |

The first needs a small addition to `IgnoreHeaders`. The casts cannot be avoided, so do them in one thin window procedure that turns messages into typed calls. That keeps the suppressions in one place and the rest testable without a window.

**SonarQube** must report zero new issues, a required check. I could not run its C++ rules locally, so expect the same casts to need a decision there.

## Unproven

| Question | Smallest probe |
| --- | --- |
| Do shown windows paint, and does UI Automation return rows, on our `windows-2025` job? wxWidgets and NVDA make it very likely | The first pull request with a window test answers it. Print the window station, visibility, DPI, display count and common controls version |
| Does coverage from a program started by a test reach the report on the runner? | The same pull request, with the start-and-close test |
| Are window tests stable over time? | Run them with `--gtest_repeat=200` in one temporary job |
| Do `SetForegroundWindow` and `SendInput` work reliably for our window on x64? | The same temporary job: 200 attempts each, report counts, do not fail |
| Can high contrast be switched on in a runner? | The same job: set it, read it back, capture one image, restore it |
| Which SonarQube rules reject a window procedure? | The first pull request that adds one |
| Behavior on Windows 11 x64 in CI | Needs a larger or self-hosted runner. Not worth it for this audience |

A temporary job can live in a workflow file on its own branch, triggered by a push to that branch. It needs no change to `ci.yml`, which ignores pushes to branches other than `main`.
