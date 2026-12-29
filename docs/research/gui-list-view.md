# List view behavior for a live process table

Research for [issue #93](https://github.com/almeidajr/ProcessScope/issues/93).

## Recommendation

Use a **virtual list view**: `LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS`, with `LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT`. The GUI keeps the sorted rows and the control asks for the text it draws.

- A refresh cost about half the CPU time of the best stored-item version, and the update step before painting took 0.1–0.2 ms instead of 5–10 ms.
- ProcessScope already receives a complete new set of rows with each observation. A virtual list displays that set directly. A stored list needs a second copy, kept in step by a diff.
- UI Automation exposed the same rows, cells and patterns for both kinds.

The price is that **a virtual list tracks selection and focus by row index, not by process**. On each refresh, on the UI thread:

1. Read the selected and focused indexes, and note which process each one is.
2. Replace the rows.
3. Call `ListView_SetItemCountEx` with `LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL`, but **only if the count changed**.
4. Set the selection and focus on the new indexes, but **only if they moved**. If the process is gone, clear them or choose another row explicitly.
5. Call `ListView_RedrawItems` for the visible rows if their text changed.

Answer `LVN_ODFINDITEM` too, so that typing a name still finds a process.

The main risk is screen reader noise, not speed. Steps 3 and 4 raise focus and selection events, so a table that re-sorts every 100 ms could interrupt a screen reader constantly. Test this first in the [prototype](https://github.com/almeidajr/ProcessScope/issues/99).

## How to read the evidence

- **Documented**: stated by Microsoft at the link.
- **Observed**: measured here with a throwaway probe, not guaranteed by Windows. Windows 11 26H2 build 26300.10253, comctl32 6.0.26100.10248, Ryzen 7 7800X3D, one monitor at 96 DPI. The probe is not committed.
- **Inferred**: a conclusion from the other two.

The probe showed 400 synthetic processes in five columns with 36–37 rows visible and single selection (`LVS_SINGLESEL`). It ran on a private desktop, and one timing run was repeated on the visible desktop. Other work was running on the computer, so compare the ratios rather than the exact times.

## Updating without flicker, and what it costs

**Documented**

- `LVS_EX_DOUBLEBUFFER` paints through a buffer, "[which reduces flicker](https://learn.microsoft.com/en-us/windows/win32/controls/extended-list-view-styles)".
- For a virtual list, `LVSICF_NOINVALIDATEALL` avoids a repaint unless affected items are in view, and `LVSICF_NOSCROLL` keeps the scroll position ([LVM_SETITEMCOUNT](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setitemcount)). `CommCtrl.h` says these flags apply only to `LVS_OWNERDATA` lists in report or list mode.
- `LVM_REDRAWITEMS` marks a range of rows. They are drawn at the [next `WM_PAINT`](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-redrawitems).
- A virtual list does not support `LVM_SETITEMTEXT` or `LVM_SORTITEMS`. The application [owns the text and the order](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview#compatibility-issues).
- A stored list can batch its changes with [`WM_SETREDRAW`](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-setredraw).

**Observed**: 50 refreshes, one every 100 ms, on the visible desktop. "Stored" changes only the cells whose text differs.

| List | Refresh | Median | p95 | CPU time per refresh |
| --- | --- | ---: | ---: | ---: |
| Virtual | New values | 13.4 ms | 19.8 ms | 12.8 ms |
| Virtual | New values, re-sort, 2 arrivals, 2 departures | 11.7 ms | 14.2 ms | 11.6 ms |
| Stored | New values | 22.4 ms | 77.3 ms | 25.6 ms |
| Stored | New values, re-sort, 2 arrivals, 2 departures | 29.6 ms | 101.6 ms | 27.5 ms |

- Painting is nearly all of the virtual list's cost. At 100 ms it used about 12–13% of one logical processor, or 0.8% of this machine. A slower interval costs proportionally less (inferred).
- Clearing and refilling a stored list took 29 ms at the median and 113 ms at p95, longer than the shortest interval.
- A stored list with `LPSTR_TEXTCALLBACK` text was not reliably faster than one with stored text.
- `LVM_SETITEMCOUNT` without flags invalidated the whole control even when the count was unchanged. With both flags, removing an off-screen row invalidated nothing.
- Redrawing only the 25% of rows that changed saved little: 31 of 37 rows were still painted. Redrawing the visible range is simpler.

Flicker itself was not measured.

## Selection, focus and scroll position

**Documented**

- A virtual list stores [only selection and focus](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview#virtual-list-view-style). `LVM_INSERTITEM` and `LVM_DELETEITEM` are supported "for selection integrity only".
- `LVM_SORTITEMS` on a stored list [changes item indexes](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-sortitems) to match the new order.
- In report view the scroll position is the [index of the first visible row](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview#list-view-scroll-position), and vertical scrolling moves in [whole rows](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-scroll).

**Observed**

| Change | Virtual | Stored |
| --- | --- | --- |
| Row removed above the selection | With `LVM_SETITEMCOUNT`, the index stays, so **another process becomes selected**. With `LVM_DELETEITEM`, the selection follows its row. | Selection follows its row |
| Rows reordered | Index stays, so another process becomes selected | Selection and focus follow their row |
| Selected row removed | Index stays, so the next process becomes selected (inferred from the first row) | Selection clears, focus stays on the next row |
| List shrinks past the selection | Selection and focus are cleared | Not tested |
| Any of the above | First visible index stays, unless the list becomes too short | Same |

- The virtual list sent no `LVN_ITEMCHANGED` for any of these changes. Read the selection from the control before each refresh instead of tracking notifications.
- **Neither list keeps the same process at the top of the view.** Both keep the index. Following a process means scrolling by the difference.
- Microsoft's own WinForms saves and restores the first visible row around `LVM_SETITEMCOUNT`, because without flags the control "[makes the first item the top item](https://github.com/dotnet/winforms/blob/0bb6a293eb1be9655a25e291e294c853e9bd7b8a/src/System.Windows.Forms/System/Windows/Forms/Controls/ListView/ListView.cs#L1904)". The probe did not reproduce that jump. Pass `LVSICF_NOSCROLL` anyway.

## Sort indicators and column resizing

Both kinds use the same header control, so they mostly behave the same.

- **Documented**: [`HDF_SORTUP` and `HDF_SORTDOWN`](https://learn.microsoft.com/en-us/windows/win32/api/commctrl/ns-commctrl-hditemw) draw the arrow for ascending and descending order. They need comctl32 version 6 and cannot be combined with a header image. Clicking a header sends [`LVN_COLUMNCLICK`](https://learn.microsoft.com/en-us/windows/win32/controls/lvn-columnclick). The application sorts and moves the arrow.
- **Documented**: a virtual list cannot use [`LVS_SORTASCENDING` or `LVS_SORTDESCENDING`](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview#creating-a-virtual-list-view-control).
- **Documented**: widths are in [pixels](https://learn.microsoft.com/en-us/windows/win32/controls/lvm-setcolumnwidth). `LVSCW_AUTOSIZE` fits a column to its content.
- **Observed**: in a virtual list, `LVSCW_AUTOSIZE` ignored a long name that was off screen. The stored list measured it. Give columns fixed starting widths, or measure the text in the application.

## Display scaling

**Documented**

- Windows common controls "[do not support automatic DPI scaling](https://learn.microsoft.com/en-us/windows/win32/hidpi/high-dpi-desktop-application-development-on-windows)". Per-Monitor V2 scales the non-client area and theme-drawn parts. The application handles the rest.
- Per-Monitor V2 also gives "various" common controls [improved scaling](https://learn.microsoft.com/en-us/windows/win32/hidpi/dpi-awareness-context), without saying which ones or how.
- The top-level window receives [`WM_DPICHANGED`](https://learn.microsoft.com/en-us/windows/win32/hidpi/wm-dpichanged) with a suggested rectangle to use. Child windows then receive [`WM_DPICHANGED_AFTERPARENT`](https://learn.microsoft.com/en-us/windows/win32/hidpi/wm-dpichanged-afterparent).
- `WM_SETFONT` on a list view [also updates its header](https://learn.microsoft.com/en-us/windows/win32/controls/listview-message-processing) and repaints.

**Inferred**: on `WM_DPICHANGED`, apply the suggested rectangle, create a font for the new DPI with [`SystemParametersInfoForDpi`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfofordpi), send it with `WM_SETFONT`, and multiply each column width by new DPI ÷ old DPI. This is the same for both kinds.

**Not tested**: the computer has one monitor at 96 DPI. Because of the vague "improved scaling" statement, check that the control does not also scale its own columns.

## Keyboard

- **Documented**: the control handles [Space, Enter and the arrow keys](https://learn.microsoft.com/en-us/windows/win32/controls/listview-message-processing).
- **Observed**: Down, Page Down, Home, End, typing a name, and Ctrl+Plus on the number pad (resized the checked column to fit) worked in both kinds.
- **Documented**: a virtual list needs the application to answer [`LVN_ODFINDITEM`](https://learn.microsoft.com/en-us/windows/win32/controls/lvn-odfinditem) for typing a name to work.
- **Observed**: **sorting has no built-in keyboard path.** The header is not a tab stop. When given focus, it moved between columns and sent [`HDN_ITEMKEYDOWN`](https://learn.microsoft.com/en-us/windows/win32/controls/hdn-itemkeydown), but Space and Enter did not send `LVN_COLUMNCLICK`. The GUI needs its own sort commands.

## Screen readers

**Documented**

- Windows supplies [UI Automation support](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-controlsupport) for version 6 list views and headers.
- The older accessibility layer "[does not expose list-view item text](https://learn.microsoft.com/en-us/windows/win32/winauto/list-view-control)" when the application supplies it through a callback, which is how a virtual list works.
- A header should report its sort order through [`ItemStatus`](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-supportheaderitemcontroltype).
- Applications can [annotate standard controls](https://learn.microsoft.com/en-us/windows/win32/winauto/dynamic-annotation-api) to correct accessibility properties, including UI Automation ones.

**Observed**, for both kinds unless noted

- The callback limitation did not appear. A separate client process found all 400 rows and read the names and cells it sampled, including an off-screen row name. It saw a List with Grid, Table, Selection and Scroll patterns.
- The list had **no accessible name**, although its window text was set. A static label placed before it, or an annotation with [`SetHwndPropStr`](https://learn.microsoft.com/en-us/windows/win32/api/oleacc/nf-oleacc-iaccpropservices-sethwndpropstr), supplied one.
- The sort arrow was **not exposed**. Annotating the header with `ItemStatus` worked.
- **A row's identity is its index.** A client holding the element for row 50 read a different process after a re-sort.
- **Changed numbers raise no event.** A client reads the new value only when it asks again. Only changing the first column of a stored list raised a name change.

Events for each refresh while the list had focus and a selected row:

| Refresh | Virtual | Stored |
| --- | --- | --- |
| New values, same order | None | One structure change |
| Re-sort that moves the selected row, same count | One selection, one focus | Two creates, two destroys, one reorder. No focus or selection event. |
| Count changes with `LVM_SETITEMCOUNT` | The list reports itself destroyed and created, about 37 row creates, two focus events, one selection | One create or destroy per changed row |

- `LVM_SETITEMCOUNT` raised the destroy, create and focus events **even when the count did not change**, which is why step 3 needs its check.
- `LVM_DELETEITEM` on a virtual list raised one destroy event and no focus event. `LVM_INSERTITEM` raised up to 38 creates and no focus event. Using them for arrivals and departures is a possible quieter route.

**Inferred**: neither kind is clearly better for a screen reader. The virtual list says too much when rows move. The stored list stays silent while the focused process moves to another index. Moving rows less often helps both.

## What remains unproven until a prototype

1. **What Narrator and NVDA say** during a refresh, a re-sort and a count change. No screen reader was run.
2. Whether `LVM_INSERTITEM` and `LVM_DELETEITEM` are a better way to change the count of a virtual list, including their cost and painting.
3. Visible flicker, especially while scrolling, resizing a column or dragging during a refresh.
4. Everything about a DPI change: moving between monitors, row height, and whether the control scales its own columns.
5. Whether a screen reader can sort by invoking a header. The call had no effect on the private desktop, which may not represent normal use.
6. Cost with real process names, other hardware, larger windows, dark mode or custom drawing.
7. How usable a table is when rows move under the pointer. [Issue #99](https://github.com/almeidajr/ProcessScope/issues/99) decides this.
