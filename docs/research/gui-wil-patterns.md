# Choose WIL and Win32 patterns for the window and its worker thread

Research for [issue 95](https://github.com/almeidajr/ProcessScope/issues/95), on the engine and types at f432065. The [engine and consumer boundary](https://github.com/almeidajr/ProcessScope/issues/61#issuecomment-8188282283) stays as it is.

Claims are marked by kind. **Documented** links to Microsoft Learn, a header or the C++ standard. **Microsoft engineer** links to a post by Raymond Chen, which explains behavior but is not a contract. **Observed** comes from the [probe](#observations) on one computer. **Inference** is our own conclusion.

## Recommended patterns

| Topic | Pattern |
| --- | --- |
| WIL | Use it for GDI objects, menus, image lists, theme handles and errors. It has nothing for window classes, window procedures, message loops or posting. Write those directly on Win32. |
| Ownership | The window object lives in `wWinMain` and outlives its `HWND`. Hold the main window and its child controls as plain `HWND`, because Windows destroys them. |
| Object link | Pass `this` to `CreateWindowExW`, store it and the `HWND` in `WM_NCCREATE`, and clear it in `WM_NCDESTROY`. Pass messages without an object to `DefWindowProcW`. |
| Window procedure failure | Catch everything in the static procedure, keep the first exception, post `WM_CLOSE`, and send later messages to `DefWindowProcW`, except `WM_DESTROY`. Report after the message loop. |
| Worker failure | Catch everything in the thread function. Hand the exception over like an observation. |
| Handoff | Keep `pending_observation` from the probe, but replace its condition variable with one posted `WM_APP` message without data. Post only when no wake-up is outstanding. |
| Closing | In `WM_DESTROY`, stop and join the worker, discard the pending observation, then call `PostQuitMessage`. The worker never sends a message. |
| Modal loops | Handle the wake-up in the window procedure, never in the message loop. Refreshes then continue while the user resizes or opens a menu. |

Two findings are easy to miss:

- **Do not call `PostQuitMessage` to report a failure.** During a resize or an open menu, the modal loop consumed `WM_QUIT` and kept running. The program then never ended. Posting `WM_CLOSE` worked everywhere.
- **A refresh that takes longer than the interval starves painting, timers and probably input.** Posted messages come first, so the window freezes although its thread is never blocked. Measure the refresh in the [prototype](https://github.com/almeidajr/ProcessScope/issues/99).

### Handoff

This class has no Win32 types, so tests need no window. `interruption_summary` is the fixed-size one in [overhead.cpp](overhead.cpp). `display_update` holds the three values that `take` returns.

```cpp
class pending_observation
{
  public:
    // Returns whether the caller must wake the window.
    [[nodiscard]] auto hand_off(monitoring_observation observation) -> bool
    {
        // Destroyed after the lock is released.
        std::optional<monitoring_observation> replaced;
        const std::scoped_lock lock{guard};
        summary.add(observation);
        replaced = std::exchange(pending, std::move(observation));
        return !std::exchange(is_wake_posted, true);
    }

    [[nodiscard]] auto fail(std::exception_ptr error) -> bool
    {
        const std::scoped_lock lock{guard};
        failure = std::move(error);
        return !std::exchange(is_wake_posted, true);
    }

    // The next observation tries again.
    void wake_failed()
    {
        const std::scoped_lock lock{guard};
        is_wake_posted = false;
    }

    auto take() -> display_update
    {
        const std::scoped_lock lock{guard};
        is_wake_posted = false;
        return {.observation = std::exchange(pending, std::nullopt),
                .since_last_display = std::exchange(summary, {}),
                .failure = std::exchange(failure, nullptr)};
    }
    // ...
};
```

The thread function is the only code that joins it to the window:

```cpp
static void monitor(const std::stop_token& stop, HWND window, pending_observation& pending)
try
{
    run_monitoring({.interval = 1s,
                    .cancellation = stop,
                    .consumer =
                        [window, &pending](monitoring_observation observation) {
                            if (pending.hand_off(std::move(observation)) &&
                                PostMessageW(window, observation_ready, 0, 0) == FALSE)
                            {
                                pending.wake_failed();
                            }
                        }},
                   {});
}
catch (...)
{
    if (pending.fail(std::current_exception()))
    {
        // Nothing later would try again.
        FAIL_FAST_IF_WIN32_BOOL_FALSE(PostMessageW(window, observation_ready, 0, 0));
    }
}
```

The window calls `take()` when it handles `observation_ready`, then updates the table without holding the lock. An empty result is normal and does nothing.

### Window procedure

```cpp
static auto CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept -> LRESULT
{
    if (message == WM_NCCREATE)
    {
        auto* const created = static_cast<main_window*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        created->handle = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
    }
    auto* const self = reinterpret_cast<main_window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    // After a failure, only the shutdown step still runs.
    if (self != nullptr && (!self->failure || message == WM_DESTROY))
    {
        try
        {
            // Empty for messages that need the default handling.
            if (const auto result = self->handle_message(message, wparam, lparam))
            {
                return *result;
            }
        }
        catch (...)
        {
            self->failure = std::current_exception();
            if (message == WM_CREATE)
            {
                return -1;
            }
            FAIL_FAST_IF_WIN32_BOOL_FALSE(PostMessageW(window, WM_CLOSE, 0, 0));
        }
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
```

`noexcept` ends the process if an exception escapes anyway. `WM_DESTROY` is one short step that must not throw:

```cpp
case WM_DESTROY:
    worker = {}; // Requests a stop and joins.
    std::ignore = pending.take();
    PostQuitMessage(0);
    return 0;
```

Start the worker at the end of `WM_CREATE`, after the child controls exist. If that throws, creation fails cleanly. After the message loop, `wWinMain` rethrows the stored failure into its own `catch`, shows one message box and returns `EXIT_FAILURE`. If creation failed, first remove a pending `WM_QUIT` with `PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)`. Otherwise it closes the message box immediately.

## Evidence

### WIL

The [vcpkg baseline](../../vcpkg-configuration.json) selects and installs WIL [1.0.260126.7](https://github.com/microsoft/wil/releases/tag/v1.0.260126.7). It was still the latest release on 2026-12-29. The main branch was 30 commits ahead, and none of them changed `windowing.h`. All rows below come from the installed headers.

| Need | In the installed version |
| --- | --- |
| Windows | [`windowing.h`](https://github.com/microsoft/wil/blob/v1.0.260126.7/include/wil/windowing.h) only enumerates windows: `for_each_window`, `for_each_thread_window` and `for_each_child_window`. The [wiki](https://github.com/microsoft/wil/wiki/Windowing-helpers) lists the same. |
| Window procedure, message loop, posting | Nothing. No WIL header mentions `WM_NCCREATE`, `PostMessage`, `GetMessageW` or `DispatchMessage`. |
| Handles in [`resource.h`](https://github.com/microsoft/wil/blob/v1.0.260126.7/include/wil/resource.h) | `unique_hwnd`, `unique_haccel`, `unique_hmenu`, `unique_hicon`, `unique_hcursor`, `unique_hfont`, `unique_hbrush`, `unique_hbitmap`, `unique_hdc`, `unique_himagelist`, `unique_htheme` |
| Painting | `wil::BeginPaint`, `wil::GetDC` and `wil::SelectObject` return objects that undo the call |
| Errors in [`result_macros.h`](https://github.com/microsoft/wil/blob/v1.0.260126.7/include/wil/result_macros.h) | `THROW_LAST_ERROR_IF_NULL`, `THROW_IF_WIN32_BOOL_FALSE`, `FAIL_FAST_IF_WIN32_BOOL_FALSE`, `CATCH_LOG`, `CATCH_FAIL_FAST` |

Watch for these:

- **Include order.** `unique_himagelist` and `unique_htheme` exist only if `commctrl.h` and `uxtheme.h` come before `wil/resource.h`. The header tests `_INC_COMMCTRL` and `_UXTHEME_H_`.
- **`unique_hwnd` calls `DestroyWindow`.** `DefWindowProc` already does that [for `WM_CLOSE`](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-close), and a parent [destroys its children and its menu](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-destroywindow). A second call would use a dead handle, and Windows [recycles window handles](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-iswindow). For the same reason, release a `unique_hmenu` once a window owns the menu.
- **`CATCH_LOG` is not reporting.** By default WIL writes failures [only to an attached debugger](https://github.com/microsoft/wil/wiki/Error-logging-and-observation#how-errors-are-logged-and-handled-by-default).
- **`ResultFromCaughtException` loses details.** It keeps the code of a `wil::ResultException`. Any other `std::exception` except `std::bad_alloc` becomes `ERROR_UNHANDLED_EXCEPTION`. That includes the `std::system_error` that project code throws. Keep the `std::exception_ptr` instead.

### Object link and lifetime

- **Documented:** passing the object through `CreateWindowEx` and storing it in `GWLP_USERDATA` is [Microsoft's own pattern](https://learn.microsoft.com/en-us/windows/win32/learnwin32/managing-application-state-).
- **Documented:** [`WM_NCDESTROY`](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-ncdestroy) comes after the child windows are gone and is meant for freeing the object linked to the window.
- **Microsoft engineer:** store the handle in `WM_NCCREATE`. [Waiting for `CreateWindowEx` to return is too late](https://devblogs.microsoft.com/oldnewthing/20191014-00/?p=102992), because messages arrive during creation.
- **Microsoft engineer:** top-level windows get [`WM_GETMINMAXINFO` before `WM_NCCREATE`](https://devblogs.microsoft.com/oldnewthing/20050727-16/?p=34793), so the null check is needed. The same post shows how destroying a window twice frees its object too early.
- **Inference:** one main window needs no `delete this`. An object in `wWinMain` outlives every message and still holds the failure after the loop.

### Exceptions

- **Documented:** on 64-bit Windows 7 and later, the system [terminates the process](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nc-winuser-wndproc) after an uncaught exception in a window procedure.
- **Observed:** that depends on who called the procedure. An exception from `WM_CREATE`, `WM_SIZE` or `WM_PAINT` ended the process with `0xC0000409`, even with a `catch` around the message loop. One from a posted message, or a message sent on the same thread, reached that `catch`. Do not rely on this: it passes through `user32` code, and [every frame in between must support unwinding](https://devblogs.microsoft.com/oldnewthing/20120910-00/?p=6653).
- **Documented:** an exception that leaves a [`std::jthread` function](https://eel.is/c++draft/thread.jthread.cons) or a [`noexcept` function](https://learn.microsoft.com/en-us/cpp/cpp/noexcept-cpp) calls `std::terminate`. The engine passes on exceptions from its consumer, so the thread function needs the `catch`.
- **Documented:** `WM_CREATE` must return [-1](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-create) to fail, and `WM_NCCREATE` must return [`FALSE`](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-nccreate).
- **Microsoft engineer:** `WM_QUIT` is [a flag rather than a posted message](https://devblogs.microsoft.com/oldnewthing/20051104-33/?p=33453).
- **Observed:** `PostQuitMessage` during a resize, move or menu loop needs the window to be gone. In `WM_DESTROY` the quit survived in all four modal loops. From a failing refresh with the window still open, the resize and menu loops consumed it and ran on. A message box ended and kept it.
- **Observed:** sending failed messages on to `DefWindowProcW` also stops a throwing `WM_PAINT` from repeating, because the default handler validates the window.

Subclass procedures and list view sort callbacks are also called by Windows, so they need the same `catch`. Avoid `TimerProc` callbacks and handle `WM_TIMER` instead. Before using `SetTimer`, Microsoft recommends turning off [`UOI_TIMERPROC_EXCEPTION_SUPPRESSION`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-settimer).

### Handoff

- **Documented:** a queue holds [10,000 posted messages](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-postmessagew), then `PostMessage` fails. The caller [has to check for that](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues).
- **Microsoft engineer:** post [one message on the transition](https://devblogs.microsoft.com/oldnewthing/20090126-00/?p=19393) from no work to some work, and keep the work in your own queue. Here that queue has one slot.
- **Documented:** `WM_APP` values [do not conflict](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-app) with system messages. Predefined controls may use `WM_USER` values.
- **Observed:** after the window's thread was blocked for 3 seconds at 100 ms, 30 observations had led to one message and one refresh.
- **Inference:** the flag matters when a post fails. Deciding by the empty slot instead would leave a full slot that nobody announces again.

Rejected alternatives:

- **An owning pointer in `lParam`** creates the backlog the boundary forbids, and leaks when the window goes away first.
- **`SendMessage`** blocks the worker until the window [processes the message](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendmessagew). It deadlocks when the window is waiting for the worker.
- **`PostThreadMessage`** has no target window, so [modal loops discard it](https://devblogs.microsoft.com/oldnewthing/20050426-18/?p=35783).
- **A polling timer** needs no post, but wakes the window when nothing has changed.

**Message order.** `GetMessage` retrieves [posted messages before input, then `WM_PAINT`, then `WM_TIMER`](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getmessagew) (documented). A 130 ms refresh at a 100 ms interval got no `WM_PAINT` and no `WM_TIMER` in 5 seconds (observed). Keep the refresh well below the interval. If that is impossible, let the wake-up start a one-shot timer and refresh in `WM_TIMER`, which comes last. The same test then had 33 refreshes and 32 `WM_PAINT` (observed).

### Closing

- **Documented:** `WM_DESTROY` arrives [after the window leaves the screen](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-destroy) and while its children still exist. The handle stays valid for the worker until the join, and the user does not see the wait.
- **Documented:** assigning to a `std::jthread` [requests a stop and joins](https://eel.is/c++draft/thread.jthread.cons). The engine makes no callbacks after it returns, so nothing can arrive late.
- **Documented, and a deliberate exception:** Microsoft says threads with windows [must wait with `MsgWaitForMultipleObjects`](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-windows-in-threads), because a plain wait deadlocks if another thread sends them a message.
- **Inference:** a plain join is safe here as long as the worker never sends one. The worker takes one lock and posts. The window must never hold that lock while it [touches a window](https://devblogs.microsoft.com/oldnewthing/20110418-00/?p=10913). The join lasts at most one capture, and a plain wait cannot re-enter the window procedure.
- **Observed:** 1,500 windows closed without a deadlock or a late refresh, 501 of them during a real capture and 612 with an observation pending. The worker started in `WM_CREATE`. The longest join took 7.25 ms. The earlier [stop measurements](overhead.md#stop) reached 6.81 ms.
- **Documented:** when Windows shuts down, the process [may end after `WM_ENDSESSION`](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession) and need not destroy its window. ProcessScope has nothing to save, so the default handling is enough.

The worker must also avoid indirect sends, such as setting window text, calling a list view macro or showing a message box owned by the window. If a capture could hang, the hidden process would hang with it. A longer wait would need another design: hide the window on `WM_CLOSE`, request the stop, and destroy the window when the worker posts its last message.

To change the interval or pause, use the same steps without closing: join, discard the pending data, then start a new worker. A wake-up from the old session finds nothing, or the first observation of the new one.

### Modal loops

- **Documented:** `DefWindowProc` runs its own loop while the user [moves or resizes the window](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-entersizemove) and returns when that ends. Menus have [their own loop](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-entermenuloop) too.
- **Microsoft engineer:** these loops [dispatch posted messages to the window procedure](https://devblogs.microsoft.com/oldnewthing/20130905-00/?p=3313). Special handling in the program's own loop does not run.
- **Observed:** resize, move, menu and message box loops of 2 seconds each showed all 20 observations at 100 ms. The slowest handoff in any of these runs took 10.24 ms.
- **Inference:** a refresh can arrive while any modal loop is open. A context menu command must remember the process it was opened for, not the row, because rows can move under the menu.

## Observations

The probe was a throwaway program that is not in the repository. It compiled the project's own `collection.cpp`, `clock.cpp` and `monitoring.cpp` with `/O2` and ran real captures at 100 ms. Each mode ran in its own process on a desktop created with `CreateDesktop`, so no window appeared and nobody could click. Windows 11 x64 26H2 build 26300.10253, SDK 10.0.26100.0, WIL 1.0.260126.7.

| Check | Result |
| --- | --- |
| Uncaught exception in `WM_CREATE`, `WM_SIZE` or `WM_PAINT` | Process ended with `0xC0000409` |
| Uncaught exception in a posted or sent private message | Reached the `catch` around the message loop |
| Same, with a `noexcept` window procedure | Process ended with `0xC0000409` |
| Uncaught exception in a `std::jthread` | Process ended with `0xC0000409` |
| Recommended procedure, exception in `WM_CREATE` | No window, failure kept |
| Recommended procedure, exception in `WM_PAINT`, `WM_SIZE` or the wake-up | Thrown once, window closed, loop ended, failure kept |
| Recommended procedure, exception during resize, move, menu and message box | Modal loop and program loop ended, failure kept |
| Exception then `PostQuitMessage`, during resize and menu | Modal loop ran on, `WM_QUIT` lost |
| `WM_CLOSE` posted during resize, move, menu and message box | Window destroyed, `WM_QUIT` kept |
| `MessageBoxW` with a pending `WM_QUIT` | Closed after 92 ms without input |
| Wake-up posted before `DestroyWindow` | Never delivered afterwards, in 612 closes |

The resize and move loops started from `WM_SYSCOMMAND`, not from a mouse. Input could not be tested on that desktop.

## Unproven until a prototype

- **Refresh cost.** Whether updating the real list view stays well below the shortest interval, and whether input really starves when it does not.
- **Mouse on the caption.** Raymond Chen describes [suppressed painting](https://devblogs.microsoft.com/oldnewthing/20060220-00/?p=32233) while Windows decides whether a press is a drag. Check for a visible pause when pressing and holding the title bar and when dragging with the mouse.
- **The list view's own loops.** Dragging a column edge, selecting with the mouse and scrolling with the scroll bar were not tested.
- **Losing `WM_QUIT`.** This is observed on one Windows build and documented nowhere we found. The recommended pattern does not depend on it.
- **A capture that hangs.** None was seen. The plain join would wait for it without limit.
- **Shutdown and sign-out.** `WM_ENDSESSION` was not tested.
