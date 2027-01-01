# How closely the built-in controls can follow Fluent

Research for [issue 227](https://github.com/almeidajr/ProcessScope/issues/227), checked on 1 January 2027. It builds on the [dark mode research](https://github.com/almeidajr/ProcessScope/blob/1ccb47707b90cd78ae6ef191308430b150659d6e/docs/research/gui-dark-mode.md) and the [visual style decision](https://github.com/almeidajr/ProcessScope/issues/101), and does not repeat them.

## Answer

**Close, without replacing any control.** Shape, size, color and states of the table, header, buttons and filter box can match Fluent almost fully. Three things cannot: the scroll bar, the material of popup menus, and animations.

- **Layout is free of risk.** Taller rows, a taller header, a 32-pixel filter box with centered text and Fluent spacing need only documented messages. That these messages change the row and header height is observed, not promised.
- **Windows already draws some Fluent parts.** The filter box has rounded corners and an accent line when focused. Buttons have rounded corners. The scroll bar thumb is thin and grows under the pointer. The window has rounded corners.
- **The theme's colors are the main gap.** Light buttons, rows and headers turn light blue under the pointer, where Fluent uses a neutral gray. No theme name fixes that in light mode. Custom draw does, and it is documented.
- **Dark buttons use the wrong name today.** `DarkMode_DarkTheme` looks more like Fluent than the current `DarkMode_Explorer`. It adds no new kind of risk, because the header, status line and filter box already use it.
- **Mica behind the controls is not worth it.** Plain controls lose their text on it in light mode. The title bar needs nothing: Windows chooses its material.
- **Custom draw keeps the control.** Keyboard, focus and screen reader support stay, because only the pixels change. Names, roles and states read through Active Accessibility were the same with and without it.
- **Contrast themes** need none of this. Turn all of it off there, as the window does today.

Labels used below:

| Label | Meaning |
| --- | --- |
| **Documented** | Microsoft describes it for Win32, so it should keep working. |
| **Observed** | Seen in the [probes](#probes) on Windows 11 26H2 build 26300.10253 at 100% scaling. Not promised. |
| **Undocumented** | Used by other programs, not described by Microsoft. |

"Fluent" values come from the [Windows design guidance](https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/geometry) and, where that gives no number, from the [WinUI source](https://github.com/microsoft/microsoft-ui-xaml/tree/5864dd487cbbdad78e664bd109df0617b40651a0). WinUI numbers describe what Microsoft ships. They are not rules for Win32.

## Summary per control

| Control | Fit with Fluent | What is missing | Best technique |
| --- | --- | --- | --- |
| Table rows | High | Animation | Custom draw, documented |
| Table header | High | Rounded hover plate, unless drawn | Theme, or custom draw |
| Buttons | High | Fade between states, if custom drawn | `DarkMode_DarkTheme` in dark mode, custom draw in light mode |
| Filter box | High | Clear button | Theme border plus space around the text |
| Status line | High | Nothing important | Theme |
| Popup menus | Medium | Acrylic, 32-pixel items | Leave to Windows |
| Scroll bar | Medium | Overlay that hides when unused, 12-pixel width | Leave to Windows |
| Tooltips | Medium | Padding, acrylic | Theme |
| Title bar | High | Nothing important | Leave to Windows |
| Mica behind controls | Low | Text breaks in light mode | Do not use |

## Table rows

Fluent target, from the WinUI [`TableView`](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/controls/dev/TableView/TableView_themeresources.xaml#L193-L206), the closest match to a process table: rows of at least 24, 32 (standard) or 40 pixels, 12 pixels of space at each side of a cell, 14-pixel text. Corners have a [4-pixel radius](https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/geometry#rounded-corners). Hover and selection are [faint neutral fills with an accent indicator](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/controls/dev/TableView/TableView_themeresources.xaml#L66-L77).

| Aspect | What the list view can do | Label |
| --- | --- | --- |
| Row height | No message sets it. A small image list with images 1 pixel wide and 32 high gave rows of 33 pixels, against 23 before, and moved the text by 1 pixel. [Yue](https://github.com/yue/yue/blob/5ffab9156ecdaff162fed026f84e7cea1079946d/nativeui/win/table_win.cc#L103-L111) does the same. [`LVM_SETIMAGELIST`](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setimagelist) is documented, its effect on the height is not. | Observed |
| Row height, documented way | [`LVS_OWNERDRAWFIXED`](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-window-styles) makes the parent draw whole rows. It gives no advantage over custom draw here and was not tested. | Documented |
| Row colors, fonts | [Custom draw](https://learn.microsoft.com/en-us/windows/win32/controls/about-custom-draw) sets them per row and cell. The window uses this already. | Documented |
| Theme's hover and selection | `Explorer` draws them light blue (`#E5F3FF`, `#CCE8FF` with a `#0078D4` border) and square. Unfocused selection is gray, `#D9D9D9`. `DarkMode_Explorer` uses dark blue and an almost invisible unfocused selection, `#1B1B1B`. | Name `Explorer` [documented](https://learn.microsoft.com/en-us/windows/win32/api/uxtheme/nf-uxtheme-setwindowtheme), colors observed, dark name undocumented |
| Own selection, text still drawn by Windows | In a virtual list (`LVS_OWNERDATA`, as here), painting the row in `CDDS_ITEMPREPAINT` and clearing `CDIS_SELECTED` removed the theme's selection with every theme name tried. In a normal list, it worked only with the default theme. The hover color stayed in both, except with the default theme. | Observed |
| Own hover and selection | Painting background and text and returning [`CDRF_SKIPDEFAULT`](https://learn.microsoft.com/en-us/windows/win32/controls/about-custom-draw) worked with every theme name and both kinds of list. The app must then draw cut-off text, alignment, icons and the focus mark itself. | Documented, result observed |
| Rounded plate, accent indicator | GDI+ draws both with smooth edges in the same handler. | Documented |
| Focus | Windows draws a dotted rectangle. Fluent uses [2 pixels outside and 1 inside](https://learn.microsoft.com/en-us/windows/apps/design/input/guidelines-for-visualfeedback#high-visibility-focus-visuals). Custom draw can replace it. | Documented |
| Process icons | The same small image list can hold them, which also sets the row height. | Documented |
| Disabled | The window never disables the table. `DarkMode_DarkTheme` draws a disabled row red, `#FF212C`, so avoid that name for the list. | Observed |

**If Windows changes this:** without the height effect, rows go back to 23 pixels and nothing else breaks. Without the dark name, the rows keep the app's colors if it draws them, and the scroll bar turns light.

**Keyboard and screen readers:** unchanged. Active Accessibility returned the same name and state for a row in all 32 combinations. The row still has to look selected: Fluent's dark fill (`#FFFFFF` at 6% on `#202020`) reaches only about 1.2 to 1 against the table. Fluent asks for [3 to 1 for interactive parts](https://fluent2.microsoft.design/accessibility), so the accent indicator or an outline is needed, not optional.

## Table header

| Aspect | What the header can do | Label |
| --- | --- | --- |
| Height | Changing the answer to [`HDM_LAYOUT`](https://learn.microsoft.com/en-us/windows/win32/controls/hdm-layout) in a subclass gave 32 pixels instead of 24, and the list moved its rows down. The message is documented as a query. That the list view obeys a changed answer is not. | Observed |
| Dark colors | `DarkMode_DarkTheme`: `#2C2C2C`, dark blue hover (`#124771`) and pressed (`#175B8D`). Text needs white from custom draw, as today. | Undocumented |
| Light colors | White, light blue hover (`#D9EBF9`) and pressed (`#BCDCF4`). Fluent uses [neutral fills](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/controls/dev/TableView/TableView_themeresources.xaml#L89-L94). | Observed |
| Neutral hover | [Header custom draw](https://learn.microsoft.com/en-us/windows/win32/controls/nm-customdraw-header) with `CDRF_SKIPDEFAULT`. The app then also draws the sort arrow and the column lines. | Documented, not tested |
| Sort arrow | Windows draws a small one above the text. Fluent places it beside the text. Only full custom draw moves it. | Observed |

**If Windows changes this:** the height goes back to 24 pixels. Without the dark name, the header turns light, which the window's existing check detects.

**Keyboard and screen readers:** unchanged, because the header still holds its text and sort flag.

## Buttons

Fluent target: [4-pixel corners](https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/geometry#rectangle-ui-elements), [space of 11 pixels at the sides](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/controls/dev/CommonStyles/Button_themeresources.xaml#L152), neutral hover and pressed fills, and [8 pixels between buttons](https://learn.microsoft.com/en-us/windows/apps/design/basics/content-basics#spacing-and-gutters). Use the accent [sparingly](https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/color#accent-color).

| State | Light theme | `DarkMode_Explorer` (today) | `DarkMode_DarkTheme` |
| --- | --- | --- | --- |
| Normal | `#FDFDFD`, gray border | `#333333`, light border | `#333333`, no visible border |
| Hover | `#E0EEF9`, blue border | `#454545` | `#313131` |
| Pressed | `#CCE4F7`, blue border | `#666666` | `#262626` |
| Disabled text | `#838383` | `#CCCCCC`, barely different | `#7C7C7C` |
| Fits Fluent | Shape only | Shape only | Shape, and colors closely |

All values are observed. Both dark names are undocumented. [wxWidgets](https://github.com/wxWidgets/wxWidgets/blob/083d5055dde8f8c098bfe93e07b961534952bf4b/src/msw/darkmode.cpp#L1044-L1054) gives `DarkMode_DarkTheme` to most controls when it exists.

- **Accent or neutral light buttons:** [`NM_CUSTOMDRAW`](https://learn.microsoft.com/en-us/windows/win32/controls/nm-customdraw-button) with `CDRF_SKIPDEFAULT` lets the parent draw the whole button, and [`uItemState`](https://learn.microsoft.com/en-us/windows/win32/api/commctrl/ns-commctrl-nmcustomdraw) still reports hover, pressed, focused and disabled. **Documented.** Any color that the user picks as accent needs a contrast check, or the ready-made shades from [`UISettings`](https://learn.microsoft.com/en-us/uwp/api/windows.ui.viewmanagement.uicolortype).
- **`BS_OWNERDRAW`** gives the same look, but it [replaces the button style](https://learn.microsoft.com/en-us/windows/win32/controls/button-styles) and turns custom draw off. Custom draw can fall back to the theme for one state or one contrast theme. **Documented.** Prefer custom draw.
- **Focus:** the theme draws a dotted rectangle, only after keyboard use. Custom draw can draw Fluent's ring instead. Leave room for it inside the button.
- **Icons:** [`BCM_SETIMAGELIST`](https://learn.microsoft.com/en-us/windows/win32/controls/bcm-setimagelist) puts a bitmap beside the text, per state. **Documented**, not tested. A glyph from Segoe Fluent Icons must first become a bitmap, or be drawn in custom draw.
- **Precedent:** the .NET 11 style of Windows Forms [draws rounded buttons with a focus ring itself](https://github.com/dotnet/winforms/blob/79c970a32f060f93eb7c7db3f0c9f03d9e337043/src/System.Windows.Forms/System/Windows/Forms/Controls/Buttons/ButtonInternal/DarkMode/ModernButtonDarkModeRenderer.cs). Microsoft needed its own drawing for this too.

**If Windows changes this:** without the dark name, buttons turn light. The window's check looks only at the header, so extend it to the button text color, which is white with the real name and black with a made-up one.

**Keyboard and screen readers:** theme-drawn, custom-drawn and owner-drawn buttons all reported the push button role, name, state and default action.

## Filter box

Fluent target: [32 pixels high](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/dxaml/xcp/dxaml/themes/generic.xaml#L96), 10 pixels before the text, 4-pixel corners, a stronger line at the bottom that turns to the [accent color when focused](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/controls/dev/CommonStyles/TextBox_themeresources.xaml#L57-L65), and a [clear button](https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/text-box).

| Aspect | What the edit control can do | Label |
| --- | --- | --- |
| Border and accent line | The default theme draws them: a focus line of `#0067C0` in light mode. `DarkMode_DarkTheme` uses `#4CC2FF`. Both are the matching shades of the default accent. | Observed, dark name undocumented |
| Following the accent | The theme part is a stored picture, so I expect these colors not to follow another accent. Not verified. | Inferred |
| Height | A single-line edit control puts its text at the top. [`WM_NCCALCSIZE`](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-nccalcsize) in a subclass adds space around the text, and [`WM_NCPAINT`](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-ncpaint) draws the theme's own border around it. This gave a correct box of 32 pixels with centered text. | Documented messages, result observed |
| Clicks in the added space | The subclass must answer `WM_NCHITTEST` with `HTCLIENT`. The effect of a real click was not tested. | Documented |
| Colors | [`WM_CTLCOLOREDIT`](https://learn.microsoft.com/en-us/windows/win32/controls/wm-ctlcoloredit). In dark mode, the theme fills `#2C2C2C` and, when focused, `#212121`, so the text background must match the state. Today the window uses `#202020`, which hides the theme's fill. | Documented |
| Hint | [`EM_SETCUEBANNER`](https://learn.microsoft.com/en-us/windows/win32/controls/em-setcuebanner), used today. | Documented |
| Clear button | Not part of the control. It needs a second button, which the keyboard and screen readers must also reach. Escape clears the box today. | Documented |

Windows Forms does the same for its text boxes: it [adds the space in `WM_NCCALCSIZE`](https://github.com/dotnet/winforms/blob/79c970a32f060f93eb7c7db3f0c9f03d9e337043/src/System.Windows.Forms/System/Windows/Forms/Controls/TextBox/TextBoxBase.cs#L2534-L2545) and [draws the frame and accent line in `WM_NCPAINT`](https://github.com/dotnet/winforms/blob/79c970a32f060f93eb7c7db3f0c9f03d9e337043/src/System.Windows.Forms/System/Windows/Forms/Controls/TextBox/TextBoxBase.cs#L2789-L2795).

**If Windows changes this:** without the dark name, the border turns light. Nothing else depends on it.

**Keyboard and screen readers:** role and value stayed the same with the subclass. The accessible name is still the app's job.

## Status line and message bar

- The status line has no Fluent counterpart. With `DarkMode_DarkTheme` it matches the header, `#2C2C2C`. **Undocumented.** Without the name it turns light. [`SB_SETBKCOLOR`](https://learn.microsoft.com/en-us/windows/win32/controls/sb-setbkcolor) is documented, but no message sets the text color.
- A static text control could replace it, since [`WM_CTLCOLORSTATIC`](https://learn.microsoft.com/en-us/windows/win32/controls/wm-ctlcolorstatic) sets both colors. **Documented.** It removes one use of the undocumented name, but also the status bar role and the size grip.
- The message bar is already drawn by the app and follows the [InfoBar](https://learn.microsoft.com/en-us/windows/apps/design/controls/infobar) colors. Only its 4-pixel corners differ, and they don't fit a bar that reaches the window edges.

## Popup menus

Fluent target: 8-pixel corners, [acrylic](https://learn.microsoft.com/en-us/windows/apps/design/style/acrylic#transient-surfaces), items with a [4-pixel margin and 4 to 9 pixels above and below the text](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/controls/dev/CommonStyles/MenuFlyout_themeresources.xaml#L256-L261), and [16-pixel icons](https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/menus#icons).

| Aspect | What the menu can do | Label |
| --- | --- | --- |
| Shape and dark colors | A dark menu had rounded corners, a neutral `#2C2C2C` background, a neutral `#353535` hover and a separator with space around it. Nothing had to be drawn. | Observed |
| Dark mode | Only with `uxtheme.dll` functions 135 and 136, as [decided before](https://github.com/almeidajr/ProcessScope/issues/101). | Undocumented |
| Item height | 22 pixels. Taller items need [owner drawing](https://learn.microsoft.com/en-us/windows/win32/menurc/about-menus#owner-drawn-menu-items). | Observed |
| Acrylic | No documented setting for a standard menu. | |
| Icons | Bitmaps through [`MENUITEMINFO.hbmpItem`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-menuiteminfow). | Documented, not tested |

Owner drawing costs the most here. The app must draw every state, and give each item an [`MSAAMENUINFO`](https://learn.microsoft.com/en-us/windows/win32/api/oleacc/ns-oleacc-msaamenuinfo) so that screen readers can read its name. It gains 10 pixels of height per item.

**If Windows changes this:** without the functions, menus turn light and keep working. If a number gets another meaning, the program could misbehave, which is an accepted risk.

## Scroll bar

Fluent target: [12 pixels wide](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/controls/dev/CommonStyles/ScrollBar_themeresources.xaml#L180-L190), a thin indicator that [grows under the pointer](https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/scroll-controls) and shrinks again.

- The theme already draws a thin thumb at rest and a wide, round one under the pointer. **Observed.**
- It keeps a 17-pixel track in `#F0F0F0`, or `#171717` with either dark name. Dark is **undocumented**.
- No documented call changes the color or width of a scroll bar that belongs to a list view. [`WM_CTLCOLORSCROLLBAR`](https://learn.microsoft.com/en-us/windows/win32/controls/wm-ctlcolorscrollbar) covers only separate scroll bars.
- Hiding it and adding a drawn one would replace a control, which the map rules out.

**If Windows changes this:** the bar turns light on a dark table. This is the one visible failure that the app cannot repair with documented calls.

## Tooltips

The window creates no tooltips today. `LVS_EX_LABELTIP` would show names that are [cut off in the first column](https://learn.microsoft.com/en-us/windows/win32/controls/extended-list-view-styles).

- Fluent target: [4-pixel corners](https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/geometry#flyout-and-overlay-ui-elements), [12-pixel text, 9 pixels at the sides, at most 320 pixels wide](https://github.com/microsoft/microsoft-ui-xaml/blob/5864dd487cbbdad78e664bd109df0617b40651a0/controls/dev/CommonStyles/ToolTip_themeresources.xaml#L76-L77).
- The light theme draws rounded corners on `#F9F9F9`. **Observed.**
- In dark mode, `DarkMode_Explorer` draws square corners and `DarkMode_DarkTheme` rounded ones, both white on `#2B2B2B`. **Undocumented.** [win32-darkmodelib](https://github.com/ozone10/win32-darkmodelib/blob/e8ec95ba631462f01e238e63f7d06c1e6829a7a1/src/Darkmodelib.cpp#L2891-L2936) and [System Informer](https://github.com/winsiderss/systeminformer/blob/6e00e611aeba50de1e2ca4ffdd4535a3489f871a/phlib/theme.c#L3921-L3925) fetch the tooltip of a list view and theme it separately.
- `TTM_SETMAXTIPWIDTH` and `TTM_SETMARGIN` set width and space. `TTM_SETTIPBKCOLOR` [has no effect with visual styles](https://learn.microsoft.com/en-us/windows/win32/controls/ttm-settipbkcolor). **Documented.**

**If Windows changes this:** tooltips turn light and stay readable.

## Title bar, corners and materials

| Aspect | Result | Label |
| --- | --- | --- |
| Rounded window corners | [Automatic](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-rounded-corners) for a standard frame, and off when maximized or snapped. Do nothing. | Documented |
| Dark title bar | `DWMWA_USE_IMMERSIVE_DARK_MODE`, used today. | [Documented](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute) |
| Material in the title bar | The default, [`DWMSBT_AUTO`](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwm_systembackdrop_type), lets Windows apply the material behind a standard title bar. Mica is the [default title bar background](https://learn.microsoft.com/en-us/windows/apps/design/basics/titlebar-design). | Documented |
| One color for title bar and command bar | `DWMWA_CAPTION_COLOR` and `DWMWA_TEXT_COLOR`. This gives up the material and the inactive color, and the app must reset both for contrast themes. | Documented |
| Mica behind the command bar | `DWMWA_SYSTEMBACKDROP_TYPE` plus [`DwmExtendFrameIntoClientArea`](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmextendframeintoclientarea) works from build 22621. | Documented |
| Controls on top of Mica | **In light mode, the text of buttons and the filter box vanished.** In dark mode, text was readable, but the filter box got a lighter patch behind it. | Observed |

Windows shows the material where [pixels have an alpha of 0](https://learn.microsoft.com/en-us/windows/win32/dwm/customframe), and GDI text leaves it at 0. The documented cure is to paint into a buffer and [make it opaque](https://learn.microsoft.com/en-us/windows/win32/api/uxtheme/nf-uxtheme-bufferedpaintsetalpha). Every control on the material would need this for each kind of painting, including the caret and typing. I did not test it. win32-darkmodelib extends Mica [only in dark mode](https://github.com/ozone10/win32-darkmodelib/blob/e8ec95ba631462f01e238e63f7d06c1e6829a7a1/src/Darkmodelib.cpp#L2745-L2772), which fits this result.

Microsoft's [Mica guide for Win32](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-mica-win32) uses the Windows App SDK instead. [ADR 0001](../adr/0001-use-win32-and-the-built-in-common-controls-for-the-gui.md) rejected its runtime.

## Contrast themes

- Use [only system colors](https://learn.microsoft.com/en-us/windows/win32/controls/supporting-high-contrast-themes), in the [documented pairs](https://learn.microsoft.com/en-us/windows/apps/design/accessibility/high-contrast-themes#contrast-colors). Do not apply dark theme names, accent fills or materials.
- Custom draw must return to the default there. A rounded plate in system colors is allowed, but it is one more state to test.
- Sizes can stay: row height, header height and the space in the filter box do not depend on color. The filter box subclass must be checked, because it asks the theme for its border.
- Hover, pressed and selected rows all use [`COLOR_HIGHLIGHT`](https://learn.microsoft.com/en-us/windows/apps/design/accessibility/high-contrast-themes) in Fluent.
- The current window [passed in one contrast theme](gui-final-checks.md#checks-on-the-desktop). None of the new techniques were seen in one.

## Accent color

Windows applies the accent by itself only in the filter box line, and perhaps only the default blue. Everything else is the app's choice through custom draw. Good places are the selection indicator, one primary button at most, and the focused filter box. [Issue 101](https://github.com/almeidajr/ProcessScope/issues/101) decided not to use the accent, so a selection indicator would change that decision.

## Variants for the prototype

| Variant | Content | New risk |
| --- | --- | --- |
| **0. Current** | For comparison. | None |
| **1. Documented only** | 32-pixel rows and header, 32-pixel filter box, Fluent spacing, custom-drawn rows and buttons. No undocumented name or function, so dark mode keeps a light scroll bar and light menus. | Lowest |
| **2. Better theme use** | Current theme names, `DarkMode_DarkTheme` also for buttons, and the sizes of variant 1. Windows draws all states, so light mode keeps its blue hover. | None new |
| **3. Full restyling** | Variant 2, plus custom-drawn rows (rounded neutral plate, accent indicator, Fluent focus ring) and neutral light buttons. | More own drawing code |
| **4. With Mica** | Variant 3, plus Mica behind the command bar with buffered painting. | High, for little gain |

Try 24 and 32 pixels for the rows in variants 2 and 3. Today about 27 rows fit in the window. At 33 pixels, about 18 would. Density is a strength of a process viewer, and WinUI offers 24 pixels too.

I would start from variant 3 and skip variant 4 unless the developer wants to see it.

## Not verified

- Contrast themes with any new technique.
- Real mouse input. Hover and pressed states came from theme parts, `LVM_SETHOTITEM` and `BM_SETSTATE`.
- Display scales other than 100%, text size above 100%, and other Windows builds.
- Whether the theme's accent lines follow an accent other than the default blue.
- A light popup menu. The previous prototype showed one.
- UI Automation and real screen readers. Only Active Accessibility was read.
- The cost of custom drawing at the refresh rate.
- Buffered painting of controls on Mica.

## Probes

All used common controls version 6 on Windows 11 Pro 26H2, build 26300.10253, `uxtheme.dll` 10.0.26100.10248, with apps in dark mode, the default accent and 100% scaling. They changed no Windows setting. Windows were placed off screen and captured with `PrintWindow`. Build with `cl /std:c++latest /EHsc /utf-8 <file>`.

The popup menu and the first look at Mica came from an earlier run on screen. That part is left out, because it copied a part of the screen.

For the normal list, `rows.cpp` ran again without `LVS_OWNERDATA` and with inserted rows.

<details>
<summary>common.h, shared by all</summary>

```cpp
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <vsstyle.h>
#include <vssym32.h>
#include <dwmapi.h>
#include <oleacc.h>
#include <algorithm>
namespace Gdiplus{using std::min;using std::max;}
#include <gdiplus.h>
#include <cstdio>
#include <string>
#pragma comment(lib,"user32")
#pragma comment(lib,"gdi32")
#pragma comment(lib,"ole32")
#pragma comment(lib,"oleaut32")
#pragma comment(lib,"oleacc")
#pragma comment(lib,"comctl32")
#pragma comment(lib,"uxtheme")
#pragma comment(lib,"dwmapi")
#pragma comment(lib,"gdiplus")
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
constexpr COLORREF C(unsigned v){return RGB(v>>16&255,v>>8&255,v&255);}
inline void save(HBITMAP b,const wchar_t*f){CLSID png;CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}",&png);Gdiplus::Bitmap(b,nullptr).Save(f,&png);}
```

</details>

<details>
<summary>theme.cpp: theme parts in every state</summary>

```cpp
// Draws the parts of each theme name in every state, and prints fill, edge, corner and text colors.
#include "common.h"
struct part{const wchar_t*cls;int part;int from,to;const char*name;int w,h;};
part parts[]={{L"Button",BP_PUSHBUTTON,1,5,"button normal/hot/pressed/disabled/default",80,32},{L"Edit",EP_EDITBORDER_NOSCROLL,1,4,"edit normal/hot/focused/disabled",80,32},
{L"ListView",LVP_LISTITEM,1,6,"row normal/hot/selected/disabled/unfocused/hotselected",80,32},{L"Header",HP_HEADERITEM,1,6,"header normal/hot/pressed/sorted/sortedhot/sortedpressed",80,32},
{L"ScrollBar",SBP_THUMBBTNVERT,1,5,"thumb normal/hot/pressed/disabled/hover",17,40},{L"ScrollBar",SBP_ARROWBTN,1,4,"arrow up",17,17},{L"ScrollBar",SBP_LOWERTRACKVERT,1,1,"track",17,40},
{L"Tooltip",TTP_STANDARD,1,1,"tooltip",80,32},{L"Menu",MENU_POPUPITEM,1,4,"menu item normal/hot/disabled/disabledhot",80,24},{L"Menu",MENU_POPUPBACKGROUND,0,0,"menu background",80,24},{L"Status",SP_PANE,0,0,"status pane",80,24}};
const wchar_t*names[]={L"",L"Explorer::",L"ItemsView::",L"DarkMode_Explorer::",L"DarkMode_ItemsView::",L"DarkMode_CFD::",L"DarkMode_DarkTheme::",L"DarkMode_Bogus::"};
int main(){SetProcessDPIAware();ULONG_PTR t;Gdiplus::GdiplusStartupInput gi;Gdiplus::GdiplusStartup(&t,&gi,0);
 const int W=1750,H=8*100;auto s=GetDC(0);auto dc=CreateCompatibleDC(s);auto bmp=CreateCompatibleBitmap(s,W,H);SelectObject(dc,bmp);SetBkMode(dc,TRANSPARENT);
 int row=0;for(auto n:names){bool d=wcsncmp(n,L"Dark",4)==0;RECT r{0,row*100,W,row*100+100};COLORREF bg=d?C(0x202020):C(0xFFFFFF);auto b=CreateSolidBrush(bg);FillRect(dc,&r,b);SetTextColor(dc,d?C(0xFFFFFF):0);TextOutW(dc,4,r.top+2,n,(int)wcslen(n));
  printf("== %ls\n",*n?n:L"(default)");int x=4;for(auto&p:parts){auto th=OpenThemeData(nullptr,(std::wstring(n)+p.cls).c_str());printf(" %-62s",p.name);if(!th){puts(" no handle");continue;}
   for(int st=p.from;st<=p.to;st++){RECT q{x,r.top+28,x+p.w/(p.w>20?2:1)+ (p.w>20?10:0),r.top+28+p.h};DrawThemeBackground(th,dc,p.part,st,&q,nullptr);int cx=(q.left+q.right)/2,cy=(q.top+q.bottom)/2;auto h=[&](int X,int Y){auto c=GetPixel(dc,X,Y);return (GetRValue(c)<<16)|(GetGValue(c)<<8)|GetBValue(c);};COLORREF tc=0;HRESULT hr=GetThemeColor(th,p.part,st,TMT_TEXTCOLOR,&tc);
    printf(" [%06X e%06X c%06X b%06X",h(cx,cy),h(cx,q.top),h(q.left,q.top),h(cx,q.bottom-1));if(hr==S_OK)printf(" t%02X%02X%02X",GetRValue(tc),GetGValue(tc),GetBValue(tc));printf("]");x+=q.right-q.left+4;}
   puts("");CloseThemeData(th);x+=6;}DeleteObject(b);row++;}
 save(bmp,L"theme.png");}
```

</details>

<details>
<summary>rows.cpp: ways to replace the row highlight in a virtual list</summary>

```cpp
// Off screen: which ways replace the theme's row highlight in a virtual list?
#include "common.h"
bool dark;int way;HWND list_;HFONT font;int paints;
COLORREF bg(){return dark?C(0x202020):C(0xFFFFFF);}COLORREF fg(){return dark?C(0xFFFFFF):C(0);}
const wchar_t*text(int i,int j){return j?L"1,204.5":i==2?L"selected.exe":i==3?L"hot.exe":L"explorer.exe";}
void back(HDC dc,int i){RECT r;ListView_GetItemRect(list_,i,&r,LVIR_BOUNDS);auto b=CreateSolidBrush(i==2||i==3?C(0xFF00FF):bg());FillRect(dc,&r,b);DeleteObject(b);}
LRESULT draw(NMLVCUSTOMDRAW*c){auto&n=c->nmcd;int i=(int)n.dwItemSpec;switch(n.dwDrawStage){case CDDS_PREPAINT:return CDRF_NOTIFYITEMDRAW;
 case CDDS_ITEMPREPAINT:paints++;back(n.hdc,i);c->clrText=fg();c->clrTextBk=CLR_NONE;if(way!=3)n.uItemState&=~(CDIS_SELECTED|CDIS_HOT|CDIS_FOCUS);
  if(way==2){for(int j=0;j<3;j++){RECT r;ListView_GetSubItemRect(list_,i,j,LVIR_LABEL,&r);r.left+=6;r.right-=6;SetBkMode(n.hdc,TRANSPARENT);SetTextColor(n.hdc,fg());DrawText(n.hdc,text(i,j),-1,&r,(j?DT_RIGHT:DT_LEFT)|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);}return CDRF_SKIPDEFAULT;}
  return way==1?CDRF_NOTIFYSUBITEMDRAW|CDRF_NEWFONT:CDRF_NEWFONT;
 case CDDS_ITEMPREPAINT|CDDS_SUBITEM:c->clrText=fg();c->clrTextBk=CLR_NONE;n.uItemState&=~(CDIS_SELECTED|CDIS_HOT|CDIS_FOCUS);return CDRF_NEWFONT;}return 0;}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){if(m==WM_NOTIFY){auto n=(NMHDR*)l;if(n->hwndFrom==list_&&n->code==NM_CUSTOMDRAW)return draw((NMLVCUSTOMDRAW*)l);if(n->code==LVN_GETDISPINFO){auto d=(NMLVDISPINFO*)l;if(d->item.mask&LVIF_TEXT)wcscpy_s(d->item.pszText,d->item.cchTextMax,text(d->item.iItem,d->item.iSubItem));}}return DefWindowProc(h,m,w,l);}
void pump(int ms){auto e=GetTickCount64()+ms;MSG m;while(GetTickCount64()<e){while(PeekMessage(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessage(&m);}Sleep(5);}}
int main(){ULONG_PTR t;Gdiplus::GdiplusStartupInput gi;Gdiplus::GdiplusStartup(&t,&gi,0);CoInitialize(0);INITCOMMONCONTROLSEX ic{sizeof ic,ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&ic);WNDCLASS wc{};wc.lpfnWndProc=proc;wc.lpszClassName=L"rowprobe";RegisterClass(&wc);font=CreateFont(-14,0,0,0,400,0,0,0,1,0,0,5,0,L"Segoe UI Variable Text");
 const char*ways[]={"clear state per row","clear state per row and cell","skip default, draw text","state kept"};
 struct{const wchar_t*name;bool dark;}themes[]={{nullptr,false},{L"Explorer",false},{L"DarkMode_Explorer",true},{L"DarkMode_DarkTheme",true}};
 for(auto&th:themes)for(way=0;way<4;way++){dark=th.dark;auto h=CreateWindowEx(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"rowprobe",L"Row probe",WS_POPUP,-6000,100,500,200,0,0,0,0);
  list_=CreateWindow(WC_LISTVIEW,L"",WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_OWNERDATA|LVS_SHOWSELALWAYS|LVS_SINGLESEL,0,0,500,200,h,0,0,0);SendMessage(list_,WM_SETFONT,(WPARAM)font,0);SetWindowTheme(list_,th.name,0);ListView_SetExtendedListViewStyle(list_,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);ListView_SetBkColor(list_,bg());
  ListView_SetImageList(list_,ImageList_Create(1,32,ILC_COLOR32,0,1),LVSIL_SMALL);for(int i=0;i<3;i++){LVCOLUMN c{LVCF_WIDTH|LVCF_TEXT|LVCF_FMT};c.cx=150;c.pszText=(LPWSTR)L"Column";c.fmt=i?LVCFMT_RIGHT:0;ListView_InsertColumn(list_,i,&c);}ListView_SetItemCount(list_,40);ListView_SetItemState(list_,2,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  ShowWindow(h,SW_SHOWNOACTIVATE);SetFocus(list_);ListView_SetHotItem(list_,3);RedrawWindow(h,0,0,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);pump(250);DwmFlush();ListView_SetHotItem(list_,3);UpdateWindow(list_);
  auto s=GetDC(0);auto dc=CreateCompatibleDC(s);auto b=CreateCompatibleBitmap(s,500,200);SelectObject(dc,b);PrintWindow(h,dc,0);RECT r;ListView_GetItemRect(list_,2,&r,LVIR_BOUNDS);auto px=[&](int y){auto c=GetPixel(dc,200,y);return (GetRValue(c)<<16)|(GetGValue(c)<<8)|GetBValue(c);};
  IAccessible*a=0;BSTR nm=0;VARIANT v,st{};v.vt=VT_I4;v.lVal=3;if(AccessibleObjectFromWindow(list_,OBJID_CLIENT,IID_IAccessible,(void**)&a)==S_OK){a->get_accName(v,&nm);a->get_accState(v,&st);}
  printf("%-20ls %-30s row %ld selected %06X hot %06X other %06X | msaa '%ls' %lX\n",th.name?th.name:L"(default)",ways[way],r.bottom-r.top,px(r.top+5),px(r.bottom+5),px(r.top-10),nm?nm:L"",st.lVal);
  if(way==2){wchar_t f[64];swprintf(f,64,L"rows-%ls.png",th.name?th.name:L"default");save(b,f);}DestroyWindow(h);}
}

```

</details>

<details>
<summary>win.cpp: whole window with theme names, restyling and Mica</summary>

```cpp
// Variants: 0 = theme names as ProcessScope uses them, 1 = plus documented restyling, 2 = 1 with Mica behind the command bar.
#include "common.h"
bool dark;int variant;HWND top_,pb,pb2,pb3,ed,ed2,list_,stat_,tip,ownbtn;HFONT font,icon;int toph=40;
COLORREF bg(){return dark?C(0x202020):C(0xFFFFFF);}COLORREF fg(){return dark?C(0xFFFFFF):C(0x000000);}COLORREF accent(){return dark?C(0x4CC2FF):C(0x0067C0);}
Gdiplus::Color G(COLORREF c,BYTE a=255){return Gdiplus::Color(a,GetRValue(c),GetGValue(c),GetBValue(c));}
void round_(HDC dc,RECT r,float rad,Gdiplus::Color fill,Gdiplus::Color line,float w=1){Gdiplus::Graphics g(dc);g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);Gdiplus::GraphicsPath p;float x=r.left+w/2,y=r.top+w/2,W=r.right-r.left-w,H=r.bottom-r.top-w,d=rad*2;
 p.AddArc(x,y,d,d,180,90);p.AddArc(x+W-d,y,d,d,270,90);p.AddArc(x+W-d,y+H-d,d,d,0,90);p.AddArc(x,y+H-d,d,d,90,90);p.CloseFigure();Gdiplus::SolidBrush b(fill);g.FillPath(&b,&p);Gdiplus::Pen n(line,w);g.DrawPath(&n,&p);}
int states_logged;
LRESULT row(NMLVCUSTOMDRAW*c){auto&n=c->nmcd;switch(n.dwDrawStage){case CDDS_PREPAINT:return CDRF_NOTIFYITEMDRAW;
 case CDDS_ITEMPREPAINT:{c->clrText=fg();if(!variant){c->clrTextBk=bg();return CDRF_NEWFONT;}
  bool sel=ListView_GetItemState(list_,n.dwItemSpec,LVIS_SELECTED),hot=ListView_GetHotItem(list_)==(int)n.dwItemSpec,foc=GetFocus()==list_;RECT r;ListView_GetItemRect(list_,(int)n.dwItemSpec,&r,LVIR_BOUNDS);
  auto b=CreateSolidBrush(n.dwItemSpec==1?(dark?C(0x1E4226):C(0xDDF4DD)):bg());FillRect(n.hdc,&r,b);DeleteObject(b);
  if(sel||hot){RECT q{r.left+4,r.top+2,r.right-4,r.bottom-2};round_(n.hdc,q,4,G(dark?C(0xFFFFFF):0,sel?(dark?24:18):(dark?15:9)),G(sel&&foc?fg():bg(),sel&&foc?255:0));
   if(sel){RECT a{r.left+4,(r.top+r.bottom)/2-8,r.left+7,(r.top+r.bottom)/2+8};round_(n.hdc,a,1.0f,G(accent()),G(accent()),1);}}
  c->clrTextBk=CLR_NONE;n.uItemState&=~(CDIS_SELECTED|CDIS_HOT|CDIS_FOCUS);return CDRF_NEWFONT;}}return CDRF_DODEFAULT;}
LRESULT button(NMCUSTOMDRAW*n){if(variant==0||n->hdr.hwndFrom!=pb3)return CDRF_DODEFAULT; // accent button
 if(n->dwDrawStage!=CDDS_PREPAINT)return CDRF_DODEFAULT;printf("  custom draw of button, state %X\n",n->uItemState);auto b=CreateSolidBrush(bg());FillRect(n->hdc,&n->rc,b);DeleteObject(b);round_(n->hdc,n->rc,4,G(accent()),G(accent()));wchar_t t[64];GetWindowText(n->hdr.hwndFrom,t,64);SetBkMode(n->hdc,TRANSPARENT);SetTextColor(n->hdc,dark?0:C(0xFFFFFF));DrawText(n->hdc,t,-1,&n->rc,DT_CENTER|DT_VCENTER|DT_SINGLELINE);return CDRF_SKIPDEFAULT;}
LRESULT CALLBACK lsub(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){if(m==WM_NOTIFY&&dark){auto n=(NMCUSTOMDRAW*)l;if(n->hdr.code==NM_CUSTOMDRAW){if(n->dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;SetTextColor(n->hdc,fg());return CDRF_DODEFAULT;}}return DefSubclassProc(h,m,w,l);}
LRESULT CALLBACK hsub(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){auto r=DefSubclassProc(h,m,w,l);if(m==HDM_LAYOUT&&variant){auto p=(HDLAYOUT*)l;p->pwpos->cy=32;p->prc->top=32;}return r;}
// Keeps the edit control. Adds space above the text, and lets the theme draw the whole box.
LRESULT CALLBACK esub(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
 if(m==WM_NCCALCSIZE&&w){auto r=(RECT*)l;r->top+=6;r->bottom-=6;r->left+=10;r->right-=10;return 0;}
 if(m==WM_NCHITTEST)return HTCLIENT;
 if(m==WM_SETFOCUS||m==WM_KILLFOCUS){auto r=DefSubclassProc(h,m,w,l);RedrawWindow(h,0,0,RDW_FRAME|RDW_INVALIDATE);return r;}
 if(m==WM_NCPAINT){auto dc=GetWindowDC(h);RECT r;GetWindowRect(h,&r);RECT q{0,0,r.right-r.left,r.bottom-r.top};ExcludeClipRect(dc,10,6,q.right-10,q.bottom-6);auto th=OpenThemeData(h,L"Edit");auto b=CreateSolidBrush(bg());FillRect(dc,&q,b);DeleteObject(b);DrawThemeBackground(th,dc,EP_EDITBORDER_NOSCROLL,GetFocus()==h?EPSN_FOCUSED:EPSN_NORMAL,&q,0);CloseThemeData(th);ReleaseDC(h,dc);return 0;}
 return DefSubclassProc(h,m,w,l);}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){switch(m){
 case WM_NOTIFY:{auto n=(NMHDR*)l;if(n->code==NM_CUSTOMDRAW){if(n->hwndFrom==list_)return row((NMLVCUSTOMDRAW*)l);if(n->hwndFrom==pb||n->hwndFrom==pb2||n->hwndFrom==pb3)return button((NMCUSTOMDRAW*)l);}break;}
 case WM_ERASEBKGND:{RECT r;GetClientRect(h,&r);auto b=CreateSolidBrush(bg());FillRect((HDC)w,&r,b);DeleteObject(b);if(variant==2){RECT t{0,0,r.right,toph};FillRect((HDC)w,&t,(HBRUSH)GetStockObject(BLACK_BRUSH));}return 1;}
 case WM_CTLCOLOREDIT:{COLORREF k=variant?(dark?(GetFocus()==(HWND)l?C(0x212121):C(0x2C2C2C)):C(0xFFFFFF)):bg();SetTextColor((HDC)w,fg());SetBkColor((HDC)w,k);SetDCBrushColor((HDC)w,k);return(LRESULT)GetStockObject(DC_BRUSH);}
 case WM_CTLCOLORBTN:if(variant==2)return(LRESULT)GetStockObject(BLACK_BRUSH);SetDCBrushColor((HDC)w,bg());return(LRESULT)GetStockObject(DC_BRUSH);
 case WM_DRAWITEM:{auto d=(DRAWITEMSTRUCT*)l;round_(d->hDC,d->rcItem,4,G(accent()),G(accent()));return TRUE;}
 }return DefWindowProc(h,m,w,l);}
void pump(int ms){auto e=GetTickCount64()+ms;MSG m;while(GetTickCount64()<e){while(PeekMessage(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessage(&m);}Sleep(5);}}
void print(HWND h,const wchar_t*f){RECT r;GetWindowRect(h,&r);auto s=GetDC(0);auto dc=CreateCompatibleDC(s);auto b=CreateCompatibleBitmap(s,r.right-r.left,r.bottom-r.top);SelectObject(dc,b);PrintWindow(h,dc,PW_RENDERFULLCONTENT);save(b,f);DeleteDC(dc);DeleteObject(b);ReleaseDC(0,s);}
void acc(const char*t,HWND h,int child=0){IAccessible*a=0;if(AccessibleObjectFromWindow(h,OBJID_CLIENT,IID_IAccessible,(void**)&a)!=S_OK)return;VARIANT v;v.vt=VT_I4;v.lVal=child;VARIANT r{},s{};BSTR n=0,d=0,x=0;a->get_accName(v,&n);a->get_accRole(v,&r);a->get_accState(v,&s);a->get_accDefaultAction(v,&d);a->get_accValue(v,&x);printf("  msaa %-22s name '%ls' role %ld state %lX action '%ls' value '%ls'\n",t,n?n:L"",r.lVal,s.lVal,d?d:L"",x?x:L"");a->Release();}
void run(){font=CreateFont(-14,0,0,0,400,0,0,0,1,0,0,5,0,L"Segoe UI Variable Text");toph=variant?48:40;
 auto h=top_=CreateWindowEx(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"fluentprobe",L"Fluent probe",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,-6000,120,820,470,0,0,0,0);BOOL on=dark;DwmSetWindowAttribute(h,DWMWA_USE_IMMERSIVE_DARK_MODE,&on,4);
 auto mk=[&](const wchar_t*c,const wchar_t*t,DWORD s,int x,int y,int W,int H,DWORD ex=0){auto k=CreateWindowEx(ex,c,t,WS_CHILD|WS_VISIBLE|s,x,y,W,H,h,0,0,0);SendMessage(k,WM_SETFONT,(WPARAM)font,0);return k;};
 int y=variant?8:4;pb=mk(L"BUTTON",L"&Pause",WS_TABSTOP,8,y,90,32);pb2=mk(L"BUTTON",L"Disabled",WS_DISABLED,106,y,90,32);pb3=mk(L"BUTTON",L"Accent",WS_TABSTOP,204,y,90,32);
 auto pressed=mk(L"BUTTON",L"Pressed",WS_TABSTOP,302,y,90,32);ownbtn=mk(L"BUTTON",L"Owner drawn",BS_OWNERDRAW,400,y,60,32);
 ed=mk(L"EDIT",L"",ES_AUTOHSCROLL,470,variant?y:y+3,150,variant?32:25,variant?0:WS_EX_CLIENTEDGE);ed2=mk(L"EDIT",L"chrome",ES_AUTOHSCROLL,630,variant?y:y+3,150,variant?32:25,variant?0:WS_EX_CLIENTEDGE);SendMessage(ed,EM_SETCUEBANNER,1,(LPARAM)L"Filter (Ctrl+F)");
 list_=mk(WC_LISTVIEW,L"",LVS_REPORT|LVS_SHOWSELALWAYS|LVS_SINGLESEL,0,toph,804,300);stat_=mk(STATUSCLASSNAME,L"352 processes",0,0,0,0,0);
 auto hd=ListView_GetHeader(list_);SetWindowTheme(list_,dark?L"DarkMode_Explorer":L"Explorer",0);if(dark){SetWindowTheme(hd,L"DarkMode_DarkTheme",0);SetWindowTheme(stat_,L"DarkMode_DarkTheme",0);}
 for(auto e:{ed,ed2}){if(dark)SetWindowTheme(e,L"DarkMode_DarkTheme",0);if(variant){SetWindowSubclass(e,esub,1,0);SetWindowPos(e,0,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);}}
 for(auto b:{pb,pb2,pb3,pressed})SetWindowTheme(b,dark?(variant?L"DarkMode_DarkTheme":L"DarkMode_Explorer"):L"Explorer",0);
 SetWindowSubclass(list_,lsub,1,0);SetWindowSubclass(hd,hsub,1,0);ListView_SetExtendedListViewStyle(list_,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);ListView_SetBkColor(list_,bg());ListView_SetTextBkColor(list_,bg());ListView_SetTextColor(list_,fg());
 auto measure=[&](const char*t){RECT r;ListView_GetItemRect(list_,0,&r,LVIR_BOUNDS);RECT t2;ListView_GetItemRect(list_,0,&t2,LVIR_LABEL);RECT q;GetClientRect(hd,&q);printf("  %s: row %ld, label left %ld, header %ld\n",t,r.bottom-r.top,t2.left,q.bottom);};
 const wchar_t*cn[]={L"Name",L"PID",L"CPU",L"Working Set"};int cw[]={360,110,110,180};for(int i=0;i<4;i++){LVCOLUMN c{LVCF_TEXT|LVCF_WIDTH|LVCF_FMT};c.pszText=(LPWSTR)cn[i];c.cx=cw[i];c.fmt=i?LVCFMT_RIGHT:LVCFMT_LEFT;ListView_InsertColumn(list_,i,&c);}
 const wchar_t*nm[]={L"devenv.exe",L"cl.exe (new)",L"selected.exe",L"hot.exe",L"explorer.exe"};for(int i=0;i<40;i++){LVITEM it{LVIF_TEXT};it.iItem=i;it.pszText=(LPWSTR)nm[i<5?i:4];ListView_InsertItem(list_,&it);for(int j=1;j<4;j++)ListView_SetItemText(list_,i,j,(LPWSTR)L"1204.5");}
 measure("before");HIMAGELIST il=0;if(variant){il=ImageList_Create(1,32,ILC_COLOR32,0,1);ListView_SetImageList(list_,il,LVSIL_SMALL);RECT r;GetClientRect(list_,&r);SetWindowPos(list_,0,0,0,804,301,SWP_NOMOVE|SWP_NOZORDER);measure("with 1x32 image list and HDM_LAYOUT");}
 HDITEM hi{HDI_FORMAT};Header_GetItem(hd,2,&hi);hi.fmt|=HDF_SORTDOWN;Header_SetItem(hd,2,&hi);ListView_SetItemState(list_,2,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
 if(variant==2){MARGINS mg{0,0,toph,0};int t=DWMSBT_MAINWINDOW;printf("  extend %08lX backdrop %08lX\n",DwmExtendFrameIntoClientArea(h,&mg),DwmSetWindowAttribute(h,DWMWA_SYSTEMBACKDROP_TYPE,&t,4));}
 ShowWindow(h,SW_SHOWNOACTIVATE);SetFocus(ed2);SendMessage(pressed,BM_SETSTATE,TRUE,0);ListView_SetHotItem(list_,3);pump(500);ListView_SetHotItem(list_,3);RedrawWindow(h,0,0,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);pump(300);
 wchar_t f[64];swprintf(f,64,L"v%d-%ls-edit.png",variant,dark?L"dark":L"light");print(h,f);
 SetFocus(list_);printf("  list has focus %d, foreground is ours %d\n",GetFocus()==list_,GetForegroundWindow()==h);SendMessage(h,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);ListView_SetHotItem(list_,3);pump(300);swprintf(f,64,L"v%d-%ls-list.png",variant,dark?L"dark":L"light");print(h,f);
 SetFocus(pb);pump(300);swprintf(f,64,L"v%d-%ls-button.png",variant,dark?L"dark":L"light");print(h,f);
 acc("button",pb);acc("disabled",pb2);acc("custom-drawn button",pb3);acc("owner-drawn button",ownbtn);acc("edit",ed2);acc("row 3",list_,3);acc("status",stat_,1);
 if(variant==0)for(auto name:{L"DarkMode_Explorer",L"DarkMode_DarkTheme"}){tip=CreateWindowEx(0,TOOLTIPS_CLASS,0,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,0,0,0,0,h,0,0,0);if(dark)SetWindowTheme(tip,name,0);TOOLINFO ti{TTTOOLINFO_V1_SIZE};ti.cbSize=sizeof ti;ti.uFlags=TTF_TRACK|TTF_ABSOLUTE;ti.hwnd=h;ti.lpszText=(LPWSTR)L"Shows the full text";SendMessage(tip,TTM_ADDTOOL,0,(LPARAM)&ti);SendMessage(tip,TTM_TRACKPOSITION,0,MAKELPARAM(-5800,400));SendMessage(tip,TTM_TRACKACTIVATE,1,(LPARAM)&ti);pump(300);RECT r;GetWindowRect(tip,&r);printf("  tooltip %ldx%ld at %ld\n",r.right-r.left,r.bottom-r.top,r.left);swprintf(f,64,L"tip-%ls.png",dark?name:L"light");print(tip,f);DestroyWindow(tip);}
 DestroyWindow(h);pump(50);DeleteObject(font);}
int main(){SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);ULONG_PTR t;Gdiplus::GdiplusStartupInput gi;Gdiplus::GdiplusStartup(&t,&gi,0);CoInitialize(0);INITCOMMONCONTROLSEX ic{sizeof ic,ICC_LISTVIEW_CLASSES|ICC_BAR_CLASSES};InitCommonControlsEx(&ic);WNDCLASS wc{};wc.lpfnWndProc=proc;wc.lpszClassName=L"fluentprobe";wc.hCursor=LoadCursor(0,IDC_ARROW);RegisterClass(&wc);printf("dpi %u\n",GetDpiForSystem());
 for(int k=0;k<2;k++)for(variant=0;variant<3;variant++){dark=k;printf("== variant %d %s\n",variant,k?"dark":"light");run();}}
```

</details>
