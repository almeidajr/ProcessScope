# Inspecting the running window

How an agent can look at the ProcessScope window, drive it and collect evidence for a review. This answers [issue 230](https://github.com/almeidajr/ProcessScope/issues/230).

Tested on Windows 11 build 26300, one display at 100% scaling, with a Debug build of `main` from the morning of 1 January 2027 and winapp 0.9.0. Results come from trials on this computer unless they are marked **documented** or **inferred**.

## Recommended routine

**Use Microsoft's `winapp ui` commands on a private desktop, and get the rare states from the window tests.** No inspection script of our own is needed beyond a small launcher for the private desktop.

1. **Build, then start the window on a [private desktop](#private-desktop).** Nothing there can take the focus from the user or from another agent.
2. **Filter first.** Set the filter box to `ProcessScope`, so that pictures and trees show no other process.
3. **Read the tree** with `winapp ui inspect`, and run the [checks that need no judgment](#checks-that-a-program-can-decide).
4. **Take a picture** of the window and of each open menu, and look at it.
5. **Walk the keyboard** with posted keys, and read the focus after each one. Read the result of every action, because some [reported success and did nothing](#what-was-tried).
6. **Get degraded, failed and stopped** from the [window tests](#states), which use made-up processes.
7. **Use the user's desktop only for what the private one cannot show:** rounded corners and the shadow, real keyboard and mouse input, and the Axe.Windows scan. First check that [the user is not busy](#is-the-user-busy).
8. **Switch Windows settings last**, one at a time, with a [watchdog](#switching-windows-settings).
9. **Name every state that was not seen.**

```powershell
$env:WINAPP_CLI_TELEMETRY_OPTOUT = '1'
$app = Start-Process ./out/build/x64-debug/ProcessScope.exe -PassThru
Start-Sleep 2
$window = (winapp ui list-windows -a $app.Id --json | ConvertFrom-Json | Where-Object className -eq ProcessScope).hwnd

winapp ui set-value 140 'ProcessScope' -w $window       # 140 is the filter box
winapp ui inspect -w $window --json > tree.json
winapp ui screenshot -w $window -o window.png

winapp ui invoke 102 -w $window                         # 102 is the interval button
$menu = (winapp ui list-windows -a $app.Id --json | ConvertFrom-Json | Where-Object className -eq '#32768').hwnd
winapp ui inspect -w $menu
winapp ui screenshot -w $menu -o menu.png
winapp ui send-keys esc -w $window
```

Close the window by posting `WM_CLOSE` to `$window`. On a private desktop, `CloseMainWindow` of .NET did not close it. Windows had added other top-level windows to the process there, and .NET took one of them for the main window.

## What was tried

| Method | User's desktop | Private desktop |
| --- | --- | --- |
| Picture of the window | Worked, also behind other windows | Worked, with black strips where Windows draws the shadow |
| Picture of a popup menu, by its own window handle | Worked | Worked |
| UI Automation tree of the window and its menus | Worked | Worked |
| `invoke` on buttons | Worked | Worked |
| `invoke` on a menu item | Worked | **Failed silently:** it reported success, but nothing was chosen. Posted Down and Enter worked |
| `invoke` on a column header | Not tried | **Failed silently** too. Posted mouse messages to the header sorted the table |
| `set-value` on the filter box | Worked, but can [take the foreground](#the-foreground-can-change) | Worked |
| Posted Tab, Shift+Tab, Down, Enter and Esc | Esc worked, others not tried | Worked |
| Posted Shift+F10 and Menu key | Not tried | **Failed**, see [input](#input) |
| `winapp ui get-focused` | Said that nothing had the focus, which was true | **Failed** with an error. `GetGUIThreadInfo` worked |
| Axe.Windows 2.4.2 scan | Worked: 0 errors | **Failed**, because it copies the screen |
| Real input with `SendInput` | Worked: three real Tabs, each sent only after checking that the window had the foreground | Not tried. Only the input desktop receives it |
| Windows Sandbox | Not available: the feature is off on this PC | |

## Pictures

- **Default: Windows.Graphics.Capture.** `winapp ui screenshot` uses it and falls back to `PrintWindow` ([winapp](https://learn.microsoft.com/en-us/windows/apps/dev-tools/winapp-cli/ui-automation)). It reads what Windows composes, so corners are right and covered windows work. **Documented.** An own program can do the same with [`CreateForWindow`](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow) and no picker. That path was not built.
- **On a private desktop: `PrintWindow`.** With `--verbose`, winapp reported that Windows.Graphics.Capture failed there and that it used the fallback (**observed**, for a menu). Colors, text and the focus line were right. The function asks the window to paint itself and [blocks until it has](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-printwindow).
- **In the tests:** `picture_of` and `save_picture` already do this with `PrintWindow` and write a bitmap. They run only when a color check fails.
- **Menus** are separate windows of class `#32768`. `screenshot -a <pid>` returned only the main window, although the documentation says that it includes the windows of the app. Pass the handle of the menu.
- **`--capture-screen`** reads the screen itself. It needs the foreground and can contain other windows, so avoid it.

## Reading the tree

`inspect` gives type, name, AutomationId, position, enabled state and offscreen state, with `--json` for programs. The control identifiers 101 (Pause), 102 (Interval), 140 (filter) and the menu commands appear as AutomationIds and make stable selectors.

- **A full list is slow.** With about 370 rows, `inspect` at depth 1 took 1.7 s, at depth 2 took 3.8 s, and `--interactive` or `--hide-offscreen` about 16 s. With one filtered row, the whole tree took 0.4 s.
- **Names from Windows are in the language of Windows,** such as those of the title bar buttons and of the menu (`Context`). Do not compare them with English text.
- **The client must be on the same desktop as the window.** [Earlier research](https://github.com/almeidajr/ProcessScope/blob/5f5c2b01cb900debb66876e67de84a5f9dc9b879/docs/research/gui-testing.md) read no rows from a second desktop. Here the tool ran there too, and it read everything.
- **From inside the window's process,** use a separate thread without windows, in the multithreaded apartment ([threading](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-threading)). The window tests do this.

## Input

- **UI Automation (`invoke`, `set-value`) is not keyboard evidence.** Microsoft says that it [does not prove](https://learn.microsoft.com/en-us/windows/apps/develop/ai-assisted/testing) that a keyboard user can reach a control. `set-value` also moved the focus.
- **Posted keys** go to the focused control, do not need the foreground and are the default of `winapp ui send-keys`. Tab went through table, Pause, Interval, filter and back to the table, and Shift+Tab went back.
- **Posted keys with Shift, Ctrl or Alt are unreliable.** A program that asks Windows which keys are down does not see them. Shift+F10 put the window in menu mode without the row menu. The Menu key did not open it either, for an unknown reason.
- **For the row menu,** post `WM_CONTEXTMENU` to the list with position -1. This worked. For shortcuts, trust the window tests, which set the key state of the thread.
- **Real input** ([`SendInput`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput)) goes to whatever has the foreground, and keys that the user holds mix in. Windows [can refuse](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow) the foreground at any time. winapp stops with `foreground_not_target` instead of typing into another window (**documented**). The [final checks](gui-final-checks.md) used real input for the whole keyboard journey.

Read the focus without UI Automation:

```csharp
var info = new GUITHREADINFO { cbSize = Marshal.SizeOf<GUITHREADINFO>() };
GetGUIThreadInfo(GetWindowThreadProcessId(window, IntPtr.Zero), ref info);
int id = GetDlgCtrlID(info.hwndFocus); // 101, 102, 140, or 0 for the table
```

## Private desktop

A desktop made with [`CreateDesktop`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createdesktopw) has its own windows and focus, and only [the input desktop](https://learn.microsoft.com/en-us/windows/win32/winstation/desktops) is visible and receives real input. The window tests already use one for everything that needs the focus.

Start PowerShell there, and let it start both the window and winapp:

```csharp
IntPtr desktop = CreateDesktopW("ProcessScopeInspect", IntPtr.Zero, IntPtr.Zero, 0, GENERIC_ALL, IntPtr.Zero);
var startup = new STARTUPINFO { desktop = @"WinSta0\ProcessScopeInspect" };
startup.cb = Marshal.SizeOf(startup);
CreateProcessW(null, "pwsh -NoProfile -File inspect.ps1", IntPtr.Zero, IntPtr.Zero, false,
               CREATE_NO_WINDOW, IntPtr.Zero, null, ref startup, out var process);
// Wait with a time limit, then close the process and the desktop.
```

- winapp prints a warning that it runs on a hidden desktop. It then works.
- Use a new name for each run, as the tests do, so that two agents do not share one.
- The desktop is hidden, but the Windows settings are shared. A theme switch still reaches the user.

## States

| State | How | Result |
| --- | --- | --- |
| Failed, recovered, degraded, failed with an old table, stopped | `ProcessScopeTests --gtest_also_run_disabled_tests --gtest_filter=*DISABLED_shows_each_message_for_five_seconds` on a private desktop, with a picture about every 1.7 s | Worked. 24 pictures in 41 s, each state in light and dark. The title names the state |
| Empty | Filter for a text that matches nothing | Worked |
| Long name | Copy a harmless Windows program to a long name, run it, filter for it | Worked. The name ended in an ellipsis, and the tree gave it in full |
| Paused | `invoke 101` | Worked |
| Thousands of rows | Nothing shows this today. The largest list in the window tests has 199 rows | **Inferred:** a second disabled test with a scripted capture of 5,000 rows, like the one above |
| Light, dark, contrast, text size and scaling, simulated | `change_appearance` and `change_display_scale` in the tests | Exists. It changes only the window, not Windows. Title bar and theme pictures do not scale |

The test window ignores the pointer and never takes the focus, but UI Automation and pictures from outside work on it.

## Is the user busy?

Ask [`SHQueryUserNotificationState`](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shqueryusernotificationstate) before any step on the user's desktop, and go on only with `QUNS_ACCEPTS_NOTIFICATIONS` (5). During this research it returned 2 while a full-screen program ran, and the steps that could disturb it waited.

### The foreground can change

- A window started without activation had the foreground a few seconds later in some runs and not in others.
- Once, `set-value` brought the window to the front, although winapp [says](https://learn.microsoft.com/en-us/windows/apps/dev-tools/winapp-cli/ui-automation) that it does not need the foreground. Opening a menu and taking its picture did not change it in the run that checked this.
- In an earlier run, the foreground changed while winapp worked and the user was active. The cause is unknown.

So only the private desktop is safe while the user works.

## Switching Windows settings

The light, contrast and text size switches were each tried once. **After all three, the saved values, the exported registry keys for themes, colors, desktop and accessibility, and the theme file were identical to those from before.**

| Setting | How | Running window | Restored by |
| --- | --- | --- | --- |
| Light and dark | `AppsUseLightTheme` in the registry, then `WM_SETTINGCHANGE` with `ImmersiveColorSet`. A common convention, **not documented** | Followed within 4 s | The script |
| Contrast theme | [`SPI_SETHIGHCONTRAST`](https://learn.microsoft.com/en-us/windows/win32/winauto/high-contrast-parameter), **documented** | Followed within 4 s, with the title bar | The script |
| Text size | `TextScaleFactor` in the registry, 100 to 225. **Not documented** | **Did not follow.** A new process read 150% | The watchdog, after the script was killed on purpose |
| Display scaling | Settings > System > Display. No documented function to set it was found | Not tried. The [final checks](gui-final-checks.md) covered 100%, 150% and 175% | |

- **A contrast theme also switched the light setting on,** so restoring only the contrast flag may not be enough. Save and restore everything together, not only the value that was changed.
- **A window on the private desktop followed the light and contrast switches too.** The switch still affects everything that the user sees.
- **For text size,** start the window after the switch, or use the slider in Settings for a change while running. A ProcessScope window started at a larger size was not tried. The [final checks](gui-final-checks.md) did both at 225%.
- **Order:** save to a file, start the watchdog, switch, wait 4 s, take the picture, restore, compare with the file, then tell the watchdog that it is not needed.

The watchdog must not be a child of the agent's shell, or it can end with it:

```powershell
Invoke-CimMethod Win32_Process Create -Arguments @{
    CommandLine = "pwsh -NoProfile -WindowStyle Hidden -File watchdog.ps1 -Dir $folder"
}
```

```powershell
# watchdog.ps1. appearance.ps1 holds Restore-Look and Test-Look.
param($Dir)
foreach ($half in 1..60) {
    if (Test-Path "$Dir/done") { exit }
    Start-Sleep -Milliseconds 500
}
. "$Dir/appearance.ps1"
Restore-Look "$Dir/saved.json"
Test-Look "$Dir/saved.json" > "$Dir/watchdog.txt"
```

```csharp
// Contrast theme. Get the structure first, and change only the flag.
SystemParametersInfoW(SPI_GETHIGHCONTRAST, size, ref contrast, 0);
contrast.flags |= HCF_HIGHCONTRASTON; // Restore the saved flags afterwards.
SystemParametersInfoW(SPI_SETHIGHCONTRAST, size, ref contrast, SPIF_SENDCHANGE);
```

Neither the script nor the watchdog survives a crash of Windows or a sign-out. The saved file is then the only help, so print its path.

**Without touching the user's settings:** `winapp ... --on sandbox` runs the window and the commands in [Windows Sandbox](https://learn.microsoft.com/en-us/windows/apps/dev-tools/winapp-cli/sandbox-execution), which has its own registry and desktop (**documented**). It needs the optional Windows feature, an administrator and a restart. The feature is off on this PC, so this was not tried.

## Checks that a program can decide

| Check | How | Where |
| --- | --- | --- |
| Missing name | Each visible control in `tree.json` has a name. Result here: only the status bar container and the title bar have none | Tree |
| Control outside its parent, or two controls overlapping | Compare the rectangles in `tree.json`. Skip the title bar, whose buttons are outside by design | Tree |
| Tab order | Post Tab and compare the identifiers of the focused controls with the expected list | Posted keys |
| Contrast ratio | Most common color against the most different one in a small area. Here the lowest was 6.9:1, for the hint in dark mode. Smoothed edges only lower the result. At least [4.5:1](https://www.w3.org/TR/WCAG22/#contrast-minimum) for text | Picture |
| Clipped text | Measure the text and compare it with the room: `BCM_GETIDEALSIZE`, `GetTextExtentPoint32`, `DT_CALCRECT`. UI Automation does not report clipping, and these messages pass pointers, so they work only inside the process | Window tests, which already do it for the buttons, the filter box and the columns |
| Layout after a scaling or text size change equals that of a new window | Compare rectangles | Window tests |
| Known accessibility rules | [Axe.Windows](https://github.com/microsoft/axe-windows), about names, roles and patterns | User's desktop. Without `--scanrootwindowhandle`, which made the scan fail |
| Right color for a state | Compare a pixel | Window tests |

**Needs judgment:** hierarchy, spacing, whether a name or message makes sense, whether the focus is easy to see, and whether the window looks like part of Windows 11. **Needs a person or Narrator:** what a screen reader says. Narrator [worked on a GitHub runner](https://github.com/almeidajr/ProcessScope/issues/127#issuecomment-8225334664).

## Own script or window tests?

**Reuse both existing tools.** The window tests own the states and everything that must be measured inside the process. winapp owns pictures, trees and input from outside.

What is missing is small: the private desktop launcher, the tree checks of about 15 lines, and the watchdog. They can be one script in the skill. A disabled test for many rows would close the last gap in the states.

## Claude Code, Codex and a locked screen

- **Claude Code:** its PowerShell tool ran on the user's desktop here (**observed**). The routine works from there.
- **Codex:** its older Windows sandbox modes run commands [on a private desktop by default](https://learn.chatgpt.com/docs/windows/windows-sandbox.md) (**documented**). winapp recognizes this. The private desktop routine should therefore work as long as the window and winapp start in the same place. It was not run in Codex. The sandbox may also block the coordination folder of winapp, which then works without taking turns.
- **Computer use** is different in the two tools and is not needed. In Codex it [takes over the foreground](https://learn.chatgpt.com/docs/computer-use.md) on Windows.
- **Locked screen:** real input needs an unlocked desktop. According to winapp, reading the tree, `invoke` and `set-value` do not. Nothing was tried while locked.
- **Several agents:** winapp makes commands that touch the desktop take turns. Set the same `WINAPP_UI_WORKFLOW_ID` for commands that belong together, and end with `winapp ui yield`.

winapp is a separate install (`winget install Microsoft.WinAppCli`) and was already on this PC. It sends usage data unless `WINAPP_CLI_TELEMETRY_OPTOUT` is 1.

## Not verified

- Codex: the routine was not run there.
- A locked screen, Windows Sandbox and display scaling.
- A ProcessScope window started at a larger text size. Only the value that a new process reads was checked.
- Thousands of rows. No existing test or setting shows them.
- Why the posted Menu key did not open the row menu, and why `invoke` did nothing for menu items and headers on the private desktop.
- Popup menus during the light and contrast switches, and whether the contrast theme survives a sign-out.
- Windows.Graphics.Capture from a program of our own.
