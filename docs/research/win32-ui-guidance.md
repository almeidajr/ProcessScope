# Microsoft design guidance for a Win32 window on Windows 11

Research for [#226](https://github.com/almeidajr/ProcessScope/issues/226). Pages read on 2027-01-01; code read at `396ff10`.

**No single Microsoft guide covers this window. Use four, in this order.**

1. **Win32 API docs** decide what a control does.
2. **Windows 11 pages** (`windows/apps/design` and `windows/apps/develop`) decide appearance, sizes, messages, keyboard and tone. Their samples assume WinUI. Take the rule and the size, not the XAML.
3. **The Win32 UX guide** fills what the Windows 11 pages leave open: tables, the status line, access keys, message boxes and window placement. It is a Windows 7 guide.
4. **Fluent 2** gives principles only. A Windows page wins over it.

The [Microsoft Style Guide][sg-top10] settles spelling, numbers and capitals.

Microsoft has no current, stable guidance for a data table. For the table, the Windows 7 list view page is still the best source.

How to read this file:

- **D** is documented on the linked page. **O** is observed, from the source or a recorded check. **I** is our inference.
- In the rule tables, the linked rules are D and the "Wins" column is I, unless it links to a page.
- Sizes are pixels at 100% scale. Microsoft calls them [effective pixels][epx].

## Why this order

| Finding | Mark |
| --- | --- |
| Every UX guide page we opened [says][ux-home] it was made for Windows 7, was not updated, and "still applies in principle". | D |
| The Windows design index lists the UX guide's visual section under ["Historical design guidelines"][overview] and says to follow the current Fluent guidance for apps built today. | D |
| Current pages still send readers to parts of the UX guide: [InfoBar][infobar] for icons and color, [keyboard accessibility][kb-access] for shortcut keys. | D |
| So its look is out of date, but its rules for icons, color meaning, keys and behavior still hold where no newer page differs. | I |
| [Best practices][best] covers apps that cannot use WinUI: prefer common controls and "consider emulating the styles" of WinUI. | D |
| We found no Fluent 2 usage pages for Windows controls. Its [Windows page][f-windows] points to WinUI. | O |
| WinUI's new table is experimental: ["Don't use them in production apps"][tableview]. Stable WinUI has [no data grid][tabular]. | D |

A recent "updated" date on a UX guide page does not mean that its content was revised (I).

## Rules by topic

### Layout and spacing

| Rule | Wins |
| --- | --- |
| [8 between buttons, 12 between a control and its label and between content areas, 16 from a surface edge to text][content]. | Windows 11 |
| [Sizes, margins and positions in multiples of 4][margins]. Fluent [also uses 4 as its base][f-layout]. | Windows 11 |
| A utility such as a text editor can use [12 margins][silhouette]. | Windows 11 |
| Buttons with short text are [at least 120 wide; longer text has at most 26 characters][buttons]. | Windows 11 |
| [Compact density][compact] is meant for data-heavy desktop apps. A touch target is [about 40×40][targeting]. | Windows 11 |
| [Commands belong on a base layer, the main content on a layer above it][layering]. [Mica][mica] is the suggested base. | Windows 11, as far as Win32 allows; see [#227](https://github.com/almeidajr/ProcessScope/issues/227) |
| Old sizes: [gaps of 7 and 11, buttons 75×23][ux-layout]. | Loses to the rows above |

### Type

| Rule | Wins |
| --- | --- |
| [Segoe UI Variable, one font for the whole app][type]. Body is 14/20, Caption 12/16. Nothing under 12 regular or 14 semibold. | Windows 11 |
| [Regular for most text, semibold for titles, left-aligned, sentence case][type]. | Windows 11 |
| [Text size goes from 100% to 225%. GDI does not apply it for you][textscale]. Layouts must grow and wrap. | Windows 11 |
| [Larger text should grow less than small text][text-req]. | Windows 11 |
| Cut text: [ellipsis in most cases][type]. The [text scaling page][textscale] prefers clipping. | Unclear: two current pages disagree |
| Old fonts: [9 pt Segoe UI, italic prompts, blue headings][ux-fonts]. | Loses |

### Color and contrast

| Rule | Wins |
| --- | --- |
| Text contrast is [at least 4.5:1][text-req]. Large text and parts of controls need [at least 3:1][f-access]. | Both apply |
| [Color is never the only signal][a11y-check]. | All sources agree |
| [Use the accent color sparingly][color]. | Windows 11 |
| In dark mode, [the whole surface must follow the theme][themes]. The page covers the title bar but ["does not cover specifics"][themes] of painting Win32 controls. | Windows 11; there is no documented recipe |
| In contrast themes, [use the system colors in their pairs, never fixed colors][contrast]. Gray text is for disabled items only. | Windows 11 |
| The Win32 pairs are in [GetSysColor][syscolor]. Several old `COLOR_` values no longer work on Windows 10 and later. | Win32 API |

### Tables

All rules are from the UX guide's [list view page][ux-lists] unless another link is given.

| Rule | Status today |
| --- | --- |
| Put the name first. Right-align numbers. Left-align text and "IDs (even if numeric)". Align headings like their data. | Holds (I) |
| First click sorts ascending, second descending. The previous sort column breaks ties. | Holds (I); TableView's [default cycle][tableview] is the same |
| Offer "Sort by" in the context menu and make the headings reachable by keyboard. | Holds (I); TableView headings cannot sort by keyboard, so Microsoft [asks for another way][tableview] |
| Select full rows and always show the selection. | Holds (I) |
| Keep sort, widths and column order per user. | Holds (I), but ProcessScope decided otherwise in [#97](https://github.com/almeidajr/ProcessScope/issues/97) |
| Give the table a label. Avoid an empty table. | Holds (I); current WinUI also has an [empty template][tableview] |
| [Use commas in numbers with four or more digits, and align decimals][sg-numbers]. | Current |
| Give cut cell text a [tooltip][tabular]. | Current, written for WinUI |

### Commands and menus

| Rule | Wins |
| --- | --- |
| [Constantly needed commands are visible in the window][commanding]. | Windows 11 |
| [Put every command for an item in its context menu, and add shortcut keys][coll-cmd]. [Never offer a command only there][ux-menus]. | Both apply |
| A command with two states is a [toggle button][buttons]. The UX guide says [not to set state with a command button][ux-buttons]. | Both point the same way |
| A button that opens a menu has a [chevron or arrow][ux-buttons]. | Both apply |
| [Show shortcut keys in the menu item or its tooltip][accelerators]. The UX guide says [not to do so in context menus][ux-menus]. | Windows 11 |
| Every menu item has an [access key, "No exceptions"][ux-a11y]. Current pages say [wherever appropriate][access-keys]. | UX guide, because Win32 menus support it |
| Show the current choice in a menu with a [bullet][ux-menus]. | UX guide |
| Search box: [upper right, magnifier, prompt, clear button, Esc clears, Ctrl+E][ux-search]. The keyboard page calls [Ctrl+F the standard key for Find][ux-keyboard]. | UX guide; the key is open |

### Keyboard

| Rule | Wins |
| --- | --- |
| [Tab order follows the visual order, and focus starts on the main element and is visible][kb-access]. | Windows 11 |
| [Arrows move inside a control; Space and Enter activate][kb-input]. | Windows 11 |
| [Esc cancels short-lived UI][kb-input]. The UX guide also lets it [close windows][ux-keyboard]. | Windows 11 for a main window |
| [F6 moves between panes][kb-input]. The app has to add it. | Windows 11 |
| [Do not give well-known keys a new meaning][ux-keyboard]. | UX guide, still linked by current pages |

### Messages and errors

| Rule | Wins |
| --- | --- |
| A lasting, app-wide state goes in an [inline bar][infobar]. It may stay until solved. It must not appear and vanish quickly. | Windows 11 |
| [Error is a problem that has happened. Warning is something that might cause a problem later][infobar]. The [UX guide agrees][ux-icons]. | Both apply |
| Say [what went wrong, what happens next and what the user can do][writing]. The UX guide asks for [problem, cause and solution][ux-error]. | Both apply |
| Prefer ["problem" to "error" and "unable to" to "failed to"][ux-error]. | UX guide |
| Error codes are [hexadecimal with `0x` and capitals][ux-error]. | UX guide |
| Use a [dialog only for what must be read now][dialogs]. | Windows 11 |
| Users expect to [select and copy any text][best]. | Windows 11 |
| Fluent's message bar [goes at the top, always closes, needs a link or button for errors, and interrupts the screen reader for errors][f-msgbar]. | Loses to InfoBar: it is a web page |
| A [live region][livesetting] announces a changed text in Win32. | Win32 |

### Status text

Only the UX guide has a [status bar page][ux-status]. We found no Windows 11 page that replaces it (O). Its rules:

- Useful, but never crucial. Crucial text goes elsewhere.
- Short fragments with no full stop, color or bold.
- Order: window status, progress, then context.
- Do not change it so often that it draws the eye.

### Empty and loading states

| Rule | Wins |
| --- | --- |
| [Under 1 second show nothing; 1 to 3 seconds a spinner; longer, progress][f-wait]. Never a blank screen. | Fluent; the Windows pages we read give no times (O) |
| [Text alone is fine for background work][progress]. | Windows 11 |
| A search with no match says ["No results"][suggest]. | Windows 11 |
| Write ["Loading..."][progress] with no space. Fluent puts a [nonbreaking space][f-wait] before the dots. | Windows 11 |

### Window behavior

| Rule | Wins |
| --- | --- |
| [Standard title bar, 32 high, that follows the theme][titlebar]. | Windows 11 |
| Rounded corners are [automatic for a standard frame][corners]. | Windows 11 |
| [Sensible first size, a minimum size, fits the work area][ux-window]. | UX guide |
| ["Consider" restoring size, position and state][ux-window]. | UX guide, but [#97](https://github.com/almeidajr/ProcessScope/issues/97) decided otherwise |
| A resizable window [no longer needs the size grip][ux-window]. | UX guide |
| The layout works at [Snap sizes][best], and at 200% text. | Windows 11 |
| Use [Per-Monitor V2][dpi] scaling. | Win32 |

### Wording

| Rule | Wins |
| --- | --- |
| [Sentence case everywhere][sg-caps]. Older pages used title case for some titles. | Style Guide |
| [Short and active, most important part first, contractions, no blame, no jargon][writing]. | Windows 11 |
| The app may say ["we"][writing]. Fluent [avoids it][f-content]. | Windows 11; the UX guide says [sparingly][ux-tone] |
| Full stops [only after full sentences][writing]. | Windows 11 |
| Dates and times follow the [user's format][ux-text]. | UX guide |
| The title of a window without documents is [the program name][ux-text]. | UX guide |

## Old or WinUI pages

| Source | Do not use | Still useful |
| --- | --- | --- |
| UX guide (Windows 7) | Fonts, pixel sizes, icon art, title case, "no shortcut keys in context menus" | Tables, status line, access and shortcut keys, message icons and wording, window placement |
| WinUI control pages | XAML, theme resources, automatic text scaling, keytips | Sizes, spacing, when to use a control, what it announces |
| Fluent 2 web pages | 10 px text, message bar placement and buttons | Contrast, plain wording, wait times |
| Shell sections of [best practices][best] | Context menu extensions, sharing | Keyboard, themes, text, Snap |

## Where the window differs today

These are facts, not recommendations. All are O, from source, unless noted. Some are settled decisions; the issue is given.

| Area | Window today | Guidance |
| --- | --- | --- |
| Outer margin | 4 around the buttons | 16 from edge to text, or 12 for a utility |
| Pause button | 96 wide | 120 |
| Filter box | 25 high beside 32 high buttons; on the left | Search at the upper right |
| Layers | One flat background, no Mica | Base and content layers |
| Fonts | Cascadia Code for numbers, Segoe UI Variable for the rest | One font |
| Text size | All text grows by the same factor | Large text grows less. All text here is 14, so the effect is small (I) |
| Colors | Fixed dark palette and mark colors; none fixed in contrast themes | No documented dark palette for Win32; contrast rule met |
| PID | Right-aligned since [#187](https://github.com/almeidajr/ProcessScope/pull/187); the decision in [#99](https://github.com/almeidajr/ProcessScope/issues/99) says left | Left |
| Ties | By name, then PID ([#99](https://github.com/almeidajr/ProcessScope/issues/99)) | By the previous sort column |
| Memory numbers | No thousands separator | Commas from four digits |
| Table label | Only for screen readers | A label |
| Columns | Cannot be moved, hidden or remembered ([#97](https://github.com/almeidajr/ProcessScope/issues/97)) | Can be changed when useful, and are kept |
| Headings | Not reachable by keyboard; "Sort by" menu instead | Reachable by keyboard |
| No match | Empty table; the status line says "0 of 312" | "No results" |
| Filter | No clear button or magnifier; Ctrl+F | Clear button, magnifier, Ctrl+E or Ctrl+F |
| Pause | One button whose label changes to Resume ([#104](https://github.com/almeidajr/ProcessScope/issues/104)) | Toggle button |
| Context menu | No access keys | Access keys on every item |
| Panes | No F6 | F6 |
| Message bar | No button, link or close; text cannot be copied | Say what the user can do; text can be copied |
| Degraded | Warning icon for a problem that already exists | Error icon |
| Recovery message | Goes away after 5 seconds | Long-lived messages; no quick changes |
| Message text | "Could not", "error", raw cause; only the stopped message offers a solution | "Unable to", "problem", a solution |
| Title | "Failed - ProcessScope" and similar | The program name |
| Status line | Changes with each snapshot; also holds hints | Not crucial, not noisy |
| Times | Always 24-hour | The user's format |
| Error codes | Small letters in hexadecimal | Capitals |
| Copy blocked | A beep only | [Never sound alone][ux-a11y] |
| Size grip | Shown | Not needed |

Already in line (O): 14 px body text, 8 px gaps, the 16/12 message bar spacing, its 20 px icon, icon plus text, contrast theme colors, Per-Monitor V2, tab order, first focus in the table, full-row selection, bullets in menus, visible shortcut keys, minimum size and standard title bar.

## Not verified

- The app was not run for this research. Differences come from source and [recorded checks](gui-final-checks.md).
- What Narrator says, and whether a cut name shows a tooltip.
- Images on Microsoft pages. We read the text versions.
- WinUI's default control heights. No page that we read states them in text.
- The dark theme names that the app uses are undocumented, so no Microsoft page supports them.

[a11y-check]: https://learn.microsoft.com/en-us/windows/apps/design/accessibility/accessibility-checklist
[accelerators]: https://learn.microsoft.com/en-us/windows/apps/develop/input/keyboard-accelerators
[access-keys]: https://learn.microsoft.com/en-us/windows/apps/develop/input/access-keys
[best]: https://learn.microsoft.com/en-us/windows/apps/get-started/best-practices
[buttons]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/buttons
[coll-cmd]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/collection-commanding
[color]: https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/color
[commanding]: https://learn.microsoft.com/en-us/windows/apps/design/basics/commanding-basics
[compact]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/compact-sizing
[content]: https://learn.microsoft.com/en-us/windows/apps/design/basics/content-basics
[contrast]: https://learn.microsoft.com/en-us/windows/apps/design/accessibility/high-contrast-themes
[corners]: https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-rounded-corners
[dialogs]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/dialogs-and-flyouts/dialogs
[dpi]: https://learn.microsoft.com/en-us/windows/win32/hidpi/high-dpi-desktop-application-development-on-windows
[epx]: https://learn.microsoft.com/en-us/windows/apps/design/layout/screen-sizes-and-breakpoints-for-responsive-design
[f-access]: https://fluent2.microsoft.design/accessibility
[f-content]: https://fluent2.microsoft.design/content-design
[f-layout]: https://fluent2.microsoft.design/layout
[f-msgbar]: https://fluent2.microsoft.design/components/web/react/core/messagebar/usage
[f-wait]: https://fluent2.microsoft.design/wait-ux
[f-windows]: https://fluent2.microsoft.design/components/windows
[infobar]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/infobar
[kb-access]: https://learn.microsoft.com/en-us/windows/apps/design/accessibility/keyboard-accessibility
[kb-input]: https://learn.microsoft.com/en-us/windows/apps/develop/input/keyboard-interactions
[layering]: https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/layering
[livesetting]: https://learn.microsoft.com/en-us/accessibility-tools-docs/items/win32/text_livesetting
[margins]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/alignment-margin-padding
[mica]: https://learn.microsoft.com/en-us/windows/apps/design/style/mica
[overview]: https://learn.microsoft.com/en-us/windows/apps/design/guidelines-overview
[progress]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/progress-controls
[sg-caps]: https://learn.microsoft.com/en-us/style-guide/capitalization
[sg-numbers]: https://learn.microsoft.com/en-us/style-guide/numbers
[sg-top10]: https://learn.microsoft.com/en-us/style-guide/top-10-tips-style-voice
[silhouette]: https://learn.microsoft.com/en-us/windows/apps/design/basics/app-silhouette
[suggest]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/auto-suggest-box
[syscolor]: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsyscolor
[tableview]: https://learn.microsoft.com/en-us/windows/apps/develop/ui/controls/table-view
[tabular]: https://learn.microsoft.com/en-us/windows/apps/get-started/line-of-business/display-tabular-data
[targeting]: https://learn.microsoft.com/en-us/windows/apps/develop/input/guidelines-for-targeting
[text-req]: https://learn.microsoft.com/en-us/windows/apps/design/accessibility/accessible-text-requirements
[textscale]: https://learn.microsoft.com/en-us/windows/apps/develop/input/text-scaling
[themes]: https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-windows-themes
[titlebar]: https://learn.microsoft.com/en-us/windows/apps/design/basics/titlebar-design
[type]: https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/typography
[ux-a11y]: https://learn.microsoft.com/en-us/windows/win32/uxguide/inter-accessibility
[ux-buttons]: https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-command-buttons
[ux-error]: https://learn.microsoft.com/en-us/windows/win32/uxguide/mess-error
[ux-fonts]: https://learn.microsoft.com/en-us/windows/win32/uxguide/vis-fonts
[ux-home]: https://learn.microsoft.com/en-us/windows/win32/uxguide/designprinciples
[ux-icons]: https://learn.microsoft.com/en-us/windows/win32/uxguide/vis-std-icons
[ux-keyboard]: https://learn.microsoft.com/en-us/windows/win32/uxguide/inter-keyboard
[ux-layout]: https://learn.microsoft.com/en-us/windows/win32/uxguide/vis-layout
[ux-lists]: https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-list-views
[ux-menus]: https://learn.microsoft.com/en-us/windows/win32/uxguide/cmd-menus
[ux-search]: https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-search-boxes
[ux-status]: https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-status-bars
[ux-text]: https://learn.microsoft.com/en-us/windows/win32/uxguide/text-ui
[ux-tone]: https://learn.microsoft.com/en-us/windows/win32/uxguide/text-style-tone
[ux-window]: https://learn.microsoft.com/en-us/windows/win32/uxguide/win-window-mgt
[writing]: https://learn.microsoft.com/en-us/windows/apps/design/style/writing-style
