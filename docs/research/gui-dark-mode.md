# Dark mode and styling for Win32 common controls

Research for [issue 94](https://github.com/almeidajr/ProcessScope/issues/94), checked on 29 December 2026. It lists options and consequences. It does not choose one.

**Short answer.** Windows documents a dark title bar, theme detection, contrast themes and accent colors. It documents no dark mode for common controls, scroll bars or menus. With documented calls only, a window can become mostly dark, but the list view scroll bar stays light. Complete dark mode needs undocumented theme names, and dark popup menus also need undocumented `uxtheme.dll` functions. Many programs use both, including Microsoft's own, but Microsoft does not promise to keep them.

## Options

"Update risk" means what a Windows update could change without breaking a documented promise.

| Option | Result | Cost to build | Update risk |
| --- | --- | --- | --- |
| **A. Light only** | Standard light window. Contrast themes work through the system. | Lowest. Manifest, system colors and message forwarding. | Lowest. Documented only. |
| **B. Light window, dark title bar** | Dark caption over light content. | One DWM call, plus theme detection. | Low, but it looks unfinished. Microsoft says to use it when the app is [prepared to support dark mode](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-windows-themes#enable-a-dark-mode-title-bar-for-win32-applications). |
| **C. Dark with documented calls only** | Dark title bar, rows, header, status bar and menu bar. The list view scroll bar stays light. | High. The app draws the header, status bar and menus, including hover, pressed, sorted, focused and disabled states, and must restore the accessibility that owner drawing removes. | Low. |
| **D. Undocumented theme names** | As C, but Windows draws the dark scroll bar, header and status bar. Popup menus stay light. | Low to medium. A few `SetWindowTheme` calls, plus fixes for header text and selection. | Medium. An unknown name still returns `S_OK` and gives light parts, so failure is silent and mixed. |
| **E. D plus undocumented functions** | As D, with dark popup menus. | D plus two or three functions loaded by number. | High. A number can come to mean another function, as it did between Windows 10 1809 and 1903. |
| **F. Third-party library** | Broad dark mode, including dialogs. | Low to call, high to own. [win32-darkmodelib](https://github.com/ozone10/win32-darkmodelib/tree/e8ec95ba631462f01e238e63f7d06c1e6829a7a1) has about 12,000 lines in the five source files read, uses undocumented calls and patches import tables for some controls. It is offered under MPL 2.0 with some MIT code. | High, but shared with its other users. |

A dark menu bar is a separate cost in C, D, E and F. Leaving out the menu bar removes it.

Every option needs the common controls version 6 manifest, the Windows 8 or later `supportedOS` entry, contrast theme handling and theme change handling.

## Did Microsoft add documented support?

Not that I could find.

- The Microsoft guide [Support Dark and Light themes in Win32 apps](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-windows-themes), updated on 2 December 2026, covers detection and the title bar. It says Microsoft is "working hard to broaden support for Dark mode" and that it "does not cover specifics of how to repaint and render your app UI".
- `uxtheme.h`, `CommCtrl.h`, `vsstyle.h` and `vssym32.h` are identical in the installed SDK 10.0.26100, [SDK 10.0.28000.3231](https://www.nuget.org/packages/Microsoft.Windows.SDK.CPP/10.0.28000.3231) and [preview SDK 10.0.29648.1000](https://www.nuget.org/packages/Microsoft.Windows.SDK.CPP/10.0.29648.1000-preview). The only dark mode item in the desktop UI headers is `DWMWA_USE_IMMERSIVE_DARK_MODE` in `dwmapi.h`.
- An open [Windows App SDK proposal](https://github.com/microsoft/WindowsAppSDK/issues/6890) from October 2026 would add light and dark detection. A community contributor wrote it. It leaves dark common controls out of scope until Microsoft documents the underlying functions.
- Windows is extending its own dark dialogs. In November 2025, File Explorer's copy, move and delete dialogs got a ["more consistent dark mode"](https://blogs.windows.com/windows-insider/2025/11/17/releasing-windows-11-builds-26100-7296-and-26200-7296-to-the-release-preview-channel/). That post offers no API.

## What is documented

| Part | Documented support | Limit |
| --- | --- | --- |
| Title bar | [`DWMWA_USE_IMMERSIVE_DARK_MODE`](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute) draws the frame dark when the system setting is dark. Border, caption and text colors can also be set. All work from build 22000. | The app must update a custom border color itself, for example when the window is activated. |
| List view | [`LVM_SETBKCOLOR`](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setbkcolor), `LVM_SETTEXTCOLOR`, `LVM_SETTEXTBKCOLOR` and [custom draw](https://learn.microsoft.com/en-us/windows/win32/controls/about-custom-draw) set row colors. [`SetWindowTheme(list, L"Explorer", nullptr)`](https://learn.microsoft.com/en-us/windows/win32/api/uxtheme/nf-uxtheme-setwindowtheme) is Microsoft's own example. | No dark theme name is documented. |
| Header | [Custom draw](https://learn.microsoft.com/en-us/windows/win32/controls/nm-customdraw-header) can change the text color or replace the drawing. | No color message. The header notifies the list view, its parent, so the app must subclass the list view. |
| Scroll bars | None for the bars built into a list view. | [`WM_CTLCOLORSCROLLBAR`](https://learn.microsoft.com/en-us/windows/win32/controls/wm-ctlcolorscrollbar) covers only separate scroll bar controls. It points to flat scroll bars, which [version 6 does not support](https://learn.microsoft.com/en-us/windows/win32/api/commctrl/nf-commctrl-initializeflatsb). |
| Menus | [`MENUINFO.hbrBack`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-menuinfo) sets a background brush. [Owner-drawn items](https://learn.microsoft.com/en-us/windows/win32/menurc/about-menus#owner-drawn-menu-items) let the app draw everything. | No text color setting. Owner-drawn items need [`MSAAMENUINFO`](https://learn.microsoft.com/en-us/windows/win32/api/oleacc/ns-oleacc-msaamenuinfo) to expose their names to assistive technology. |
| Status bar | [`SB_SETBKCOLOR`](https://learn.microsoft.com/en-us/windows/win32/controls/sb-setbkcolor) sets the background. [`SBT_OWNERDRAW`](https://learn.microsoft.com/en-us/windows/win32/controls/sb-settext) lets the parent draw the text. | No text color message. An owner-drawn part stores app data, not text, so [`SB_GETTEXT`](https://learn.microsoft.com/en-us/windows/win32/controls/sb-gettext) cannot return its text. I infer that screen readers would lose it too. |

## What other programs rely on

These sources prove use, not support.

- **Theme names.** `SetWindowTheme` is documented, but names such as `DarkMode_Explorer`, `DarkMode_ItemsView` and `DarkMode_DarkTheme` are not. Microsoft's Windows Forms uses [`DarkMode_Explorer` for lists and `DarkMode_ItemsView` for headers](https://github.com/dotnet/winforms/blob/0bb6a293eb1be9655a25e291e294c853e9bd7b8a/src/System.Windows.Forms/System/Windows/Forms/Controls/ListView/ListView.cs#L4676-L4731). Its dark mode [stopped being experimental in .NET 10](https://learn.microsoft.com/en-us/dotnet/desktop/winforms/whats-new/net100#dark-mode). Its source still warns that some controls [may not render perfectly or meet contrast guidelines](https://github.com/dotnet/winforms/blob/0bb6a293eb1be9655a25e291e294c853e9bd7b8a/src/System.Windows.Forms/System/Windows/Forms/Application.cs#L302-L362).
- **The newest name.** wxWidgets uses `DarkMode_DarkTheme` [from build 26200](https://github.com/wxWidgets/wxWidgets/blob/083d5055dde8f8c098bfe93e07b961534952bf4b/src/msw/darkmode.cpp#L1121-L1124). win32-darkmodelib requires [revision 6899 or later of builds 26100 and 26200](https://github.com/ozone10/win32-darkmodelib/blob/e8ec95ba631462f01e238e63f7d06c1e6829a7a1/src/Darkmodelib.cpp#L931-L955). If they are right, it does not exist on every Windows 11 build.
- **Functions without names.** Programs load some or all of `AllowDarkModeForWindow` (133), `SetPreferredAppMode` (135) and `FlushMenuThemes` (136) from `uxtheme.dll` by ordinal number. Examples are [PowerToys ZoomIt](https://github.com/microsoft/PowerToys/blob/2497df127931d6b9a668f0107304669b0e257580/src/modules/ZoomIt/ZoomIt/Utility.cpp#L67-L82), whose comment calls them "undocumented ordinal exports", [Notepad++](https://github.com/notepad-plus-plus/notepad-plus-plus/blob/89d99ca709cc0f9bc1092f220bc1841bd4d6d7d3/PowerEditor/src/DarkMode/DarkMode.cpp#L296-L316) and [Chromium](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/base/win/dark_mode_support.cc).
- **A past break.** Ordinal 135 was `AllowDarkModeForApp(bool)` in Windows 10 1809 and became `SetPreferredAppMode(enum)` in 1903. The Notepad++ and Chromium code above handles both.
- **Menu bar.** [Notepad++](https://github.com/notepad-plus-plus/notepad-plus-plus/blob/89d99ca709cc0f9bc1092f220bc1841bd4d6d7d3/PowerEditor/src/DarkMode/UAHMenuBar.h) and [System Informer](https://github.com/winsiderss/systeminformer/blob/6e00e611aeba50de1e2ca4ffdd4535a3489f871a/phlib/theme.c#L3349-L3530) draw it by handling undocumented messages, such as 0x0091 and 0x0092. Comments in the Notepad++ header show that parts of the structures are guesses.

## Contrast themes

Documented rules:

- The manifest must list Windows 8 or later. Otherwise Windows [does not use themed controls in the client area](https://learn.microsoft.com/en-us/windows/win32/controls/supporting-high-contrast-themes) under a contrast theme. The same page says to use system colors, not fixed ones.
- Detect the state with [`SPI_GETHIGHCONTRAST`](https://learn.microsoft.com/en-us/windows/win32/winauto/high-contrast-parameter) at startup and on `WM_SYSCOLORCHANGE`.
- Use [`GetSysColor` pairs](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsyscolor), such as `COLOR_WINDOWTEXT` on `COLOR_WINDOW` and `COLOR_HIGHLIGHTTEXT` on `COLOR_HIGHLIGHT`.

Consequence: options C to F must turn off every dark color and theme name while a contrast theme is on. Windows Forms [does this](https://github.com/dotnet/winforms/blob/0bb6a293eb1be9655a25e291e294c853e9bd7b8a/src/System.Windows.Forms/System/Windows/Forms/Application.cs#L507-L517). Option A needs almost no extra work.

## Accent colors

- [`UISettings.GetColorValue`](https://learn.microsoft.com/en-us/uwp/api/windows.ui.viewmanagement.uisettings.getcolorvalue) returns the accent and [six lighter and darker shades](https://learn.microsoft.com/en-us/uwp/api/windows.ui.viewmanagement.uicolortype). `UISettings` is not on the list of [WinRT APIs unsupported in desktop apps](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/winrt-api-desktop-app-support), and it worked in the unpackaged probe below.
- [`DwmGetColorizationColor`](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmgetcolorizationcolor) is not the same value. The probe got `#0078D4` from `UISettings` and `#E3006FC4`, with alpha, from DWM.
- I found no documented list view setting that applies the accent. An accent-colored selection means drawing the selected row, and checking text contrast for any color the user picks.

## Reacting to theme changes

| Signal | Status | Use |
| --- | --- | --- |
| [`UISettings.ColorValuesChanged`](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-windows-themes#know-when-dark-mode-is-enabled) | Documented for this purpose | Light, dark and accent changes. The documentation does not name the thread that runs the handler, so post a message to the window. |
| [`WM_SYSCOLORCHANGE`](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-syscolorchange) | Documented | Check for a contrast theme, recreate brushes and forward it to every common control. |
| [`WM_THEMECHANGED`](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-themechanged) | Documented | Close and reopen theme handles. `SetWindowTheme` also sends it to the control, so the handler must not call `SetWindowTheme` on the same control again. |
| `WM_SETTINGCHANGE` with `"ImmersiveColorSet"` | The message is documented, the string is not | Common shortcut. Windows Terminal notes that it also arrives [on lock and UAC prompts](https://github.com/microsoft/terminal/blob/105bb39c99541ebe0e3a52ba4e8815b6d2bac2b9/src/cascadia/WindowsTerminal/WindowEmperor.cpp#L1248-L1275), so compare the old and new state. |
| `AppsUseLightTheme` registry value | Undocumented | Windows Forms [reads it](https://github.com/dotnet/winforms/blob/0bb6a293eb1be9655a25e291e294c853e9bd7b8a/src/System.Windows.Forms/System/Windows/Forms/Application.cs#L482-L505). The documented choice is to test whether the `UISettings` foreground color is light. |

Following changes while running is optional. Windows Forms [needs a restart](https://github.com/dotnet/winforms/blob/0bb6a293eb1be9655a25e291e294c853e9bd7b8a/src/System.Windows.Forms/System/Windows/Forms/Application.cs#L312-L316).

## Observations on this computer

Windows 11 Pro 26H2, build 26300.10253, with `uxtheme.dll` 10.0.26100.10248, common controls version 6, apps in dark mode, contrast themes off. A throwaway probe drew a menu bar, a three-column list view and a status bar off screen, then captured them with `PrintWindow`. Two runs of its final version gave the same output. One run of an earlier version captured a partly unpainted list, which did not recur. The selected row had no keyboard focus. These are observations of one build, not guarantees.

| Setup | List and scroll bar | Header | Status bar | Menu bar | Popup menu |
| --- | --- | --- | --- | --- | --- |
| No calls | Light | Light | Light | Light | Light |
| Documented calls (C) | Dark rows, light scroll bar | Dark, app-drawn | Dark, app-drawn, with bright borders | Light with only `hbrBack`, dark when owner-drawn | `hbrBack` gave black text on dark gray |
| `DarkMode_Explorer`, `DarkMode_ItemsView` | Dark | Dark with black text | Light | Light | Light |
| `DarkMode_DarkTheme` | Dark, with bright column lines | Dark with black text | Dark | Light | Light |
| Theme names plus functions (E) | Dark | Dark with black text | Dark with `DarkMode_DarkTheme` | Light | Dark |
| A made-up theme name | Dark rows from the color messages, light scroll bar and selection | Light | Light | Light | Light |

Other findings:

- **The functions changed only popup menus.** The main window captures were identical with and without them.
- **Header text needs a fix.** It stayed black, with contrast of about 1.5 to 1 on `#2C2C2C`. Setting white text in header custom draw fixed it and kept the Windows-drawn sort arrow.
- **Selection is weak.** `DarkMode_Explorer` draws an unfocused selected row in `#1B1B1B` on the probe's `#202020` rows, a ratio of 1.06 to 1. `DarkMode_DarkTheme` gave 1.29 to 1. A readable selection needs a different row color or custom draw.
- **`DarkMode_DarkTheme` looks unfinished for lists.** Its hover and selection text colors are pure magenta and yellow in the theme data, although the captured selected row had white text.
- **Combining names worked best.** `DarkMode_Explorer` for the list and `DarkMode_DarkTheme` for the header and status bar, plus header text, left only the menus light.
- **Failure is silent.** The made-up name returned `S_OK`.
- **Switching back worked while running.** Passing `nullptr` names and system colors restored the light look, except for faint column lines in the list.

## Unproven until a prototype

- Contrast themes, and a real change between light, dark and contrast while the program runs. The probe did not change Windows settings.
- Which thread runs `ColorValuesChanged`, and whether a live change flickers.
- Hover, focus, pressed and disabled states in a visible window, including whether the magenta and yellow text colors ever appear.
- Whether a selection color follows a non-default accent.
- Screen reader output for owner-drawn status bar and menu text.
- Drawing cost of custom draw at the refresh rate, and appearance at other display scales.
- Behavior on other Windows 11 builds. `DarkMode_DarkTheme` needs a fallback where it is missing.
- Tooltips, message boxes and other dialogs, which the probe did not cover.
