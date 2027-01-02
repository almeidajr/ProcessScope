// PROTOTYPE for https://github.com/almeidajr/ProcessScope/issues/241. Throw away. Run by hand.
#include "main_window_test_support.h"
#include "prototype_rows.h"
#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <Uxtheme.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <cstdlib>

static constexpr std::array variants{rows_variant::windows, rows_variant::ours, rows_variant::mixed};
static constexpr const char* letters[]{"A", "B", "C"};

static void redraw(HWND window)
{
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static void save_each(HWND window, const std::string& name)
{
    for (const auto variant : variants)
    {
        set_rows(variant);
        shape_rows(child(window, WC_LISTVIEWW), nullptr);
        redraw(window);
        Sleep(150);
        std::filesystem::rename(save_picture(picture_of(window, true).get()),
                                std::format("{}-{}.bmp", name, letters[static_cast<int>(variant)]));
    }
}

static auto row_named(HWND table, std::wstring_view name) -> int
{
    const auto rows = cells(table);
    for (int row = 0; row < std::ssize(rows); ++row)
    {
        if (rows[static_cast<std::size_t>(row)][0].starts_with(name))
        {
            return row;
        }
    }
    ADD_FAILURE() << "no such row";
    return 0;
}

static auto describe(IUIAutomation& automation, IUIAutomationElement& element, int depth) -> std::string
{
    wil::unique_bstr name;
    CONTROLTYPEID type = 0;
    BOOL has_focus = FALSE;
    BOOL can_focus = FALSE;
    RECT area{};
    element.get_CurrentName(&name);
    element.get_CurrentControlType(&type);
    element.get_CurrentHasKeyboardFocus(&has_focus);
    element.get_CurrentIsKeyboardFocusable(&can_focus);
    element.get_CurrentBoundingRectangle(&area);
    wil::unique_variant selected;
    element.GetCurrentPropertyValue(UIA_SelectionItemIsSelectedPropertyId, &selected);
    auto text = std::format("{}{} '{}' focus {} focusable {} selected {} at {},{},{},{}\n", std::string(depth * 2, ' '),
                            type, std::filesystem::path{name ? std::wstring{name.get()} : L""}.string(), has_focus,
                            can_focus, selected.vt == VT_BOOL && selected.boolVal != 0, area.left, area.top, area.right,
                            area.bottom);
    wil::com_ptr<IUIAutomationTreeWalker> walker;
    automation.get_RawViewWalker(&walker);
    wil::com_ptr<IUIAutomationElement> next;
    walker->GetFirstChildElement(&element, &next);
    while (next)
    {
        text += describe(automation, *next, depth + 1);
        wil::com_ptr<IUIAutomationElement> following;
        walker->GetNextSiblingElement(next.get(), &following);
        next = following;
    }
    return text;
}

static void save_trees(HWND window, const std::string& state)
{
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    for (const auto variant : variants)
    {
        set_rows(variant);
        shape_rows(child(window, WC_LISTVIEWW), nullptr);
        redraw(window);
        const auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation>(CLSCTX_INPROC_SERVER);
        std::ofstream{std::format("tree-{}-{}.txt", state, letters[static_cast<int>(variant)])}
            << describe(*automation, *element_of(child(window, WC_LISTVIEWW)), 0);
    }
}

static auto base_rows(std::int64_t used, std::initializer_list<process_row> more) -> collected_snapshot
{
    auto rows = snapshot_of({process(4, "System", used * 2), process(1204, "explorer.exe", used),
                             process(8812, "a-very-long-process-name-that-does-not-fit-in-the-column-at-all.exe", used),
                             process(23456, "ProcessScope.exe", used / 2), process(5120, "devenv.exe", used * 3),
                             process(7344, "msedge.exe", used), process(7420, "msedge.exe", 0),
                             process(9028, "WindowsTerminal.exe", 0)});
    rows.rows.insert(rows.rows.end(), more);
    return rows;
}

// PROTOTYPE_PART picks one of the four parts, which can run at the same time.
static auto is_part(std::string_view name) -> bool
{
    char chosen[16]{};
    GetEnvironmentVariableA("PROTOTYPE_PART", chosen, 16);
    return chosen[0] == '\0' || name == chosen;
}

static void save_pictures(stepped_window& target, HWND window)
{
    using enum color_mode;
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    SetWindowPos(window, nullptr, 20, 20, 900, 420, SWP_NOZORDER | SWP_NOACTIVATE);
    show_next(target);
    show_next(target);
    SendMessageW(window, WM_COMMAND, update_row_order, 0);
    wait_until_shown(target);
    for (const auto& row : cells(table))
    {
        std::println("{}", std::filesystem::path{row[0]}.string());
    }
    const auto new_row = row_named(table, L"cl.exe");
    const auto ended_row = row_named(table, L"link.exe");
    const auto plain = row_named(table, L"devenv.exe");
    const auto hovered = row_named(table, L"System");
    const auto hover = [&](int row) { SendMessageW(table, LVM_SETHOTITEM, static_cast<WPARAM>(row), 0); };
    const auto focus_table = [&](bool is_table) {
        SendMessageW(window, WM_COMMAND, is_table ? go_to_table : go_to_filter_box, 0);
        wait_until_shown(target);
    };
    const auto cues = [&](bool is_shown) {
        SendMessageW(window, WM_CHANGEUISTATE, MAKEWPARAM(is_shown ? UIS_CLEAR : UIS_SET, UISF_HIDEFOCUS), 0);
    };
    for (const auto& [mode, name] : {std::pair{light, "light"}, std::pair{dark, "dark"}, std::pair{contrast, "contrast"}})
    {
        if (!is_part(name))
        {
            continue;
        }
        const auto save = [&, name](const std::string& state) { save_each(window, state + "-" + name); };
        set_mode(target, mode);
        focus_table(true);
        cues(false);
        select(table, plain);
        hover(hovered);
        save("focused");
        hover(plain);
        save("hoverselected");
        cues(true);
        hover(new_row);
        save("keyboard");
        focus_table(false);
        hover(ended_row);
        save("unfocused");
        focus_table(true);
        cues(false);
        hover(-1);
        select(table, ended_row);
        save("endedselected");
        focus_table(false);
        save("endedselectedunfocused");
        focus_table(true);
        select(table, new_row);
        save("newselected");
    }
    if (!is_part("rest"))
    {
        return;
    }
    set_mode(target, light);
    select(table, plain);
    save_trees(window, "focused");
    focus_table(false);
    save_trees(window, "unfocused");
    focus_table(true);
    hover(hovered);

    // Small changes must leave the same pixels as a full redraw.
    for (const auto& [mode, name] : {std::pair{light, "light"}, std::pair{dark, "dark"}})
    {
        set_mode(target, mode);
        for (const auto variant : variants)
        {
            set_rows(variant);
            shape_rows(table, nullptr);
            redraw(window);
            for (const int row : {0, 1, 2, new_row, ended_row, 3, 0})
            {
                hover(row);
                UpdateWindow(table);
                select(table, (row + 1) % 5);
                UpdateWindow(table);
            }
            Sleep(150);
            const auto file = std::format("steps-{}-{}", name, letters[static_cast<int>(variant)]);
            std::filesystem::rename(save_picture(picture_of(window, true).get()), file + "-1.bmp");
            redraw(window);
            Sleep(150);
            std::filesystem::rename(save_picture(picture_of(window, true).get()), file + "-2.bmp");
        }
    }
    set_mode(target, light);
    select(table, plain);
    hover(hovered);

    // Resized columns, and scrolled to the right.
    set_mode(target, light);
    const auto width = SendMessageW(table, LVM_GETCOLUMNWIDTH, 0, 0);
    SendMessageW(table, LVM_SETCOLUMNWIDTH, 0, 130);
    SendMessageW(table, LVM_SETCOLUMNWIDTH, 3, 60);
    save_each(window, "narrow-light");
    SendMessageW(table, LVM_SETCOLUMNWIDTH, 0, 700);
    SendMessageW(table, LVM_SETCOLUMNWIDTH, 3, 140);
    SendMessageW(table, LVM_SCROLL, 300, 0);
    save_each(window, "scrolled-light");
    SendMessageW(table, LVM_SCROLL, static_cast<WPARAM>(-300), 0);
    SendMessageW(table, LVM_SETCOLUMNWIDTH, 0, width);

    for (const auto& [mode, name] : {std::pair{light, "light"}, std::pair{dark, "dark"}})
    {
        set_mode(target, mode);
        toggle_tall_rows();
        save_each(window, std::string{"tall-"} + name);
        toggle_tall_rows();
    }

    // Windows no longer knows the theme names, and then has no themes at all.
    for (const auto& [mode, name] : {std::pair{light, "light"}, std::pair{dark, "dark"}})
    {
        set_mode(target, mode);
        SetWindowTheme(table, L"NoSuchTheme", nullptr);
        save_each(window, std::string{"unknowntheme-"} + name);
        SetWindowTheme(table, L" ", L" ");
        save_each(window, std::string{"notheme-"} + name);
    }

    change_appearance(target, {.text_percent = 225, .mode = light, .has_dark_theme = true});
    save_each(window, "text225-light");
    change_appearance(target, {.mode = light, .has_dark_theme = true});
    change_display_scale(window, 144, {.left = 20, .top = 20, .right = 1370, .bottom = 650});
    save_each(window, "scale150-light");
    set_mode(target, dark);
    save_each(window, "scale150-dark");
}

static void save_pictures_on_own_desktop()
{
    clear_key_state();
    const auto desktop = use_own_desktop();
    stepped_window target{.engine = {.results = vector_of<collection_result>(
                                         {base_rows(0, {process(6001, "link.exe", 0)}),
                                          base_rows(900'000, {process(6001, "link.exe", 0)}),
                                          base_rows(1'800'000, {process(6002, "cl.exe", 0)})})}};
    run_on_own_desktop(target, desktop, save_pictures);
}

TEST(prototype_rows, DISABLED_pictures)
{
    EXPECT_EXIT(exit_after(save_pictures_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static auto cycles_of(DWORD thread) -> std::uint64_t
{
    const wil::unique_handle handle{OpenThread(THREAD_QUERY_INFORMATION, FALSE, thread)};
    FILETIME unused{};
    ULARGE_INTEGER kernel{};
    ULARGE_INTEGER user{};
    GetThreadTimes(handle.get(), &unused, &unused, std::bit_cast<FILETIME*>(&kernel), std::bit_cast<FILETIME*>(&user));
    return kernel.QuadPart + user.QuadPart;
}

static void measure(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    SetWindowPos(window, nullptr, 0, 0, 900, 760, SWP_NOZORDER | SWP_NOACTIVATE);
    const auto thread = GetWindowThreadProcessId(window, nullptr);
    std::ofstream report{"cost.txt"};
    report << "visible rows " << SendMessageW(table, LVM_GETCOUNTPERPAGE, 0, 0) << " of "
           << SendMessageW(table, LVM_GETITEMCOUNT, 0, 0) << "\n";
    select(table, 3);
    for (const auto mode : {color_mode::light, color_mode::dark})
    {
        set_mode(target, mode);
        for (int round = 0; round < 3; ++round)
        {
            for (const auto variant : variants)
            {
                set_rows(variant);
                shape_rows(table, nullptr);
                redraw(window);
                constexpr int times = 150;
                const auto cpu = cycles_of(thread);
                const auto start = std::chrono::steady_clock::now();
                for (int time = 0; time < times; ++time)
                {
                    RedrawWindow(table, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                }
                const std::chrono::duration<double, std::milli> wall = std::chrono::steady_clock::now() - start;
                report << std::format("{} {} round {}: {:.3f} ms per redraw, {:.3f} ms CPU\n",
                                      mode == color_mode::dark ? "dark" : "light", letters[static_cast<int>(variant)],
                                      round, wall.count() / times,
                                      static_cast<double>(cycles_of(thread) - cpu) / 10'000 / times);
            }
        }
    }
}

static void measure_on_own_desktop()
{
    const auto desktop = use_own_desktop();
    collected_snapshot many;
    for (std::uint32_t pid = 1; pid <= 500; ++pid)
    {
        many.rows.push_back(process(pid * 4, std::format("worker{}.exe", pid), 0));
    }
    stepped_window target{.engine = {.results = vector_of<collection_result>({many})}};
    run_on_own_desktop(target, desktop, measure);
}

TEST(prototype_rows, DISABLED_cost)
{
    EXPECT_EXIT(exit_after(measure_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}
