# Win32 rules that an agent must know to change the window

Research for [issue 228](https://github.com/almeidajr/ProcessScope/issues/228), checked on 1 January 2027 against the code at [396ff10](https://github.com/almeidajr/ProcessScope/tree/396ff10f12c4130a6c4a192219e18fe6c6bf92d8).

**Answer.** Eleven rules and a few small facts are worth telling an agent. They share one cause: **Windows calls the window back at times, in an order, or with a state that the code does not show.** An agent already knows the ordinary rules, such as freeing GDI objects, so this list leaves them out.

| # | Rule in short | Evidence |
| ---: | --- | --- |
| 1 | In a virtual list, a row is an index, not a process | Probe |
| 2 | Save the focus before the window is minimized, not when it is deactivated | **Mistake here, still present** |
| 3 | The Windows text size is separate from the display scale, and Windows undoes your layout after it changes | Mistake here |
| 4 | Anything can happen while a menu is open | Mistake here |
| 5 | Messages arrive before the controls exist | Mistake here |
| 6 | After a color change, read the state again and apply all of it | Gap closed here |
| 7 | Change only what differs, because every change speaks to screen readers | Mistake here |
| 8 | A control's text is not always its accessible name | Probe |
| 9 | Report a failure by posting `WM_CLOSE`, not with `PostQuitMessage` | Probe |
| 10 | The dialog and shortcut functions change what Enter, Esc and Ctrl+C mean | Probe |
| 11 | The worker thread only posts, one wake-up at a time | Probe |

The order weighs evidence and harm. "Probe" means that a test in this project showed the trap before it shipped.

**Labels.** *Documented* links to Microsoft Learn. *Microsoft engineer* links to Raymond Chen's blog, which explains behavior but is not a contract. *Observed* comes from a test on Windows 11 build 26300.10253, unless another build is named, and can change with Windows.

## Rules

### 1. In a virtual list, a row is an index, not a process

**Rule.** When the rows change, update the table in this order:

1. Add missing rows at the end with `LVM_INSERTITEM`.
2. Move the selection and the focus to the new index of their process.
3. Delete surplus rows from the end with `LVM_DELETEITEM`.
4. Redraw the rows that differ.

Do not use `LVM_SETITEMCOUNT`. Answer `LVN_GETDISPINFO` for a row that no longer exists by doing nothing.

- **Prevents:** another process becomes selected without an error, and the user copies the wrong row. Screen readers also hear needless focus events.
- **Documented:** a virtual list stores [only selection and focus](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview#virtual-list-view-style). Inserting and deleting are supported "for selection integrity only".
- **Observed:** after a reorder, the selection stayed on the index. `LVM_SETITEMCOUNT` raised focus events [even when the count was the same](https://github.com/almeidajr/ProcessScope/blob/025edaa7cf3b1b441e4a952bcb29f7571b5421d7/docs/research/gui-list-view.md#screen-readers), while adding and deleting at the end [raised none](https://github.com/almeidajr/ProcessScope/issues/99#issuecomment-8201821311). During a delete, the list asked for a row that was already gone.
- **Why an agent gets it wrong:** `LVM_SETITEMCOUNT` is the documented and usual way to fill a virtual list, and the wrong selection looks normal on a screen.
- **In the code:** [`show_rows`](https://github.com/almeidajr/ProcessScope/blob/396ff10f12c4130a6c4a192219e18fe6c6bf92d8/src/process_table.cpp#L300).

### 2. Save the focus before the window is minimized

**Rule.** A plain window must remember which control had the focus and restore it. Saving it in `WM_ACTIVATE` is not enough, because Windows has already cleared the focus when a minimized window gets that message. Test both Alt+Tab and minimize followed by restore.

- **Prevents:** a keyboard user returns to another control than the one they left.
- **Documented:** `DefWindowProc` gives the focus [to the window itself](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-activate), not to a control. Only dialog boxes restore it.
- **Happened here:** the first version always moved the focus to the table. The final review found it, and [476962e](https://github.com/almeidajr/ProcessScope/commit/476962e9795940ee41bb4263d80651dae6711fc7) fixed it for a switch to another window.
- **Still present, observed:** with the Pause button focused, minimizing and restoring moved the focus to the table. This happened twice in each of three runs, with the Debug and Release builds. See [the probe](#probes).
- **Why an agent gets it wrong:** the well-known pattern saves the focus in `WM_ACTIVATE` ([Microsoft engineer](https://devblogs.microsoft.com/oldnewthing/20140521-00/?p=943)). It also failed in the probe. Saving the focus in `WM_SYSCOMMAND` when the command is `SC_MINIMIZE` worked there. A program can be minimized without that command, so saving the focus whenever a control receives it should be safer, but that was not tested.

### 3. The text size is separate from the display scale

**Rule.** Treat the Windows text size (100% to 225%) as a second scale:

- Read it from `UISettings`, and multiply fonts and everything that holds text by it.
- Lay out again when `WM_WINDOWPOSCHANGED` has `SWP_FRAMECHANGED`, because `WM_SIZE` can be missing. Then redraw all controls.
- Create every control with `create_control`. It ignores the moves with which Windows restores the old sizes.
- Place the window by the size it really gets. With large text, `WM_GETMINMAXINFO` can make it larger than requested.

- **Prevents:** small text for the people who asked for large text, controls that cover each other, and a window that opens partly off the screen.
- **Documented:** [GDI does not support text scaling](https://learn.microsoft.com/en-us/windows/apps/design/input/text-scaling). [`SWP_ASYNCWINDOWPOS`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos) marks a move that another thread requested. No page that I found documents that Windows restores the old sizes.
- **Happened here:** after a change to 225%, the buttons were 32 instead of 72 pixels high, and the title bar could cover them ([#131](https://github.com/almeidajr/ProcessScope/pull/131)). The filter box made the smallest window wider than the default size, and [489cf10](https://github.com/almeidajr/ProcessScope/commit/489cf106dd9a51f641b42f10d87666fcd27f65e3) had to correct its position.
- **Why an agent gets it wrong:** it handles `WM_DPICHANGED` and believes that scaling is done. Tests that only send the message passed while the real setting failed.

### 4. Anything can happen while a menu is open

**Rule.** `TrackPopupMenuEx` returns only after the menu has closed. Until then, Windows keeps calling the window procedure.

- After it returns, check that the window still exists before you touch it.
- Remember the process that the menu is for, never its row.
- Open a menu for a button from a posted message, not inside the button's `WM_COMMAND`.
- Before opening it, let Windows deliver a waiting activation with `PeekMessageW(..., PM_NOREMOVE | PM_QS_INPUT)`.

The same applies to message boxes and to moving or resizing the window.

- **Prevents:** a crash after the window closes, a command for the wrong process, a screen reader that waits for the menu, and a menu that closes by itself.
- **Documented:** `GetMessage` and `PeekMessage` deliver [posted messages before input](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessagew). **Microsoft engineer:** a modal loop [delivers posted messages to the window procedure](https://devblogs.microsoft.com/oldnewthing/20130905-00/?p=3313) and skips code in your own message loop.
- **Happened here:** the interval menu closed by itself after a press through UI Automation. Windows delivered the press first, and the activation then closed the menu. With that order forced, 42 of 42 runs failed before the fix and none of 336 after it ([#130](https://github.com/almeidajr/ProcessScope/pull/130), [be9e9c8](https://github.com/almeidajr/ProcessScope/commit/be9e9c8e8796598ac138f09738785dd9cc1e1675)).
- **Why an agent gets it wrong:** the call looks like an ordinary blocking function, and the failure appears only with assistive technology or a busy computer.

### 5. Messages arrive before the controls exist

**Rule.** Any message except `WM_NCCREATE` and `WM_CREATE` can arrive before the controls exist. Check for the control in every handler that uses one. When you turn a window handle into an owned object, check again: sending to a null handle did nothing, but using a null object crashes.

- **Prevents:** a crash at startup that depends on what Windows is doing at that moment.
- **Microsoft engineer:** a top-level window gets [`WM_GETMINMAXINFO` before `WM_NCCREATE`](https://devblogs.microsoft.com/oldnewthing/20050727-16/?p=34793). The list view can also send `WM_NOTIFY` while it is being created.
- **Happened here:** the refactor in [#149](https://github.com/almeidajr/ProcessScope/pull/149) replaced the handle of the table with an object. After that, a `WM_SYSCOLORCHANGE` before `WM_CREATE` crashed the program. [#146](https://github.com/almeidajr/ProcessScope/pull/146) added the check and a test.
- **Why an agent gets it wrong:** the constructor and `WM_CREATE` look like the beginning, and the order never fails on the developer's computer.

### 6. After a color change, read the state again and apply all of it

**Rule.** Windows reports one change of the theme through several messages, and documents no order for them.

- Let each of them post one message to the window. Read the settings only when that message arrives.
- Apply the colors every time, even if the mode is the same, because one contrast theme can replace another.
- Forward `WM_SYSCOLORCHANGE` to the table, its header and the status line.
- In a contrast theme, take all colors from `GetSysColor`. In list view custom draw, also clear `CDIS_SELECTED`. Otherwise the theme paints its own background behind your text.

- **Prevents:** parts that keep the colors of the previous theme, and selected text that cannot be read in a contrast theme.
- **Documented:** a top-level window [must forward `WM_SYSCOLORCHANGE`](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-syscolorchange) to its common controls. Check [`SPI_GETHIGHCONTRAST`](https://learn.microsoft.com/en-us/windows/win32/winauto/high-contrast-parameter) at startup and with that message, and use matching system colors. A control notifies [its parent](https://learn.microsoft.com/en-us/windows/win32/controls/wm-notify), so the header asks the list view how to draw, not the window.
- **Happened here:** the first version carried the new mode inside the message. [#146](https://github.com/almeidajr/ProcessScope/pull/146) replaced this, and its test fails if colors are applied only when the mode differs. The rule about `CDIS_SELECTED` comes only from [a comment in the code](https://github.com/almeidajr/ProcessScope/blob/396ff10f12c4130a6c4a192219e18fe6c6bf92d8/src/process_table.cpp#L89). I found no record of a test for it.
- **Why an agent gets it wrong:** comparing the old and new mode looks like a harmless optimization. Agents also test light and dark, but rarely two contrast themes.

### 7. Change only what differs

**Rule.** Compare before you set a text, a selection, a focus, a sort arrow or the visibility of a control. Redraw only the rows that differ. Announce only what the user must hear, and only once.

- **Prevents:** a screen reader that talks with every refresh, and needless drawing.
- **Documented:** Windows sends [a name change event](https://learn.microsoft.com/en-us/windows/win32/winauto/event-constants) for standard controls.
- **Happened here:** the window set the same status text again, and that raised an event. The test in [#148](https://github.com/almeidajr/ProcessScope/pull/148) failed with the old window and now listens for every kind of event.
- **Why an agent gets it wrong:** setting the same value looks free, and nothing on the screen shows the event.

### 8. A control's text is not always its accessible name

**Rule.** Read the name through UI Automation after each change to a control. These cases surprised us:

- **List view:** its window text did not become its name. The name comes from a hidden static control that is created just before it, so the order of creation matters.
- **`&` in that text:** the first one is swallowed, so double it.
- **A name set with `IAccPropServices`:** set it before the visible text, whose change makes screen readers ask for it. Clear it while the control still exists.
- **Announcements:** the provider from `UiaHostProviderFromHwnd` [cannot raise events](https://learn.microsoft.com/en-us/windows/win32/api/uiautomationcoreapi/nf-uiautomationcoreapi-uiahostproviderfromhwnd) (documented). Use `accessibility::announce`.
- **Is a screen reader running?** Narrator [does not set `SPI_GETSCREENREADER`](https://learn.microsoft.com/en-us/windows/win32/winauto/screen-reader-parameter) (documented). Also look for `Narrator.exe`.

- **Prevents:** a table without a name, a stale name, and an announcement that nobody hears.
- **Sources disagree:** Microsoft's older accessibility page says that a list view takes its name [from its window text](https://learn.microsoft.com/en-us/windows/win32/winauto/list-view-control). [The probe](https://github.com/almeidajr/ProcessScope/blob/025edaa7cf3b1b441e4a952bcb29f7571b5421d7/docs/research/gui-list-view.md#screen-readers) saw an empty name through UI Automation.
- **Related:** a split button told screen readers that it can expand, but [that action did nothing](https://github.com/almeidajr/ProcessScope/issues/104#issuecomment-8205509645). An ordinary button replaced it.
- **Why an agent gets it wrong:** it trusts the documentation or the window text, and a missing name is invisible.

### 9. Report a failure by posting `WM_CLOSE`

**Rule.** Call `PostQuitMessage` only in `WM_DESTROY`. If a handler fails, keep the exception, post `WM_CLOSE` and report after the message loop. If the window could not be created, remove the waiting `WM_QUIT` before showing a message box.

- **Prevents:** a program that never ends after an error, or an error message that closes at once.
- **Observed:** while the user resized the window or had a menu open, Windows swallowed the quit message and the program kept running. A posted `WM_CLOSE` worked in every case. A message box with a waiting `WM_QUIT` closed after 92 ms ([probe](https://github.com/almeidajr/ProcessScope/blob/d2f06878a1ffb07696df5ecd00511bed0d8d5271/docs/research/gui-wil-patterns.md#observations)).
- **Sources disagree:** Raymond Chen writes that `WM_QUIT` [always breaks a modal loop](https://devblogs.microsoft.com/oldnewthing/20050222-00/?p=36393) and that the loop must pass it on.
- **Documented:** on 64-bit Windows, an exception that leaves the window procedure [ends the process](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nc-winuser-wndproc). That is why the procedure catches everything.
- **Why an agent gets it wrong:** `PostQuitMessage` is the obvious call and works whenever no menu is open.

### 10. Enter, Esc and Ctrl+C pass through the message loop first

**Rule.** `TranslateAcceleratorW` and `IsDialogMessageW` see each key before the control does.

- A new shortcut can take a key away from the filter box. Add it to the shortcut table of the box only if it makes sense there.
- Enter becomes `IDOK`, not a press of the focused button, unless the window answers `DM_GETDEFID`.
- Esc arrives as `IDCANCEL` from every control.
- A `WM_COMMAND` with the number of a control can be Enter or a notification. Check the high word as well.
- Private messages must not use `WM_USER` and `WM_USER + 1`. Here they start at `WM_USER + 100`.

- **Prevents:** Ctrl+C in the filter box that copies a process instead of the text, and Enter that does nothing.
- **Documented:** [`IsDialogMessage`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-isdialogmessagew) works for any window with controls and can send `DM_GETDEFID`, which is `WM_USER`. [`WM_COMMAND`](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-command) carries the notification code in the high word.
- **Observed:** [#104](https://github.com/almeidajr/ProcessScope/issues/104#issuecomment-8205509645) saw Enter send `IDOK`. The specification in [#152](https://github.com/almeidajr/ProcessScope/issues/152) found in time that the window ignored the notification code.
- **Why an agent gets it wrong:** `handle_command` shows only the command, not the two functions that created it.

### 11. The worker thread only posts, one wake-up at a time

**Rule.** The worker puts the newest observation in one shared slot and posts one message without data, only if none is waiting. It calls nothing else on the window. Keep the time of a refresh well below the shortest interval, which is 0.5 seconds.

- **Prevents:** a deadlock when the window closes, a growing queue, and a window that looks frozen.
- **Documented:** `SendMessage` [waits until the window has answered](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessagew), and a thread that owns windows [can deadlock while it waits](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-windows-in-threads). Here `WM_DESTROY` waits for the worker. Painting comes [after posted messages](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessagew).
- **Observed:** a refresh of 130 ms every 100 ms [stopped all painting and timers](https://github.com/almeidajr/ProcessScope/blob/d2f06878a1ffb07696df5ecd00511bed0d8d5271/docs/research/gui-wil-patterns.md#handoff) for the whole 5 seconds of the test.
- **Why an agent gets it wrong:** it knows that the UI thread must not block, but not that a busy queue also stops painting. Functions such as `SetWindowTextW` send a message without saying so.

## Small facts

Each needs only one line in the skill.

| Fact | Kind | Source |
| --- | --- | --- |
| GDI replaces an unknown font without an error. "Segoe UI Variable" became Arial. Use "Segoe UI Variable Text". | Observed in [#101](https://github.com/almeidajr/ProcessScope/issues/101#issuecomment-8203080718) and again today | [Probe](#probes) |
| `SetWindowTheme` returns `S_OK` for a name that does not exist. Use `has_dark_theme`, which checks for a real color. | Observed | [Dark mode research](https://github.com/almeidajr/ProcessScope/blob/1ccb47707b90cd78ae6ef191308430b150659d6e/docs/research/gui-dark-mode.md#observations-on-this-computer) |
| Typing a name in a virtual list finds nothing unless the window answers `LVN_ODFINDITEM`. | Documented | [`LVN_ODFINDITEM`](https://learn.microsoft.com/en-us/windows/win32/controls/lvn-odfinditem) |
| `WM_MOUSEMOVE` also arrives when the mouse rests and something below it changes. Compare positions before treating it as input. | Microsoft engineer | [Spurious mouse moves](https://devblogs.microsoft.com/oldnewthing/20031001-00/?p=42343) |
| A control keeps its size after `WM_SETFONT`. The status line needs `SB_SETMINHEIGHT` and then `WM_SIZE`. | Documented | [`WM_SETFONT`](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-setfont), [`SB_SETMINHEIGHT`](https://learn.microsoft.com/en-us/windows/win32/controls/sb-setminheight) |
| A disabled or read-only edit box sends `WM_CTLCOLORSTATIC`, not `WM_CTLCOLOREDIT`, so it would lose its dark colors. The window does not handle that message today. | Documented | [`WM_CTLCOLORSTATIC`](https://learn.microsoft.com/en-us/windows/win32/controls/wm-ctlcolorstatic) |

## Candidates that I rejected

**From the community skills**

| Candidate | Reason |
| --- | --- |
| `catch (...)` is forbidden ([RedSalamander](https://github.com/RedSalamanders/RedSalamander/blob/main/.agents/skills/win32-wndproc/SKILL.md)) | Wrong here. Our window procedure must catch everything, see rule 9. |
| A registry of tokens for data in posted messages (RedSalamander) | Solves a problem that we avoid. Our messages carry no data. |
| Handle `WM_DPICHANGED_AFTERPARENT` in child windows (RedSalamander) | The message [exists](https://learn.microsoft.com/en-us/windows/win32/hidpi/wm-dpichanged-afterparent), but the main window already sizes every control. |
| Never use the unnamed `uxtheme` functions, draw the controls yourself ([windows-native-ui](https://github.com/Raaif-Yousuf/agent-orchestration/blob/main/skills/windows-native-ui/SKILL.md)) | Contradicts our decision in [#101](https://github.com/almeidajr/ProcessScope/issues/101#issuecomment-8203080718), which limits them to popup menus and falls back to light. |
| Detect dark mode through `WM_SETTINGCHANGE` with `ImmersiveColorSet` (windows-native-ui) | The [page for that message](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-settingchange) does not name the string. `ColorValuesChanged` is [the documented way](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-windows-themes). |
| Ignoring the rectangle of `WM_DPICHANGED` can repeat the change forever (windows-native-ui) | The [page](https://learn.microsoft.com/en-us/windows/win32/hidpi/wm-dpichanged) mentions only a wrong size. I did not test it. |
| Wrap updates in `WM_SETREDRAW` ([emjstool](https://github.com/CKCat/emjstool/blob/main/.agents/skills/win32-ui-ux-design/SKILL.md)) | For lists that store their items. A virtual list with `LVS_EX_DOUBLEBUFFER` redraws only the changed rows. |
| Dialog units, `DS_SHELLFONT` and 9-point Segoe UI (emjstool) | For dialog templates. We have none, and the font is decided. |
| A token that proves the window still exists, for results from a background thread ([taskbar-lyrics-displayer](https://github.com/H0308/taskbar-lyrics-displayer/blob/main/.agents/skills/win32-threading-and-lifecycle/SKILL.md)) | The window waits for its worker before it goes away. |

That last skill also warns that modal loops call the window procedure again. Our own evidence confirms it, and it is part of rule 4.

**Known to a capable agent, or already visible in the code:** pairing `BeginPaint` and `EndPaint`, returning a value from `WM_ERASEBKGND`, freeing GDI objects, deleting a font only after the controls have a new one, using the rectangle of `WM_DPICHANGED`, signed coordinates and -1 in `WM_CONTEXTMENU`, removing a subclass in `WM_NCDESTROY`, the manifest for version 6 controls, and never destroying a child window twice.

**Tested and harmless:** changing the text size while the window is minimized or maximized. I suspected that `SetWindowPos` with the current rectangle would damage the restored size. It did not, and a larger minimum size applied after restoring.

## Probes

Windows 11 build 26300.10253, 1 January 2027. All windows were on private desktops, so nothing appeared and no setting changed. The scripts are not in the repository.

**Focus after minimizing, in ProcessScope.** The Release and Debug builds on this computer are newer than the merge of 476962e, but I did not record their exact commits. The second probe copies the focus code of 396ff10 and gives the same result. Steps: start, press Tab, send `SC_MINIMIZE`, send `SC_RESTORE`, and read the focus with `GetGUIThreadInfo`.

| Step | Focus |
| --- | --- |
| Start | Table |
| After Tab | Pause button |
| Minimized | None |
| Restored | **Table**, expected the Pause button |

**Focus after minimizing, in a small window with buttons A and B.** B had the focus. Results were the same alone and with another window that took the activation.

| Where the focus is saved | After restoring |
| --- | --- |
| `WM_ACTIVATE`, as in ProcessScope | A |
| `WM_ACTIVATE` only while not minimized, as in Raymond Chen's article | A |
| Also in `WM_SYSCOMMAND` with `SC_MINIMIZE`, ignoring the focus while minimized | B |

In the message log, the focus was already empty before the first `WM_WINDOWPOSCHANGING`, and `WM_ACTIVATE` came last.

**Font names.** `GetTextFaceW` returned Arial for "Segoe UI Variable" and for a made-up name. "Segoe UI Variable Text", "Segoe Fluent Icons" and "Cascadia Code" returned themselves.

## Where the evidence comes from

- **No review comments on window code exist.** The window pull requests have only comments from SonarQube. The mistakes come from commits, pull request descriptions, issue threads and tests. Mistakes that agents corrected before committing are not visible.
- **Most observations** come from the earlier research for [#93](https://github.com/almeidajr/ProcessScope/issues/93), [#94](https://github.com/almeidajr/ProcessScope/issues/94) and [#95](https://github.com/almeidajr/ProcessScope/issues/95). I read their results, but repeated only the font test.
- **The community skills** gave few useful candidates. None of them mentions the text size, rows of a virtual list, focus after minimizing or the order of a press and an activation.

## Not verified

- That the theme paints its own background behind selected text in a contrast theme (rule 6).
- The focus mistake on the normal desktop with a real click on the minimize button or the taskbar, and with Windows+D.
- Which Windows component restores the old control sizes in rule 3, and whether other builds do the same.
- Whether `WM_QUIT` is still lost on other builds.
- NVDA and other screen readers. Only Narrator was tested, [once, on a Windows Server 2025 runner](https://github.com/almeidajr/ProcessScope/issues/127#issuecomment-8225334664).
- Two displays with different scales.
- Text size in menus. Microsoft says that [menus support it](https://learn.microsoft.com/en-us/windows/apps/design/input/text-scaling), but our context menu [kept its normal size at 225%](https://github.com/almeidajr/ProcessScope/pull/130).
