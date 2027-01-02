# Design

How the window on `main` looks and behaves, and why. Change this file only to record a decision of the maintainer, in the pull request that changes the window. Who it is for and what is always required is in [PRODUCT.md](PRODUCT.md).

## Where things are

Exact values live in the code, not here.

| Values | File |
| --- | --- |
| Colors, fonts, sizes, positions | `src/window_style.cpp` |
| Messages, status line, title, intervals, timings | `src/monitoring_view.h` and `src/monitoring_view.cpp` |
| Headings, marks, sorting | `src/table_rows.h` and `src/table_rows.cpp` |
| Commands and shortcut keys | `src/window_messages.h` |
| Number formats | `src/formatting.cpp` |

[ADR 0001](docs/adr/0001-use-win32-and-the-built-in-common-controls-for-the-gui.md) explains the choice of Win32. Terms follow the [glossary](GLOSSARY.md).

## Look

- **Theme.** Follows the light, dark or contrast setting of Windows, also while running. There is no setting of our own.
- **Dark mode.** Needs undocumented theme names, because Windows documents none. Without them, the whole window stays light.
- **Contrast themes.** Only system colors. Text and icons carry the meaning.
- **Colors.** Green means new or recovered. Red means ended, failed or stopped. Yellow means degraded. Gray text means ended.
- **Selection.** Windows draws it, except in contrast themes, where we color the row. Without the focus we add an outline, because dark mode nearly hides the row.
- **Fonts.** The Windows 11 text font in its body size, and a second one for numbers.
- **Icons.** From the Windows 11 icon font. Screen readers skip them.

## Layout

- **Order.** Command bar, table, message bar, status line.
- **Growth.** Everything grows with the display scaling. Text and the controls around it also follow the Windows text size.
- **Window.** Opens at a fixed size, smaller on a small screen and wider with very large text. It always fits the command bar, three rows and a one-line message.
- **Cut text.** Ends in "…" in the table. The status line just stops, and messages wrap.

## Table

- **Movement.** Values change with every update, but rows move only every few seconds, and not until shortly after the last use of the table. Sorting, filtering and "Update row order" move them at once.
- **Screen readers.** While one runs, rows move only on such a command, and once when the first CPU values arrive.
- **Marks.** "(new)", "(ended)" and "(may have restarted)" follow the name for at least a few seconds. New and ended rows also have a color. An ended row shows no values.
- **Selection.** One row. It follows the process, not the place in the table. It clears when the filter hides the process.
- **Sorting.** The highest CPU Usage comes first, as soon as there are values. A new column starts ascending, and a second click reverses it. Missing values are always last. Ties go by name, then PID.
- **Alignment.** Name on the left. PID and all values on the right, in a font whose digits have equal widths.

## Commands and keys

- **Monitoring** starts by itself and goes on while the window is hidden. One button says "Pause" or "Resume", and another opens the intervals.
- **Filter.** The box follows every character typed. Ctrl+F goes to it and selects its text. Esc clears it and goes to the table. Enter and Down keep it and go to the table.
- **Context menu.** Copy, Sort by, Update row order. It shows the shortcut keys. Copy takes the row exactly as shown, with tabs between the cells.
- **Tab order.** Pause, Interval, filter box, table. The table has the focus at the start, and typing in it jumps to a name.
- **Blocked copy.** A sound says that another program is using the clipboard.
- **Next start.** Nothing is remembered.

## Messages and status

- **Message bar.** For problems with monitoring, and for recovery. It sits below the table, so that no row moves. It can't be closed or focused. Long text wraps.
- **Kinds.** Degraded has the warning icon, because the list is still correct. Failed and stopped have the error icon. A recovery message leaves after a few seconds.
- **Status line.** Counts, the time of the update and what the table is waiting for. It is never the only sign of a problem with monitoring.
- **Title.** Starts with "Stopped", "Paused", "Failed" or "Degraded", so that the taskbar shows it too.
- **Announcements.** Screen readers hear each new message, and the number of matches after the filter changes. They hear nothing for a normal update or the status line.

## Wording

- Names of measurements are exact: Working Set and Private Bytes, never "memory used".
- A missing value is "N/A". A positive value too small to show is "<0.1", never "0.0".
- Technical causes stay exact and in English.
- Numbers have a period and no thousands separator. Times use a 24-hour clock.

## Different on purpose

Reviews don't report these. Reasons in full: [behavior](https://github.com/almeidajr/ProcessScope/issues/235#issuecomment-8294679244) and [appearance](https://github.com/almeidajr/ProcessScope/issues/234#issuecomment-8306200281) reviews.

| Here | Microsoft's guidance | Reason |
| --- | --- | --- |
| PID on the right | Identifiers on the left | Like Task Manager |
| Ties by name and PID | By the previous sort column | Changing values would shuffle the ties |
| Warning icon when degraded | Error icon | The list is still correct and live |
| "Pause" becomes "Resume" | Toggle button | After an error, a pressed "Pause" would mislead |
| State in the title | Only the program name | Visible while the window is covered |
| Recovery message leaves by itself | Messages stay | It needs no action |
| No F6 | F6 moves between panes | Tab has only four stops |
| Nothing remembered | Restore size, position and sorting | Saved preferences are undecided |
| A second font for numbers | One font | Its digits line up |
| Lines between columns | Spacing | Windows draws them |
| Filter box on the left | Upper right | Beside the other commands |
